#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "console_model.h"

/// @brief The household's shared Pinter list (#235): its MQTT payload and the
/// rule for which of two versions wins.
/// @details Pure and host-testable. Every panel publishes the whole list,
/// retained, on `<base>/house/pinters` when it changes it, and adopts a newer
/// one it hears. Each record carries its timings and stage, not its label: the
/// labels are the same fixed names on every panel.
namespace pinter_sync
{

/// @brief The panels' receive buffer; a full list is about 350 bytes.
inline constexpr size_t kMaxPayloadBytes = 512U;
/// Version 2 adds the outhouse offset and each record's cold-crash place
/// (#232). A panel reads only its own version, so update every panel together.
inline constexpr uint32_t kSchemaVersion = 2U;
/// @brief Numbers in one record, in the order format() writes them.
inline constexpr size_t kRecordFields = 11U;

/// @brief One version of the list, as published.
struct Shared
{
    PinterSyncStamp stamp;
    /// Labels are left empty; adopt_records() keeps the panel's own.
    std::array<PinterStatus, kPinterCount> pinters;
    /// The household's outhouse offset, whole degrees C (#232).
    int8_t outhouse_offset_celsius;
};

/// @brief True when `a` should replace `b`: a higher revision, then a later
/// time, then the later unit name, so every panel picks the same one.
bool newer(const PinterSyncStamp& a, const PinterSyncStamp& b);

/// @brief The stamp for a change made on this panel: one above any revision
/// seen, so it replaces every version this panel knows of.
PinterSyncStamp next_stamp(uint32_t highest_seen_rev, uint32_t now_utc, std::string_view unit);

/// @brief The stamp for a list saved before sharing existed: revision 1 if a
/// Pinter is in use, so it seeds the household's list; 0 if all are Idle and
/// unused, so it never overwrites a shared one.
PinterSyncStamp migrated_stamp(const std::array<PinterStatus, kPinterCount>& pinters);

/// @brief True when two lists hold the same records (labels ignored).
bool same_records(const std::array<PinterStatus, kPinterCount>& a,
                  const std::array<PinterStatus, kPinterCount>& b);

/// @brief Copies `from`'s records onto `to`, keeping `to`'s labels.
void adopt_records(std::array<PinterStatus, kPinterCount>& to,
                   const std::array<PinterStatus, kPinterCount>& from);

/// @brief Writes the payload: compact JSON, see docs/mqtt-household-data.md.
/// @return false if it does not fit (`out` is then empty).
bool format(const PinterSyncStamp& stamp, const std::array<PinterStatus, kPinterCount>& pinters,
            int8_t outhouse_offset_celsius, char* out, size_t out_size);

/// @brief Reads a payload, or nothing if its version, shape or any value is
/// wrong; a bad list is never half-applied.
std::optional<Shared> parse(std::string_view json);

} // namespace pinter_sync
