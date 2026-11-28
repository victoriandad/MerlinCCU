#include "weather_screens.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "date_time_math.h"
#include "framebuffer.h"
#include "home_assistant_manager.h"
#include "panel_config.h"
#include "screens_shared.h"
#include "text_styles.h"
#include "ui_layout.h"
#include "weather_extremes.h"
#include "weather_icons.h"

namespace weather_screens
{

namespace
{

using screens::TextStyle;

/// @brief Top of the sunrise and sunset line, under the forecast rows.
constexpr int kSunTimesY = 244;

/// @brief Gap between the divider above the sun times and their text.
constexpr int kSunDividerGapY = 10;

/// @brief Parses a `HH:MM` string into minutes after midnight.
/// @details A tiny local parser keeps the firmware independent of heavier
/// locale/time helpers that are unnecessary on the Pico.
bool parse_clock_text_minutes(const char* text, int* out_minutes)
{
    if (text == nullptr || out_minutes == nullptr || std::strlen(text) < 5 || text[2] != ':')
    {
        return false;
    }

    const char kHourTens = text[0];
    const char kHourOnes = text[1];
    const char kMinuteTens = text[3];
    const char kMinuteOnes = text[4];

    if (kHourTens < '0' || kHourTens > '9' || kHourOnes < '0' || kHourOnes > '9' ||
        kMinuteTens < '0' || kMinuteTens > '9' || kMinuteOnes < '0' || kMinuteOnes > '9')
    {
        return false;
    }

    const int kHours = ((kHourTens - '0') * 10) + (kHourOnes - '0');
    const int kMinutes = ((kMinuteTens - '0') * 10) + (kMinuteOnes - '0');
    if (kHours < 0 || kHours > 23 || kMinutes < 0 || kMinutes > 59)
    {
        return false;
    }

    *out_minutes = (kHours * 60) + kMinutes;
    return true;
}

struct ForecastRenderEntry
{
    uint8_t forecast_index;
    int absolute_minutes;
};

struct ForecastRenderSlice
{
    std::array<ForecastRenderEntry, kWeatherForecastEntryCount> entries;
    uint8_t count;
    bool current_time_valid;
    int current_hour_floor;
};

/// @brief Where the conditions column starts: its icon, then its text.
/// Leaves room for the longest short name (weather_icons.h) before the
/// right margin.
constexpr int kConditionsX = 154;

/// @brief Gap between a condition's icon and its text.
constexpr int kIconTextGap = 2;

/// @brief Background kept around highlighted text (#202), as on an inverted
/// softkey.
constexpr int kHighlightPadX = 1;
constexpr int kHighlightPadY = 1;

// One table frame for every forecast period (BODY-3): header line, divider,
// first row and row pitch are shared; only the columns differ.
constexpr size_t kForecastVisibleRows = 10U;
/// @brief One forecast table column: where it starts and its header.
struct ForecastColumn
{
    int x;
    const char* header;
};

/// @brief Columns of a forecast table, left to right: when, temperature,
/// wind, and conditions.
using ForecastColumns = std::array<ForecastColumn, 4>;

// The wind unit is written the same way in both tables (TXT-6).
constexpr ForecastColumns kHourlyColumns = {{
    {ui_layout::kMarginX, "Time"},
    {60, "Temp"},
    {102, "Wind mph"},
    {kConditionsX, "Conditions"},
}};

// The day column is wider than the time column so "Tomorrow" fits.
constexpr ForecastColumns kDailyColumns = {{
    {ui_layout::kMarginX, "Day"},
    {66, "Temp"},
    {102, "Wind mph"},
    {kConditionsX, "Conditions"},
}};

/// @brief Returns the top of forecast table row `index`.
int forecast_row_y(size_t index)
{
    const ui_layout::TableFrame kTable = ui_layout::table_frame();
    return kTable.first_row_y + (static_cast<int>(index) * kTable.row_pitch);
}

/// @brief Reconstructs monotonic forecast minutes and drops stale pre-now rows.
/// @details Weather rows expose only local `HH:MM` text, so this helper rebuilds
/// a chronological timeline, then returns only the forward-looking slice that
/// matches the active local hour when clock sync data is available.
ForecastRenderSlice build_forecast_render_slice(const ConsoleState& console_state)
{
    ForecastRenderSlice slice = {};
    slice.count = 0;
    slice.current_time_valid = false;
    slice.current_hour_floor = 0;

    constexpr int kDayMinutes = 24 * 60;
    std::array<int, kWeatherForecastEntryCount> raw_minutes = {};
    std::array<int, kWeatherForecastEntryCount> absolute_minutes = {};
    const uint8_t kForecastCount =
        std::min(console_state.home_assistant_status.weather_forecast_count,
                 static_cast<uint8_t>(kWeatherForecastEntryCount));
    uint8_t parsed_count = 0;
    while (parsed_count < kForecastCount)
    {
        int parsed_minutes = 0;
        if (!parse_clock_text_minutes(
                console_state.home_assistant_status.weather_forecast[parsed_count].time_text.data(),
                &parsed_minutes))
        {
            break;
        }

        raw_minutes[parsed_count] = parsed_minutes;
        ++parsed_count;
    }

    if (parsed_count == 0)
    {
        return slice;
    }

    int current_minutes = 0;
    if (console_state.time_status.synced &&
        parse_clock_text_minutes(console_state.time_status.time_text.data(), &current_minutes))
    {
        slice.current_time_valid = true;
        slice.current_hour_floor = (current_minutes / 60) * 60;
    }

    if (slice.current_time_valid)
    {
        constexpr std::array<int, 3> kOffsetCandidates = {-kDayMinutes, 0, kDayMinutes};
        int best_offset = 0;
        int best_distance = 0x7fffffff;
        for (const int candidate_offset : kOffsetCandidates)
        {
            const int candidate_minutes = raw_minutes[0] + candidate_offset;
            const int candidate_distance = candidate_minutes > slice.current_hour_floor
                                               ? (candidate_minutes - slice.current_hour_floor)
                                               : (slice.current_hour_floor - candidate_minutes);
            if (candidate_distance < best_distance)
            {
                best_distance = candidate_distance;
                best_offset = candidate_offset;
            }
        }

        absolute_minutes[0] = raw_minutes[0] + best_offset;
    }
    else
    {
        absolute_minutes[0] = raw_minutes[0];
    }

    int day_offset = absolute_minutes[0] - raw_minutes[0];
    for (uint8_t i = 1; i < parsed_count; ++i)
    {
        int candidate_minutes = raw_minutes[i] + day_offset;
        while (candidate_minutes < absolute_minutes[i - 1])
        {
            day_offset += kDayMinutes;
            candidate_minutes = raw_minutes[i] + day_offset;
        }

        absolute_minutes[i] = candidate_minutes;
    }

    uint8_t first_future_index = 0;
    if (slice.current_time_valid)
    {
        while (first_future_index < parsed_count &&
               absolute_minutes[first_future_index] < slice.current_hour_floor)
        {
            ++first_future_index;
        }
    }

    for (uint8_t i = first_future_index; i < parsed_count; ++i)
    {
        slice.entries[slice.count] = {i, absolute_minutes[i]};
        ++slice.count;
    }

    return slice;
}

/// @brief Chooses representative hourly rows for the Next 24 Hours weather layout.
/// @details The provider cache holds up to 24 rows, but the EL320 page can only
/// show a readable subset. Sampling preserves the beginning and end of the
/// 24-hour window rather than merely showing the next few consecutive hours.
/// A sampled hour with no exceptional weather gives way to the first hour
/// since the previous row that has some (#202), so a gale or downpour between
/// samples is never hidden; the rows stay in time order.
uint8_t build_next_twenty_four_hours_forecast_sample(
    const ForecastRenderSlice& forecast_slice,
    const std::array<WeatherForecastEntry, kWeatherForecastEntryCount>& forecast,
    std::array<uint8_t, kForecastVisibleRows>& out_forecast_indices)
{
    out_forecast_indices.fill(0);
    if (forecast_slice.count == 0)
    {
        return 0;
    }

    constexpr int kDayMinutes = 24 * 60;
    const int period_end_minutes =
        (forecast_slice.current_time_valid ? forecast_slice.current_hour_floor
                                           : forecast_slice.entries[0].absolute_minutes) +
        kDayMinutes;
    std::array<uint8_t, kWeatherForecastEntryCount> next_twenty_four_hour_entries = {};
    uint8_t next_twenty_four_hour_entry_count = 0;
    for (uint8_t i = 0; i < forecast_slice.count; ++i)
    {
        if (forecast_slice.entries[i].absolute_minutes >= period_end_minutes)
        {
            break;
        }

        next_twenty_four_hour_entries[next_twenty_four_hour_entry_count] =
            forecast_slice.entries[i].forecast_index;
        ++next_twenty_four_hour_entry_count;
    }

    if (next_twenty_four_hour_entry_count == 0)
    {
        next_twenty_four_hour_entries[0] = forecast_slice.entries[0].forecast_index;
        next_twenty_four_hour_entry_count = 1;
    }

    const uint8_t max_rows = static_cast<uint8_t>(out_forecast_indices.size());
    if (next_twenty_four_hour_entry_count <= max_rows)
    {
        for (uint8_t i = 0; i < next_twenty_four_hour_entry_count; ++i)
        {
            out_forecast_indices[i] = next_twenty_four_hour_entries[i];
        }
        return next_twenty_four_hour_entry_count;
    }

    uint8_t previous_chosen = 0U;
    for (uint8_t row = 0; row < max_rows; ++row)
    {
        const uint8_t sample_index = static_cast<uint8_t>(
            (row * (next_twenty_four_hour_entry_count - 1U)) / (max_rows - 1U));
        uint8_t chosen = sample_index;
        if (row > 0U && forecast[next_twenty_four_hour_entries[sample_index]].hazards == 0U)
        {
            for (uint8_t skipped = previous_chosen + 1U; skipped < sample_index; ++skipped)
            {
                if (forecast[next_twenty_four_hour_entries[skipped]].hazards != 0U)
                {
                    chosen = skipped;
                    break;
                }
            }
        }
        out_forecast_indices[row] = next_twenty_four_hour_entries[chosen];
        previous_chosen = chosen;
    }

    return max_rows;
}

/// @brief Parses one `YYYY-MM-DD` date string used by daily forecast rows.
bool parse_forecast_iso_date(const char* date_text, int* out_year, int* out_month, int* out_day)
{
    if (date_text == nullptr || date_text[0] == '\0')
    {
        return false;
    }

    if (!(std::isdigit(static_cast<unsigned char>(date_text[0])) &&
          std::isdigit(static_cast<unsigned char>(date_text[1])) &&
          std::isdigit(static_cast<unsigned char>(date_text[2])) &&
          std::isdigit(static_cast<unsigned char>(date_text[3])) && date_text[4] == '-' &&
          std::isdigit(static_cast<unsigned char>(date_text[5])) &&
          std::isdigit(static_cast<unsigned char>(date_text[6])) && date_text[7] == '-' &&
          std::isdigit(static_cast<unsigned char>(date_text[8])) &&
          std::isdigit(static_cast<unsigned char>(date_text[9]))))
    {
        return false;
    }

    *out_year = ((date_text[0] - '0') * 1000) + ((date_text[1] - '0') * 100) +
                ((date_text[2] - '0') * 10) + (date_text[3] - '0');
    *out_month = ((date_text[5] - '0') * 10) + (date_text[6] - '0');
    *out_day = ((date_text[8] - '0') * 10) + (date_text[9] - '0');
    return *out_month >= 1 && *out_month <= 12 && *out_day >= 1 &&
           *out_day <= date_time_math::days_in_month(*out_year, *out_month);
}

/// @brief Days from today to a daily row's date, or the row number when the
/// clock is not set or the date cannot be read.
int32_t daily_days_ahead(uint8_t row_index, const char* date_text, const TimeStatus& time_status)
{
    int year = 0;
    int month = 0;
    int day = 0;
    if (!time_status.synced || !parse_forecast_iso_date(date_text, &year, &month, &day))
    {
        return row_index;
    }
    return date_time_math::days_from_civil(year, static_cast<unsigned>(month),
                                           static_cast<unsigned>(day)) -
           static_cast<int32_t>(time_status.local_epoch_day);
}

/// @brief Formats one day label for the Daily rows: `Today`, `Tomorrow`, then
/// weekday and day of the month (`Mon 30`, `Tue 1`).
/// @details Ten days repeat a weekday, so the day of the month tells them
/// apart; the Day column holds 8 characters.
const char* daily_label_text(int32_t days_ahead, const char* date_text, char* buffer,
                             size_t buffer_size)
{
    if (buffer == nullptr || buffer_size == 0)
    {
        return "";
    }

    int year = 0;
    int month = 0;
    int day = 0;
    if (!parse_forecast_iso_date(date_text, &year, &month, &day))
    {
        std::snprintf(buffer, buffer_size, "+%ldd", static_cast<long>(days_ahead));
        return buffer;
    }

    if (days_ahead == 0)
    {
        std::snprintf(buffer, buffer_size, "Today");
    }
    else if (days_ahead == 1)
    {
        std::snprintf(buffer, buffer_size, "Tomorrow");
    }
    else
    {
        const int weekday = date_time_math::weekday_from_ymd(year, month, day);
        std::snprintf(buffer, buffer_size, "%s %d",
                      date_time_math::kWeekdayAbbreviations[static_cast<size_t>(weekday)], day);
    }
    return buffer;
}

/// @brief Returns the best weather-source label available for the footer.
/// @details The provider HA names (e.g. MET Norway) takes priority, so the
/// footer credits the real forecast source.
const char* weather_source_label_text(const ConsoleState& console_state)
{
    if (console_state.weather_source == WeatherSource::OpenMeteo)
    {
        return "Open-Meteo";
    }

    if (console_state.home_assistant_status.weather_source_hint[0] != '\0')
    {
        return console_state.home_assistant_status.weather_source_hint.data();
    }

    return "Home Assistant";
}

/// @brief Returns whether there is enough sun-time data to render that section.
bool weather_sun_times_available(const ConsoleState& console_state)
{
    return console_state.home_assistant_status.sunrise_text[0] != '\0' ||
           console_state.home_assistant_status.sunset_text[0] != '\0';
}

/// @brief Draws sunrise and sunset information for the dedicated weather page.
/// @details The block collapses to one centred line when only one value is
/// available so the footer still looks intentional instead of half-empty.
void draw_weather_sun_times(uint8_t* fb, const ConsoleState& console_state)
{
    constexpr TextStyle kSunStyle = TextStyle::BodyValue;
    constexpr int kDividerY = kSunTimesY - kSunDividerGapY;
    char sunrise_label[24] = {};
    char sunset_label[24] = {};

    if (console_state.home_assistant_status.sunrise_text[0] != '\0')
    {
        std::snprintf(sunrise_label, sizeof(sunrise_label), "Sunrise %s",
                      console_state.home_assistant_status.sunrise_text.data());
    }

    if (console_state.home_assistant_status.sunset_text[0] != '\0')
    {
        std::snprintf(sunset_label, sizeof(sunset_label), "Sunset %s",
                      console_state.home_assistant_status.sunset_text.data());
    }

    if (sunrise_label[0] != '\0' && sunset_label[0] != '\0')
    {
        framebuffer::draw_hline(fb, ui_layout::kMarginX, ui_layout::kRightEdgeX, kDividerY, true);
        screens::draw_text(fb, ui_layout::kMarginX, kSunTimesY, sunrise_label, kSunStyle);
        screens::draw_right_aligned_text(fb, ui_layout::kRightEdgeX, kSunTimesY, sunset_label,
                                         kSunStyle);
        return;
    }

    const char* label = sunrise_label[0] != '\0' ? sunrise_label : sunset_label;
    if (label[0] == '\0')
    {
        return;
    }

    framebuffer::draw_hline(fb, ui_layout::kMarginX, ui_layout::kRightEdgeX, kDividerY, true);
    screens::draw_centered_text(fb, ui_layout::kCentreX, kSunTimesY, label, kSunStyle);
}

/// @brief Draws the weather-source attribution footer.
/// @details Provenance stays visible even on summary views so it is obvious
/// which backend is driving the weather data on the screen.
void draw_weather_source_footer(uint8_t* fb, const ConsoleState& console_state, uint32_t now_ms)
{

    // The fetcher owns the stale threshold and what counts as a failed fetch
    // (STATE-4). Both sources fill the same status struct, so this is right
    // for Open-Meteo as well as Home Assistant.
    char freshness_text[16] = {};
    screens::build_data_freshness_text(
        home_assistant_manager::weather_fetch_ok(console_state.home_assistant_status.weather_state),
        console_state.home_assistant_status.weather_last_success_ms, now_ms,
        home_assistant_manager::kWeatherStaleAfterMs, freshness_text, sizeof(freshness_text));

    // An official warning in force (#202) leads the footer, inverse, e.g.
    // "AMBER WIND", so it shows on every period of the page.
    int text_x = ui_layout::kMarginX;
    const WeatherWarnings& warnings = console_state.weather_warnings;
    if (warnings.level != WarningLevel::None && warnings.summary[0] != '\0')
    {
        constexpr int kWarningGapX = 6;
        const int kWidth = screens::text_width(warnings.summary.data(), TextStyle::Footer);
        framebuffer::fill_rect(
            fb, text_x - kHighlightPadX, ui_layout::kFooterLineY - kHighlightPadY,
            kWidth + (kHighlightPadX * 2),
            text_styles::line_height(TextStyle::Footer) + (kHighlightPadY * 2), true);
        screens::draw_text(fb, text_x, ui_layout::kFooterLineY, warnings.summary.data(),
                           TextStyle::Footer, false);
        text_x += kWidth + kHighlightPadX + kWarningGapX;
    }
    const int kRoom = ui_layout::kMarginX + ui_layout::kContentWidth - text_x;

    // One line only: a second line would rise into the row-5 PERIOD label
    // (#186). A source name too long for the line is shortened, ending in
    // "..", and the freshness is always kept whole.
    const char* source = weather_source_label_text(console_state);
    constexpr const char* kShortenedMark = "..";
    char footer_label[80] = {};
    std::snprintf(footer_label, sizeof(footer_label), "%s - %s", source, freshness_text);
    int keep = static_cast<int>(std::strlen(source));
    while (keep > 1 && screens::text_width(footer_label, TextStyle::Footer) > kRoom)
    {
        --keep;
        while (keep > 1 && source[keep - 1] == ' ')
        {
            --keep;
        }
        std::snprintf(footer_label, sizeof(footer_label), "%.*s%s - %s", keep, source,
                      kShortenedMark, freshness_text);
    }
    screens::draw_text(fb, text_x, ui_layout::kFooterLineY, footer_label, TextStyle::Footer);
}

/// @brief Converts a weather phrase to simple title case for display.
/// @details Home Assistant conditions can arrive in machine-friendly casing, so
/// this keeps user-facing weather text readable without affecting status labels.
void format_weather_phrase(const char* source, char* dest, size_t dest_size)
{
    if (dest == nullptr || dest_size == 0)
    {
        return;
    }

    if (source == nullptr || source[0] == '\0')
    {
        dest[0] = '\0';
        return;
    }

    bool new_word = true;
    size_t out_index = 0;
    for (size_t i = 0; source[i] != '\0' && out_index + 1 < dest_size; ++i)
    {
        char c = source[i];
        if (c == '_' || c == '-')
        {
            c = ' ';
        }

        if (c >= 'A' && c <= 'Z')
        {
            c = new_word ? c : static_cast<char>(c - 'A' + 'a');
        }
        else if (c >= 'a' && c <= 'z')
        {
            c = new_word ? static_cast<char>(c - 'a' + 'A') : c;
        }

        dest[out_index++] = c;
        new_word = (c == ' ');
    }

    dest[out_index] = '\0';
}

/// @brief Draws a forecast table's column headers and divider in the shared frame.
void draw_forecast_table_header(uint8_t* fb, const ForecastColumns& columns)
{
    const ui_layout::TableFrame kTable = ui_layout::table_frame();
    for (const ForecastColumn& column : columns)
    {
        screens::draw_text(fb, column.x, kTable.header_y, column.header, TextStyle::TableHeader);
    }
    framebuffer::draw_hline(fb, kTable.left_x, kTable.right_x, kTable.divider_y, true);
}

/// @brief Lights the box behind a highlighted cell `width` pixels wide whose
/// text starts at (`x`, `y`); the cell is then drawn dark on it (#202).
/// @details Every highlight is as tall as the conditions icon, which starts
/// a pixel above the text, so the cells of one row line up.
void draw_cell_highlight(uint8_t* fb, int x, int y, int width)
{
    const int kTextHeight = text_styles::line_height(TextStyle::TableCell);
    const int kTop = y - 1 - kHighlightPadY;
    const int kBottom =
        std::max(y + kTextHeight, y - 1 + weather_icons::kIconSize) + kHighlightPadY;
    framebuffer::fill_rect(fb, x - kHighlightPadX, kTop, width + (kHighlightPadX * 2),
                           kBottom - kTop, true);
}

/// @brief Draws one table cell's text, inverse when `highlighted`.
void draw_cell_text(uint8_t* fb, int x, int y, const char* text, bool highlighted)
{
    if (highlighted)
    {
        draw_cell_highlight(fb, x, y, screens::text_width(text, TextStyle::TableCell));
    }
    screens::draw_text(fb, x, y, text, TextStyle::TableCell, !highlighted);
}

/// @brief Draws one forecast table row: when, temperature, wind, conditions.
/// @details A recognised condition gets its icon (#10) and a short name that
/// fits beside it; anything else shows the provider's words, title-cased,
/// where the icon would be. A cell whose value is exceptional (`hazards`,
/// #202) is drawn inverse, each on its own, so a row with gales and heavy
/// rain shows both the wind and the conditions inverted.
void draw_forecast_table_row(uint8_t* fb, const ForecastColumns& columns, size_t index,
                             const char* when, const char* temperature, const char* wind,
                             const char* condition, weather_extremes::Hazards hazards)
{
    const int y = forecast_row_y(index);
    screens::draw_text(fb, columns[0].x, y, when, TextStyle::TableCell);
    draw_cell_text(fb, columns[1].x, y, temperature,
                   (hazards & weather_extremes::kTemperatureHazards) != 0U);
    draw_cell_text(fb, columns[2].x, y, wind, (hazards & weather_extremes::kWindHazards) != 0U);

    const bool kConditionHighlighted = (hazards & weather_extremes::kConditionHazards) != 0U;
    const int conditions_x = columns[3].x;
    const weather_icons::Condition kind = weather_icons::classify(condition);
    if (kind.icon != weather_icons::WeatherIcon::None)
    {
        const int kTextX = conditions_x + weather_icons::kIconSize + kIconTextGap;
        if (kConditionHighlighted)
        {
            draw_cell_highlight(fb, conditions_x, y,
                                (kTextX - conditions_x) +
                                    screens::text_width(kind.short_name, TextStyle::TableCell));
        }
        // The 9-pixel icon sits one pixel above the 7-pixel text, centred on it.
        weather_icons::draw(fb, conditions_x, y - 1, kind.icon, !kConditionHighlighted);
        screens::draw_text(fb, kTextX, y, kind.short_name, TextStyle::TableCell,
                           !kConditionHighlighted);
        return;
    }
    char formatted_condition[24] = {};
    format_weather_phrase(condition, formatted_condition, sizeof(formatted_condition));
    draw_cell_text(fb, conditions_x, y,
                   formatted_condition[0] != '\0' ? formatted_condition : condition,
                   kConditionHighlighted);
}

/// @brief Draws one hourly forecast entry as a table row.
void draw_hourly_forecast_row(uint8_t* fb, const WeatherForecastEntry& entry, size_t index)
{
    draw_forecast_table_row(fb, kHourlyColumns, index, entry.time_text.data(),
                            entry.temperature_text.data(), entry.wind_text.data(),
                            entry.condition_text.data(), entry.hazards);
}

/// @brief Draws the dense forecast table used by the Hourly range mode.
bool draw_hourly_forecast_period(uint8_t* fb, const ConsoleState& console_state,
                                 const ForecastRenderSlice& forecast_slice)
{
    if (forecast_slice.count == 0)
    {
        return false;
    }

    draw_forecast_table_header(fb, kHourlyColumns);

    const uint8_t row_count =
        std::min(forecast_slice.count, static_cast<uint8_t>(kForecastVisibleRows));
    for (uint8_t i = 0; i < row_count; ++i)
    {
        draw_hourly_forecast_row(fb,
                                 console_state.home_assistant_status
                                     .weather_forecast[forecast_slice.entries[i].forecast_index],
                                 i);
    }

    return true;
}

/// @brief Draws the Next 24 Hours range as a sampled hourly table.
bool draw_next_twenty_four_hours_forecast_period(uint8_t* fb, const ConsoleState& console_state,
                                                 const ForecastRenderSlice& forecast_slice)
{
    std::array<uint8_t, kForecastVisibleRows> forecast_sample_indices = {};
    const uint8_t row_count = build_next_twenty_four_hours_forecast_sample(
        forecast_slice, console_state.home_assistant_status.weather_forecast,
        forecast_sample_indices);
    if (row_count == 0)
    {
        return false;
    }

    draw_forecast_table_header(fb, kHourlyColumns);

    for (uint8_t i = 0; i < row_count; ++i)
    {
        draw_hourly_forecast_row(
            fb, console_state.home_assistant_status.weather_forecast[forecast_sample_indices[i]], i);
    }

    return true;
}

/// @brief Draws the Daily summary using provider-native daily forecast rows.
bool draw_daily_forecast_period(uint8_t* fb, const ConsoleState& console_state,
                                const ForecastRenderSlice& forecast_slice)
{
    (void)forecast_slice;

    const uint8_t row_count =
        std::min(console_state.home_assistant_status.weather_daily_forecast_count,
                 static_cast<uint8_t>(kWeatherDailyForecastEntryCount));
    if (row_count == 0)
    {
        return false;
    }

    draw_forecast_table_header(fb, kDailyColumns);

    // A provider may still list a day that has ended (the forecast was made
    // before midnight); with the clock set it is left out, so Today leads.
    char day_label[16] = {};
    size_t shown = 0U;
    for (uint8_t i = 0; i < row_count; ++i)
    {
        const WeatherDailyForecastEntry& entry =
            console_state.home_assistant_status.weather_daily_forecast[i];
        const int32_t days_ahead =
            daily_days_ahead(i, entry.date_text.data(), console_state.time_status);
        if (days_ahead < 0)
        {
            continue;
        }
        draw_forecast_table_row(
            fb, kDailyColumns, shown,
            daily_label_text(days_ahead, entry.date_text.data(), day_label, sizeof(day_label)),
            entry.temperature_text.data(), entry.wind_text.data(), entry.condition_text.data(),
            entry.hazards);
        ++shown;
    }

    return true;
}

/// @brief Draws weather forecast content for the active Hourly/Next 24 Hours/Daily range.
bool draw_weather_forecast_period(uint8_t* fb, const ConsoleState& console_state,
                                  const ForecastRenderSlice& forecast_slice)
{
    switch (console_state.weather_period)
    {
    case WeatherPeriod::Hourly:
        return draw_hourly_forecast_period(fb, console_state, forecast_slice);
    case WeatherPeriod::NextTwentyFourHours:
        return draw_next_twenty_four_hours_forecast_period(fb, console_state, forecast_slice);
    case WeatherPeriod::Daily:
        return draw_daily_forecast_period(fb, console_state, forecast_slice);
    }

    return false;
}

} // namespace

namespace
{

/// @brief True when the selected period has forecast rows to show.
bool weather_period_has_data(const ConsoleState& console_state,
                             const ForecastRenderSlice& forecast_slice)
{
    switch (console_state.weather_period)
    {
    case WeatherPeriod::Hourly:
        return forecast_slice.count > 0U;
    case WeatherPeriod::NextTwentyFourHours:
    {
        std::array<uint8_t, kForecastVisibleRows> sample = {};
        return build_next_twenty_four_hours_forecast_sample(
                   forecast_slice, console_state.home_assistant_status.weather_forecast, sample) >
               0U;
    }
    case WeatherPeriod::Daily:
        return console_state.home_assistant_status.weather_daily_forecast_count > 0U;
    }
    return false;
}

/// @brief Says where the selected source is set up, or null when it is set up.
/// @details Both sources are set up on the web config page (STATE-5): HA
/// weather arrives over MQTT (#153), Open-Meteo needs a location.
const char* weather_setup_hint(const ConsoleState& console_state)
{
    const HomeAssistantStatus& status = console_state.home_assistant_status;
    const bool kSourceOff = status.weather_state == HomeAssistantConnectionState::Unconfigured ||
                            status.weather_state == HomeAssistantConnectionState::Disabled;
    if (console_state.weather_source == WeatherSource::HomeAssistant)
    {
        return kSourceOff ? "Set up MQTT in web config" : nullptr;
    }
    if (kSourceOff)
    {
        // The status carries the saved coordinate text, empty when none is saved.
        return status.weather_entity_id[0] == '\0' ? "Set coordinates in web config"
                                                    : "Check coordinates in web config";
    }
    return nullptr;
}

} // namespace

WeatherPageMessage weather_page_message(const ConsoleState& console_state)
{
    constexpr const char* kWaitingHeadline = "WAITING FOR WEATHER";
    constexpr const char* kFailedHeadline = "WEATHER UNAVAILABLE";

    WeatherPageMessage message = {WeatherPageState::Forecast, nullptr, {}};
    const HomeAssistantStatus& status = console_state.home_assistant_status;
    auto set_message = [&message](WeatherPageState state, const char* headline,
                                  const char* hint)
    {
        message.state = state;
        message.headline = headline;
        std::snprintf(message.hint.data(), message.hint.size(), "%s", hint);
    };

    if (const char* setup_hint = weather_setup_hint(console_state); setup_hint != nullptr)
    {
        set_message(WeatherPageState::NotConfigured, "WEATHER NOT SET UP", setup_hint);
        return message;
    }

    if (weather_period_has_data(console_state, build_forecast_render_slice(console_state)))
    {
        return message;
    }

    // Transport detail (HTTP status, error codes) stays on Status
    // Integrations; this page uses operator wording.
    switch (status.weather_state)
    {
    case HomeAssistantConnectionState::Unauthorized:
        // Only HA weather has a login: the MQTT broker's.
        set_message(WeatherPageState::Failed, kFailedHeadline, "Check the MQTT login in web config");
        return message;
    case HomeAssistantConnectionState::Error:
        set_message(WeatherPageState::Failed, kFailedHeadline, "Details in Status > Integrations");
        return message;
    case HomeAssistantConnectionState::WaitingForWifi:
        set_message(WeatherPageState::Waiting, kWaitingHeadline, "Waiting for Wi-Fi");
        return message;
    case HomeAssistantConnectionState::Disabled:
    case HomeAssistantConnectionState::Unconfigured:
    case HomeAssistantConnectionState::Resolving:
    case HomeAssistantConnectionState::Connecting:
    case HomeAssistantConnectionState::Authorizing:
    case HomeAssistantConnectionState::Connected:
        break;
    }

    char hint[48] = {};
    if (status.weather_last_success_ms == 0U)
    {
        std::snprintf(hint, sizeof(hint), "Fetching from %s",
                      weather_source_label_text(console_state));
        set_message(WeatherPageState::Waiting, kWaitingHeadline, hint);
        return message;
    }

    if (status.weather_condition[0] != '\0')
    {
        char condition[32] = {};
        format_weather_phrase(status.weather_condition.data(), condition, sizeof(condition));
        if (status.weather_temperature[0] != '\0')
        {
            std::snprintf(hint, sizeof(hint), "Now: %s, %s", condition,
                          status.weather_temperature.data());
        }
        else
        {
            std::snprintf(hint, sizeof(hint), "Now: %s", condition);
        }
        set_message(WeatherPageState::CurrentOnly, "NO FORECAST", hint);
        return message;
    }

    std::snprintf(hint, sizeof(hint), "%s sent no forecast",
                  weather_source_label_text(console_state));
    set_message(WeatherPageState::NoData, "NO WEATHER DATA", hint);
    return message;
}

void draw_weather_page(uint8_t* fb, const ConsoleState& console_state, uint32_t now_ms)
{
    const WeatherPageMessage kMessage = weather_page_message(console_state);
    if (kMessage.state == WeatherPageState::Forecast)
    {
        (void)draw_weather_forecast_period(fb, console_state,
                                           build_forecast_render_slice(console_state));
        if (weather_sun_times_available(console_state))
        {
            draw_weather_sun_times(fb, console_state);
        }
    }
    else
    {
        screens::draw_empty_state(fb, kMessage.headline, kMessage.hint.data());
    }

    // Provenance and freshness stay in the footer once the source is set up.
    if (kMessage.state != WeatherPageState::NotConfigured)
    {
        draw_weather_source_footer(fb, console_state, now_ms);
    }
}

} // namespace weather_screens
