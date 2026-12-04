#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "console_model.h"

/// @brief Pure flash-slot persistence logic for Pinter vessel tracking state
/// (issue #18 follow-up): CRC/version/sequence validation and
/// newest-candidate selection, mirroring config_persistence's proven
/// two-slot pattern so a power loss mid-write still leaves a previous
/// complete snapshot available. Knows nothing about actual flash reads or
/// writes -- pinter_store.cpp owns those.
namespace pinter_persistence
{

inline constexpr uint32_t kPinterFlashMagic = 0x50494E54U; // "PINT"
/// Version 2 adds the shared list's stamp (#235) after the Pinters; version
/// 3 the outhouse offset, and PinterStatus::cold_crash_in_fridge in what was
/// padding (#232). Version 1 and 2 slots still load.
inline constexpr uint16_t kPinterFlashVersion = 3;
inline constexpr uint16_t kPinterFlashVersionWithoutOffset = 2;
inline constexpr uint16_t kPinterFlashVersionWithoutStamp = 1;

/// @brief What a slot holds: the Pinters, then (version 2) their stamp, then
/// (version 3) the household's outhouse offset.
/// @details Each version's payload is a leading part of the next, so an
/// older slot's payload is this struct cut short.
struct PinterFlashPayload
{
    std::array<PinterStatus, kPinterCount> pinters;
    PinterSyncStamp stamp;
    int8_t outhouse_offset_celsius;
    std::array<uint8_t, 3> reserved;
};

/// @brief One flash-backed Pinter tracking slot.
struct PinterFlashSlot
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    PinterFlashPayload payload;
};

/// @brief One read candidate from a flash slot, valid or not.
struct PinterFlashCandidate
{
    bool valid;
    uint32_t sequence;
    std::array<PinterStatus, kPinterCount> pinters;
    PinterSyncStamp stamp;
    int8_t outhouse_offset_celsius;
};

/// @brief Returns true when a stored slot header and payload are valid, in
/// either version.
bool validate_slot(const PinterFlashSlot& slot);

/// @brief Returns a valid slot's Pinters, stamp and offset. A version 1 slot
/// gets the stamp from pinter_sync::migrated_stamp(); an older slot than
/// version 3 gets offset 0 and every cold crash outside, as it was then.
PinterFlashCandidate candidate_from_slot(const PinterFlashSlot& slot);

/// @brief Fills a current-version slot, CRC included.
void fill_slot(PinterFlashSlot& slot, const std::array<PinterStatus, kPinterCount>& pinters,
               const PinterSyncStamp& stamp, int8_t outhouse_offset_celsius, uint32_t sequence);

/// @brief Chooses the newer of two read candidates, or nullptr if neither is valid.
/// @details The returned pointer aliases whichever input candidate won; the
/// caller must keep both candidates alive for as long as the result is used.
const PinterFlashCandidate* choose_newest_candidate(const PinterFlashCandidate& a,
                                                    const PinterFlashCandidate& b);

} // namespace pinter_persistence
