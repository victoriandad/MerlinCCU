#include "pinter_scheduling.h"

#include <algorithm>
#include <limits>

namespace pinter_scheduling
{

uint8_t brew_dock_count(const std::array<PinterStatus, kPinterCount>& pinters)
{
    uint8_t count = 0U;
    for (const PinterStatus& pinter : pinters)
    {
        if (pinter.state == PinterState::Brewing)
        {
            ++count;
        }
    }
    return count;
}

bool uses_fridge(PinterState state)
{
    return state == PinterState::Conditioning || state == PinterState::Ready;
}

bool occupies_fridge(const PinterStatus& pinter)
{
    return uses_fridge(pinter.state) ||
           (pinter.state == PinterState::ColdCrash && pinter.cold_crash_in_fridge);
}

uint8_t fridge_count(const std::array<PinterStatus, kPinterCount>& pinters)
{
    uint8_t count = 0U;
    for (const PinterStatus& pinter : pinters)
    {
        if (occupies_fridge(pinter))
        {
            ++count;
        }
    }
    return count;
}

uint8_t fridge_cold_crash_count(const std::array<PinterStatus, kPinterCount>& pinters)
{
    uint8_t count = 0U;
    for (const PinterStatus& pinter : pinters)
    {
        if (pinter.state == PinterState::ColdCrash && pinter.cold_crash_in_fridge)
        {
            ++count;
        }
    }
    return count;
}

bool cold_crashing_outside(const PinterStatus& pinter)
{
    return pinter.state == PinterState::ColdCrash && !pinter.cold_crash_in_fridge;
}

bool has_pending_cold_crash(const PinterStatus& pinter)
{
    return pinter.state == PinterState::Brewing && pinter.planned_cold_crash_days > 0U &&
           !pinter.cold_crash_used;
}

bool can_start(uint8_t dock_count)
{
    return dock_count < kPinterBrewDockCapacity;
}

bool can_enter_fridge(const PinterStatus& pinter, uint8_t fridge_count)
{
    if (pinter.state == PinterState::Brewing && has_pending_cold_crash(pinter))
    {
        return true;
    }
    if (pinter.state != PinterState::Brewing && pinter.state != PinterState::ColdCrash)
    {
        return false;
    }
    if (occupies_fridge(pinter))
    {
        // Cold crashing in the fridge: it keeps its slot to condition.
        return true;
    }

    return fridge_count < kPinterFridgeCapacity;
}

bool primary_action_enabled(const PinterStatus& pinter, uint8_t dock_count, uint8_t fridge_count)
{
    switch (pinter.state)
    {
    case PinterState::Idle:
        return can_start(dock_count);
    case PinterState::Brewing:
        if (has_pending_cold_crash(pinter))
        {
            return true;
        }
        return can_enter_fridge(pinter, fridge_count);
    case PinterState::ColdCrash:
        return can_enter_fridge(pinter, fridge_count);
    case PinterState::Conditioning:
    case PinterState::Ready:
    case PinterState::Consumed:
        return true;
    }

    return false;
}

SummaryCounts summarize(const std::array<PinterStatus, kPinterCount>& pinters)
{
    SummaryCounts counts = {0U, 0U, 0U, 0U};

    for (const PinterStatus& pinter : pinters)
    {
        switch (pinter.state)
        {
        case PinterState::Brewing:
            ++counts.brewing;
            break;
        case PinterState::ColdCrash:
            ++counts.cold_crash;
            break;
        case PinterState::Conditioning:
            ++counts.conditioning;
            break;
        case PinterState::Ready:
            ++counts.ready;
            break;
        case PinterState::Idle:
        case PinterState::Consumed:
            break;
        }
    }

    return counts;
}

bool advance_non_idle(PinterStatus& pinter, uint32_t today_epoch_day, uint8_t fridge_count)
{
    switch (pinter.state)
    {
    case PinterState::Idle:
        return false;
    case PinterState::Brewing:
        if (has_pending_cold_crash(pinter))
        {
            // Outside unless moved: the fridge has room for one cold crash.
            pinter.state = PinterState::ColdCrash;
            pinter.cold_crash_start_day = today_epoch_day;
            pinter.cold_crash_used = true;
            pinter.cold_crash_in_fridge = false;
            return true;
        }
        if (!can_enter_fridge(pinter, fridge_count))
        {
            return false;
        }
        pinter.state = PinterState::Conditioning;
        pinter.conditioning_start_day = today_epoch_day;
        return true;
    case PinterState::ColdCrash:
        if (!can_enter_fridge(pinter, fridge_count))
        {
            return false;
        }
        pinter.state = PinterState::Conditioning;
        pinter.conditioning_start_day = today_epoch_day;
        pinter.cold_crash_in_fridge = false;
        return true;
    case PinterState::Conditioning:
        pinter.state = PinterState::Ready;
        pinter.ready_day = today_epoch_day;
        return true;
    case PinterState::Ready:
        pinter.state = PinterState::Consumed;
        return true;
    case PinterState::Consumed:
        pinter.state = PinterState::Idle;
        pinter.brew_start_day = 0U;
        pinter.cold_crash_start_day = 0U;
        pinter.conditioning_start_day = 0U;
        pinter.ready_day = 0U;
        pinter.planned_brewing_days = 0U;
        pinter.planned_cold_crash_days = 0U;
        pinter.planned_conditioning_days = 0U;
        pinter.cold_crash_used = false;
        pinter.cold_crash_in_fridge = false;
        return true;
    }

    return false;
}

bool reset(PinterStatus& pinter, uint8_t default_brew_index)
{
    if (pinter.state == PinterState::Idle && !pinter.cold_crash_used)
    {
        return false;
    }

    pinter.state = PinterState::Idle;
    pinter.brew_index = default_brew_index;
    pinter.brew_start_day = 0U;
    pinter.cold_crash_start_day = 0U;
    pinter.conditioning_start_day = 0U;
    pinter.ready_day = 0U;
    pinter.planned_brewing_days = 0U;
    pinter.planned_cold_crash_days = 0U;
    pinter.planned_conditioning_days = 0U;
    pinter.cold_crash_used = false;
    pinter.cold_crash_in_fridge = false;
    return true;
}

uint32_t current_stage_target_day(const PinterStatus& pinter)
{
    switch (pinter.state)
    {
    case PinterState::Brewing:
        return pinter.brew_start_day + pinter.planned_brewing_days;
    case PinterState::ColdCrash:
        return pinter.cold_crash_start_day + pinter.planned_cold_crash_days;
    case PinterState::Conditioning:
        return pinter.conditioning_start_day + pinter.planned_conditioning_days;
    case PinterState::Idle:
    case PinterState::Ready:
    case PinterState::Consumed:
        return 0U;
    }

    return 0U;
}

uint8_t current_stage_planned_days(const PinterStatus& pinter)
{
    switch (pinter.state)
    {
    case PinterState::Brewing:
        return pinter.planned_brewing_days;
    case PinterState::ColdCrash:
        return pinter.planned_cold_crash_days;
    case PinterState::Conditioning:
        return pinter.planned_conditioning_days;
    case PinterState::Idle:
    case PinterState::Ready:
    case PinterState::Consumed:
        return 0U;
    }

    return 0U;
}

bool nudge_current_stage_days(PinterStatus& pinter, int delta)
{
    uint8_t* planned_days = nullptr;
    switch (pinter.state)
    {
    case PinterState::Brewing:
        planned_days = &pinter.planned_brewing_days;
        break;
    case PinterState::ColdCrash:
        planned_days = &pinter.planned_cold_crash_days;
        break;
    case PinterState::Conditioning:
        planned_days = &pinter.planned_conditioning_days;
        break;
    case PinterState::Idle:
    case PinterState::Ready:
    case PinterState::Consumed:
        return false;
    }

    const int next_value = static_cast<int>(*planned_days) + delta;
    if (next_value < 1 || next_value > static_cast<int>(std::numeric_limits<uint8_t>::max()))
    {
        return false;
    }

    *planned_days = static_cast<uint8_t>(next_value);
    return true;
}

StageBlock stage_block(const PinterStatus& pinter, PinterState target, uint8_t dock_count,
                       uint8_t fridge_count)
{
    const bool settable_target = target == PinterState::Brewing ||
                                 target == PinterState::ColdCrash ||
                                 target == PinterState::Conditioning ||
                                 target == PinterState::Ready;
    if (!settable_target || pinter.state == PinterState::Idle || pinter.state == target)
    {
        return StageBlock::NotAllowed;
    }
    if (uses_fridge(target) && !occupies_fridge(pinter) && fridge_count >= kPinterFridgeCapacity)
    {
        return StageBlock::FridgeFull;
    }
    if (target == PinterState::Brewing && dock_count >= kPinterBrewDockCapacity)
    {
        return StageBlock::DockFull;
    }
    return StageBlock::None;
}

bool set_stage(PinterStatus& pinter, PinterState target, uint32_t today_epoch_day,
               uint8_t dock_count, uint8_t fridge_count)
{
    if (stage_block(pinter, target, dock_count, fridge_count) != StageBlock::None)
    {
        return false;
    }

    // A stage keeps the date it was first reached; one never reached starts
    // today.
    const auto keep_or_today = [today_epoch_day](uint32_t& day)
    {
        if (day == 0U)
        {
            day = today_epoch_day;
        }
    };

    switch (target)
    {
    case PinterState::Brewing:
        keep_or_today(pinter.brew_start_day);
        pinter.cold_crash_start_day = 0U;
        pinter.conditioning_start_day = 0U;
        pinter.ready_day = 0U;
        pinter.cold_crash_used = false;
        break;
    case PinterState::ColdCrash:
        keep_or_today(pinter.cold_crash_start_day);
        pinter.conditioning_start_day = 0U;
        pinter.ready_day = 0U;
        pinter.cold_crash_used = true;
        pinter.planned_cold_crash_days = std::max<uint8_t>(pinter.planned_cold_crash_days, 1U);
        break;
    case PinterState::Conditioning:
        keep_or_today(pinter.conditioning_start_day);
        pinter.ready_day = 0U;
        break;
    case PinterState::Ready:
        keep_or_today(pinter.ready_day);
        break;
    case PinterState::Idle:
    case PinterState::Consumed:
        return false;
    }
    // A cold crash set here starts outside, as one started with COLD CRASH.
    pinter.cold_crash_in_fridge = false;
    pinter.state = target;
    return true;
}

PlaceBlock place_block(const PinterStatus& pinter, uint8_t fridge_count,
                       uint8_t fridge_cold_crash_count)
{
    if (pinter.state != PinterState::ColdCrash)
    {
        return PlaceBlock::NotCrashing;
    }
    if (!pinter.cold_crash_in_fridge && (fridge_count >= kPinterFridgeCapacity ||
                                         fridge_cold_crash_count >= kPinterFridgeColdCrashCapacity))
    {
        return PlaceBlock::FridgeFull;
    }
    return PlaceBlock::None;
}

bool toggle_crash_place(PinterStatus& pinter, uint8_t fridge_count,
                        uint8_t fridge_cold_crash_count)
{
    if (place_block(pinter, fridge_count, fridge_cold_crash_count) != PlaceBlock::None)
    {
        return false;
    }
    pinter.cold_crash_in_fridge = !pinter.cold_crash_in_fridge;
    return true;
}

} // namespace pinter_scheduling
