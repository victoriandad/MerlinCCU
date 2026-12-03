#pragma once

#include <array>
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
/// Version 2 adds the shared list's stamp (#235) after the Pinters. A
/// version 1 slot (Pinters only) still loads.
inline constexpr uint16_t kPinterFlashVersion = 2;
inline constexpr uint16_t kPinterFlashVersionWithoutStamp = 1;

/// @brief What a slot holds: the Pinters, then (version 2) their stamp.
/// @details The Pinters come first, so a version 1 slot's payload is this
/// struct's leading `pinters` alone.
struct PinterFlashPayload
{
    std::array<PinterStatus, kPinterCount> pinters;
    PinterSyncStamp stamp;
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
};

/// @brief Returns true when a stored slot header and payload are valid, in
/// either version.
bool validate_slot(const PinterFlashSlot& slot);

/// @brief Returns a valid slot's Pinters and stamp; a version 1 slot gets
/// the stamp from pinter_sync::migrated_stamp().
PinterFlashCandidate candidate_from_slot(const PinterFlashSlot& slot);

/// @brief Fills a version 2 slot, CRC included.
void fill_slot(PinterFlashSlot& slot, const std::array<PinterStatus, kPinterCount>& pinters,
               const PinterSyncStamp& stamp, uint32_t sequence);

/// @brief Chooses the newer of two read candidates, or nullptr if neither is valid.
/// @details The returned pointer aliases whichever input candidate won; the
/// caller must keep both candidates alive for as long as the result is used.
const PinterFlashCandidate* choose_newest_candidate(const PinterFlashCandidate& a,
                                                    const PinterFlashCandidate& b);

} // namespace pinter_persistence
