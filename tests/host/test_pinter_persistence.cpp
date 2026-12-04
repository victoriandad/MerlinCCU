#include "pinter_persistence.h"

#include <cstddef>

#include "config_persistence.h"
#include "test_framework.h"

using pinter_persistence::PinterFlashCandidate;
using pinter_persistence::PinterFlashSlot;

namespace
{

std::array<PinterStatus, kPinterCount> make_sample_pinters()
{
    std::array<PinterStatus, kPinterCount> pinters = {};
    pinters[0].state = PinterState::Brewing;
    pinters[0].brew_index = 3U;
    pinters[0].brew_start_day = 100U;
    pinters[0].planned_brewing_days = 7U;
    return pinters;
}

/// @brief Builds a version 3 Pinter flash slot with a correct header and CRC.
PinterFlashSlot make_valid_slot(const std::array<PinterStatus, kPinterCount>& pinters,
                                uint32_t sequence)
{
    PinterSyncStamp stamp = {};
    stamp.rev = 5U;
    stamp.ts = 1764790000U;
    PinterFlashSlot slot = {};
    pinter_persistence::fill_slot(slot, pinters, stamp, -2, sequence);
    return slot;
}

/// @brief Builds a version 1 slot as firmware before #235 wrote it: the
/// Pinters alone, CRC over them only.
PinterFlashSlot make_version1_slot(const std::array<PinterStatus, kPinterCount>& pinters,
                                   uint32_t sequence)
{
    PinterFlashSlot slot = {};
    slot.magic = pinter_persistence::kPinterFlashMagic;
    slot.version = pinter_persistence::kPinterFlashVersionWithoutStamp;
    slot.sequence = sequence;
    slot.payload_size = sizeof(slot.payload.pinters);
    slot.payload.pinters = pinters;
    slot.crc32 = config_persistence::crc32(reinterpret_cast<const uint8_t*>(&slot.payload.pinters),
                                           sizeof(slot.payload.pinters));
    return slot;
}

} // namespace

HOST_TEST(pinter_flash_validate_slot_accepts_a_correctly_built_slot)
{
    const PinterFlashSlot slot = make_valid_slot(make_sample_pinters(), 7U);
    EXPECT_TRUE(pinter_persistence::validate_slot(slot));
}

HOST_TEST(pinter_flash_validate_slot_rejects_wrong_magic)
{
    PinterFlashSlot slot = make_valid_slot(make_sample_pinters(), 1U);
    slot.magic = 0xDEADBEEFU;
    EXPECT_FALSE(pinter_persistence::validate_slot(slot));
}

HOST_TEST(pinter_flash_validate_slot_rejects_wrong_version)
{
    PinterFlashSlot slot = make_valid_slot(make_sample_pinters(), 1U);
    slot.version = pinter_persistence::kPinterFlashVersion + 1U;
    EXPECT_FALSE(pinter_persistence::validate_slot(slot));
}

HOST_TEST(pinter_flash_validate_slot_rejects_a_flipped_bit_in_the_payload)
{
    // Simulates a torn/partial flash write or bit rot: header is intact but
    // the payload no longer matches its stored CRC.
    PinterFlashSlot slot = make_valid_slot(make_sample_pinters(), 1U);
    slot.payload.pinters[0].brew_start_day ^= 0x1U;
    EXPECT_FALSE(pinter_persistence::validate_slot(slot));
}

HOST_TEST(pinter_flash_validate_slot_rejects_wrong_payload_size)
{
    PinterFlashSlot slot = make_valid_slot(make_sample_pinters(), 1U);
    slot.payload_size = sizeof(slot.payload) - 1U;
    EXPECT_FALSE(pinter_persistence::validate_slot(slot));
}

HOST_TEST(pinter_flash_choose_newest_candidate_prefers_higher_sequence_when_both_valid)
{
    const auto pinters = make_sample_pinters();
    const PinterFlashCandidate older = {true, 3U, pinters, {}, 0};
    const PinterFlashCandidate newer = {true, 4U, pinters, {}, 0};

    const PinterFlashCandidate* chosen = pinter_persistence::choose_newest_candidate(older, newer);
    EXPECT_TRUE(chosen == &newer);

    const PinterFlashCandidate* chosen_reversed =
        pinter_persistence::choose_newest_candidate(newer, older);
    EXPECT_TRUE(chosen_reversed == &newer);
}

HOST_TEST(pinter_flash_choose_newest_candidate_falls_back_to_whichever_slot_is_valid)
{
    const auto pinters = make_sample_pinters();
    const PinterFlashCandidate valid = {true, 1U, pinters, {}, 0};
    const PinterFlashCandidate invalid = {false, 0U, {}, {}, 0};

    EXPECT_TRUE(pinter_persistence::choose_newest_candidate(valid, invalid) == &valid);
    EXPECT_TRUE(pinter_persistence::choose_newest_candidate(invalid, valid) == &valid);
}

HOST_TEST(pinter_flash_choose_newest_candidate_returns_null_when_neither_slot_is_valid)
{
    const PinterFlashCandidate a = {false, 0U, {}, {}, 0};
    const PinterFlashCandidate b = {false, 0U, {}, {}, 0};
    EXPECT_TRUE(pinter_persistence::choose_newest_candidate(a, b) == nullptr);
}

HOST_TEST(pinter_flash_validate_slot_rejects_a_flipped_bit_in_the_stamp)
{
    PinterFlashSlot slot = make_valid_slot(make_sample_pinters(), 1U);
    slot.payload.stamp.rev ^= 0x1U;
    EXPECT_FALSE(pinter_persistence::validate_slot(slot));
}

HOST_TEST(pinter_flash_candidate_from_slot_returns_the_saved_stamp)
{
    const PinterFlashCandidate candidate =
        pinter_persistence::candidate_from_slot(make_valid_slot(make_sample_pinters(), 9U));
    EXPECT_TRUE(candidate.valid);
    EXPECT_EQ(candidate.sequence, 9U);
    EXPECT_EQ(candidate.stamp.rev, 5U);
    EXPECT_EQ(candidate.stamp.ts, 1764790000U);
    EXPECT_TRUE(candidate.pinters[0].state == PinterState::Brewing);
    EXPECT_EQ(candidate.outhouse_offset_celsius, -2);
}

HOST_TEST(pinter_flash_version2_slot_loads_outside_with_no_offset)
{
    // As firmware before #232's fridge option wrote it: Pinters and stamp,
    // with junk where cold_crash_in_fridge now sits.
    auto pinters = make_sample_pinters();
    pinters[0].state = PinterState::ColdCrash;
    PinterFlashSlot slot = {};
    slot.magic = pinter_persistence::kPinterFlashMagic;
    slot.version = pinter_persistence::kPinterFlashVersionWithoutOffset;
    slot.sequence = 6U;
    slot.payload_size = offsetof(pinter_persistence::PinterFlashPayload, outhouse_offset_celsius);
    slot.payload.pinters = pinters;
    for (PinterStatus& pinter : slot.payload.pinters)
    {
        reinterpret_cast<uint8_t*>(&pinter)[offsetof(PinterStatus, cold_crash_in_fridge)] = 0xA5U;
    }
    slot.payload.stamp.rev = 3U;
    slot.payload.outhouse_offset_celsius = 0x7F;
    slot.crc32 = config_persistence::crc32(reinterpret_cast<const uint8_t*>(&slot.payload),
                                           slot.payload_size);
    const PinterFlashCandidate candidate = pinter_persistence::candidate_from_slot(slot);
    EXPECT_TRUE(candidate.valid);
    EXPECT_EQ(candidate.stamp.rev, 3U);
    EXPECT_EQ(candidate.outhouse_offset_celsius, 0);
    EXPECT_FALSE(candidate.pinters[0].cold_crash_in_fridge);
    EXPECT_TRUE(candidate.pinters[0].state == PinterState::ColdCrash);
}

HOST_TEST(pinter_flash_version1_slot_with_a_brew_loads_at_revision_1)
{
    // A panel updated from before #235 keeps its brews and offers them as
    // the household's list.
    const PinterFlashSlot slot = make_version1_slot(make_sample_pinters(), 4U);
    EXPECT_TRUE(pinter_persistence::validate_slot(slot));
    const PinterFlashCandidate candidate = pinter_persistence::candidate_from_slot(slot);
    EXPECT_TRUE(candidate.valid);
    EXPECT_EQ(candidate.stamp.rev, 1U);
    EXPECT_EQ(candidate.pinters[0].brew_index, 3U);
}

HOST_TEST(pinter_flash_version1_slot_all_idle_loads_at_revision_0)
{
    // An unused panel must never overwrite the household's list.
    const PinterFlashSlot slot = make_version1_slot({}, 4U);
    const PinterFlashCandidate candidate = pinter_persistence::candidate_from_slot(slot);
    EXPECT_TRUE(candidate.valid);
    EXPECT_EQ(candidate.stamp.rev, 0U);
}

HOST_TEST(pinter_flash_version1_slot_with_a_bad_crc_is_rejected)
{
    PinterFlashSlot slot = make_version1_slot(make_sample_pinters(), 4U);
    slot.payload.pinters[0].ready_day ^= 0x1U;
    EXPECT_FALSE(pinter_persistence::candidate_from_slot(slot).valid);
}
