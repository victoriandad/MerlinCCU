#include "pinter_sync.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace pinter_sync
{

namespace
{

constexpr uint32_t kLastState = static_cast<uint32_t>(PinterState::Consumed);
constexpr uint32_t kMaxDays = 255U;

/// @brief True for the characters a unit (device) name may hold, which then
/// need no JSON escaping.
bool is_name_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_';
}

/// @brief Reads a run of digits at `pos` as a uint32_t, moving `pos` past it.
std::optional<uint32_t> read_number(std::string_view text, size_t& pos)
{
    const size_t start = pos;
    uint64_t value = 0U;
    while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
    {
        value = (value * 10U) + static_cast<uint64_t>(text[pos] - '0');
        if (value > UINT32_MAX)
        {
            return std::nullopt;
        }
        ++pos;
    }
    if (pos == start)
    {
        return std::nullopt;
    }
    return static_cast<uint32_t>(value);
}

/// @brief Reads the number after `"key":`.
std::optional<uint32_t> number_field(std::string_view json, std::string_view key)
{
    const size_t found = json.find(key);
    if (found == std::string_view::npos)
    {
        return std::nullopt;
    }
    size_t pos = found + key.size();
    return read_number(json, pos);
}

/// @brief Reads the whole number after `"key":`, which may be negative.
std::optional<int32_t> signed_field(std::string_view json, std::string_view key)
{
    const size_t found = json.find(key);
    if (found == std::string_view::npos)
    {
        return std::nullopt;
    }
    size_t pos = found + key.size();
    const bool negative = pos < json.size() && json[pos] == '-';
    if (negative)
    {
        ++pos;
    }
    const std::optional<uint32_t> magnitude = read_number(json, pos);
    if (!magnitude.has_value() || *magnitude > static_cast<uint32_t>(INT16_MAX))
    {
        return std::nullopt;
    }
    const int32_t value = static_cast<int32_t>(*magnitude);
    return negative ? -value : value;
}

/// @brief Expects `c` at `pos` and moves past it.
bool expect(std::string_view text, size_t& pos, char c)
{
    if (pos >= text.size() || text[pos] != c)
    {
        return false;
    }
    ++pos;
    return true;
}

/// @brief Fills one record from its numbers, or false if one is out of range.
bool fill_record(PinterStatus& pinter, const std::array<uint32_t, kRecordFields>& v)
{
    if (v[0] > kLastState || v[1] >= kPinterBrewCatalogueCount || v[6] > kMaxDays ||
        v[7] > kMaxDays || v[8] > kMaxDays || v[9] > 1U || v[10] > 1U)
    {
        return false;
    }
    pinter = {};
    pinter.state = static_cast<PinterState>(v[0]);
    pinter.brew_index = static_cast<uint8_t>(v[1]);
    pinter.brew_start_day = v[2];
    pinter.cold_crash_start_day = v[3];
    pinter.conditioning_start_day = v[4];
    pinter.ready_day = v[5];
    pinter.planned_brewing_days = static_cast<uint8_t>(v[6]);
    pinter.planned_cold_crash_days = static_cast<uint8_t>(v[7]);
    pinter.planned_conditioning_days = static_cast<uint8_t>(v[8]);
    pinter.cold_crash_used = v[9] != 0U;
    pinter.cold_crash_in_fridge = v[10] != 0U;
    return true;
}

} // namespace

bool newer(const PinterSyncStamp& a, const PinterSyncStamp& b)
{
    if (a.rev != b.rev)
    {
        return a.rev > b.rev;
    }
    if (a.ts != b.ts)
    {
        return a.ts > b.ts;
    }
    return std::strncmp(a.unit.data(), b.unit.data(), a.unit.size()) > 0;
}

PinterSyncStamp next_stamp(uint32_t highest_seen_rev, uint32_t now_utc, std::string_view unit)
{
    PinterSyncStamp stamp = {};
    stamp.rev = highest_seen_rev + 1U;
    stamp.ts = now_utc;
    const size_t length = std::min(unit.size(), stamp.unit.size() - 1U);
    std::memcpy(stamp.unit.data(), unit.data(), length);
    return stamp;
}

PinterSyncStamp migrated_stamp(const std::array<PinterStatus, kPinterCount>& pinters)
{
    PinterSyncStamp stamp = {};
    for (const PinterStatus& pinter : pinters)
    {
        if (pinter.state != PinterState::Idle || pinter.cold_crash_used)
        {
            stamp.rev = 1U;
        }
    }
    return stamp;
}

bool same_records(const std::array<PinterStatus, kPinterCount>& a,
                  const std::array<PinterStatus, kPinterCount>& b)
{
    for (size_t i = 0U; i < kPinterCount; ++i)
    {
        const PinterStatus& x = a[i];
        const PinterStatus& y = b[i];
        if (x.state != y.state || x.brew_index != y.brew_index ||
            x.brew_start_day != y.brew_start_day ||
            x.cold_crash_start_day != y.cold_crash_start_day ||
            x.conditioning_start_day != y.conditioning_start_day || x.ready_day != y.ready_day ||
            x.planned_brewing_days != y.planned_brewing_days ||
            x.planned_cold_crash_days != y.planned_cold_crash_days ||
            x.planned_conditioning_days != y.planned_conditioning_days ||
            x.cold_crash_used != y.cold_crash_used ||
            x.cold_crash_in_fridge != y.cold_crash_in_fridge)
        {
            return false;
        }
    }
    return true;
}

void adopt_records(std::array<PinterStatus, kPinterCount>& to,
                   const std::array<PinterStatus, kPinterCount>& from)
{
    for (size_t i = 0U; i < kPinterCount; ++i)
    {
        const std::array<char, 24> label = to[i].label;
        to[i] = from[i];
        to[i].label = label;
    }
}

bool format(const PinterSyncStamp& stamp, const std::array<PinterStatus, kPinterCount>& pinters,
            int8_t outhouse_offset_celsius, char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return false;
    }
    out[0] = '\0';
    // A unit name is a device name (letters, digits, - and _); anything else
    // is left out rather than escaped.
    std::array<char, sizeof(stamp.unit)> unit = {};
    size_t unit_length = 0U;
    for (size_t i = 0U; i + 1U < stamp.unit.size() && stamp.unit[i] != '\0'; ++i)
    {
        if (is_name_char(stamp.unit[i]))
        {
            unit[unit_length++] = stamp.unit[i];
        }
    }

    size_t used = 0U;
    const auto append = [&](int written)
    {
        if (written < 0 || static_cast<size_t>(written) >= out_size - used)
        {
            return false;
        }
        used += static_cast<size_t>(written);
        return true;
    };
    if (!append(std::snprintf(out, out_size,
                              "{\"v\":%lu,\"rev\":%lu,\"ts\":%lu,\"unit\":\"%s\",\"o\":%d,\"p\":[",
                              static_cast<unsigned long>(kSchemaVersion),
                              static_cast<unsigned long>(stamp.rev),
                              static_cast<unsigned long>(stamp.ts), unit.data(),
                              static_cast<int>(outhouse_offset_celsius))))
    {
        out[0] = '\0';
        return false;
    }
    for (size_t i = 0U; i < kPinterCount; ++i)
    {
        const PinterStatus& p = pinters[i];
        if (!append(std::snprintf(
                out + used, out_size - used, "%s[%u,%u,%lu,%lu,%lu,%lu,%u,%u,%u,%u,%u]",
                i == 0U ? "" : ",", static_cast<unsigned>(p.state),
                static_cast<unsigned>(p.brew_index), static_cast<unsigned long>(p.brew_start_day),
                static_cast<unsigned long>(p.cold_crash_start_day),
                static_cast<unsigned long>(p.conditioning_start_day),
                static_cast<unsigned long>(p.ready_day),
                static_cast<unsigned>(p.planned_brewing_days),
                static_cast<unsigned>(p.planned_cold_crash_days),
                static_cast<unsigned>(p.planned_conditioning_days), p.cold_crash_used ? 1U : 0U,
                p.cold_crash_in_fridge ? 1U : 0U)))
        {
            out[0] = '\0';
            return false;
        }
    }
    if (!append(std::snprintf(out + used, out_size - used, "]}")))
    {
        out[0] = '\0';
        return false;
    }
    return true;
}

std::optional<Shared> parse(std::string_view json)
{
    if (json.size() > kMaxPayloadBytes || number_field(json, "\"v\":") != kSchemaVersion)
    {
        return std::nullopt;
    }
    const std::optional<uint32_t> rev = number_field(json, "\"rev\":");
    const std::optional<uint32_t> ts = number_field(json, "\"ts\":");
    if (!rev.has_value() || !ts.has_value() || *rev == 0U)
    {
        return std::nullopt;
    }

    const std::optional<int32_t> offset = signed_field(json, "\"o\":");
    if (!offset.has_value() || *offset < kMinOuthouseOffsetCelsius ||
        *offset > kMaxOuthouseOffsetCelsius)
    {
        return std::nullopt;
    }

    Shared shared = {};
    shared.stamp.rev = *rev;
    shared.stamp.ts = *ts;
    shared.outhouse_offset_celsius = static_cast<int8_t>(*offset);

    constexpr std::string_view kUnitKey = "\"unit\":\"";
    const size_t unit_at = json.find(kUnitKey);
    if (unit_at == std::string_view::npos)
    {
        return std::nullopt;
    }
    size_t pos = unit_at + kUnitKey.size();
    size_t unit_length = 0U;
    while (pos < json.size() && json[pos] != '"')
    {
        if (!is_name_char(json[pos]) || unit_length + 1U >= shared.stamp.unit.size())
        {
            return std::nullopt;
        }
        shared.stamp.unit[unit_length++] = json[pos++];
    }
    if (pos >= json.size())
    {
        return std::nullopt;
    }

    constexpr std::string_view kListKey = "\"p\":[";
    const size_t list_at = json.find(kListKey);
    if (list_at == std::string_view::npos)
    {
        return std::nullopt;
    }
    pos = list_at + kListKey.size();
    for (size_t i = 0U; i < kPinterCount; ++i)
    {
        if ((i > 0U && !expect(json, pos, ',')) || !expect(json, pos, '['))
        {
            return std::nullopt;
        }
        std::array<uint32_t, kRecordFields> values = {};
        for (size_t f = 0U; f < kRecordFields; ++f)
        {
            if (f > 0U && !expect(json, pos, ','))
            {
                return std::nullopt;
            }
            const std::optional<uint32_t> value = read_number(json, pos);
            if (!value.has_value())
            {
                return std::nullopt;
            }
            values[f] = *value;
        }
        if (!expect(json, pos, ']') || !fill_record(shared.pinters[i], values))
        {
            return std::nullopt;
        }
    }
    if (!expect(json, pos, ']'))
    {
        return std::nullopt;
    }
    return shared;
}

} // namespace pinter_sync
