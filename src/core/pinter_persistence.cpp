#include "pinter_persistence.h"

#include "config_persistence.h"
#include "pinter_sync.h"

namespace pinter_persistence
{

namespace
{

/// @brief Bytes of the payload a slot version covers, or 0 for an unknown one.
uint32_t payload_bytes(uint16_t version)
{
    if (version == kPinterFlashVersion)
    {
        return sizeof(PinterFlashPayload);
    }
    if (version == kPinterFlashVersionWithoutOffset)
    {
        return offsetof(PinterFlashPayload, outhouse_offset_celsius);
    }
    if (version == kPinterFlashVersionWithoutStamp)
    {
        return sizeof(PinterFlashPayload::pinters);
    }
    return 0U;
}

uint32_t payload_crc(const PinterFlashPayload& payload, uint32_t bytes)
{
    return config_persistence::crc32(reinterpret_cast<const uint8_t*>(&payload), bytes);
}

} // namespace

bool validate_slot(const PinterFlashSlot& slot)
{
    const uint32_t bytes = payload_bytes(slot.version);
    if (slot.magic != kPinterFlashMagic || bytes == 0U || slot.payload_size != bytes)
    {
        return false;
    }
    return slot.crc32 == payload_crc(slot.payload, bytes);
}

PinterFlashCandidate candidate_from_slot(const PinterFlashSlot& slot)
{
    if (!validate_slot(slot))
    {
        return {false, 0U, {}, {}, 0};
    }
    PinterFlashCandidate candidate = {true, slot.sequence, slot.payload.pinters,
                                      slot.payload.stamp, slot.payload.outhouse_offset_celsius};
    if (slot.version == kPinterFlashVersionWithoutStamp)
    {
        candidate.stamp = pinter_sync::migrated_stamp(slot.payload.pinters);
    }
    if (slot.version != kPinterFlashVersion)
    {
        // Older slots had padding where cold_crash_in_fridge now sits, and
        // no offset.
        candidate.outhouse_offset_celsius = 0;
        for (PinterStatus& pinter : candidate.pinters)
        {
            pinter.cold_crash_in_fridge = false;
        }
    }
    return candidate;
}

void fill_slot(PinterFlashSlot& slot, const std::array<PinterStatus, kPinterCount>& pinters,
               const PinterSyncStamp& stamp, int8_t outhouse_offset_celsius, uint32_t sequence)
{
    slot = {};
    slot.magic = kPinterFlashMagic;
    slot.version = kPinterFlashVersion;
    slot.sequence = sequence;
    slot.payload_size = sizeof(PinterFlashPayload);
    slot.payload.pinters = pinters;
    slot.payload.stamp = stamp;
    slot.payload.outhouse_offset_celsius = outhouse_offset_celsius;
    slot.crc32 = payload_crc(slot.payload, sizeof(PinterFlashPayload));
}

const PinterFlashCandidate* choose_newest_candidate(const PinterFlashCandidate& a,
                                                    const PinterFlashCandidate& b)
{
    if (!a.valid && !b.valid)
    {
        return nullptr;
    }
    if (a.valid && b.valid)
    {
        return (b.sequence > a.sequence) ? &b : &a;
    }
    return a.valid ? &a : &b;
}

} // namespace pinter_persistence
