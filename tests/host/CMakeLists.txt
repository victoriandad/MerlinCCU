# Host-side regression tests (issue #14). This is a deliberately separate,
# non-cross-compiling CMake project: it must build and run with the
# machine's native compiler, no Pico SDK / arm-none-eabi toolchain involved.
#
# Configure and run from this directory, e.g.:
#   cmake -S . -B build
#   cmake --build build
#   ctest --test-dir build --output-on-failure
cmake_minimum_required(VERSION 3.13)
project(MerlinCCUHostTests CXX)

## C++20 (not 17): the firmware build compiles with `-std=gnu++17`, whose GNU
# extensions accept designated initializers (panel_config.h's kPanel, several
# ConsoleModel status structs) that strict C++17 doesn't. MSVC has no
# GNU-extensions mode, so this host project targets C++20 instead, where
# designated initializers are standard -- issue #71.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(MERLIN_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)

add_executable(host_tests
    main.cpp
    test_alert_ordering.cpp
    test_keypad_matrix_decode.cpp
    test_config_persistence.cpp
    test_font_settings.cpp
    test_config_fields.cpp
    test_cert_pin.cpp
    test_date_time_math.cpp
    test_pinter_scheduling.cpp
    test_pinter_persistence.cpp
    test_pinter_sync.cpp
    test_cold_crash_weather.cpp
    test_alert_events.cpp
    test_calendar_navigation.cpp
    test_http_response.cpp
    test_weather_json_scan.cpp
    test_weather_normalisation.cpp
    test_weather_forecast_parser.cpp
    test_home_assistant_weather_parser.cpp
    test_open_meteo_parser.cpp
    test_bounded_json.cpp
    test_share_feed_parser.cpp
    test_text_utils.cpp
    test_golden_screens.cpp
    test_page_coverage.cpp
    test_pinter_controller.cpp
    test_alert_controller.cpp
    test_alert_history.cpp
    test_calendar_controller.cpp
    test_cursor_navigation.cpp
    test_settings_controller.cpp
    test_status_controller.cpp
    test_console_navigation.cpp
    test_geo_coordinates.cpp
    test_ha_request_plan.cpp
    test_house_weather.cpp
    test_ota_upload.cpp
    test_web_auth.cpp
    test_mqtt_commands.cpp
    test_ha_keys.cpp
    test_retry_backoff.cpp
    test_reset_reason.cpp
    test_png_encoder.cpp
    test_home_controls.cpp
    test_unit_fleet.cpp
    test_status_json.cpp
    test_weather_acks.cpp
    test_weather_icons.cpp
    test_weather_extremes.cpp
    test_raster_builder.cpp
    test_environment_calibration.cpp
    golden_test_support.cpp
    stubs/time_manager_stub.cpp
    stubs/config_manager_stub.cpp
    stubs/console_model_stub.cpp
    stubs/pinter_store_stub.cpp
    ${MERLIN_ROOT}/src/core/alert_ordering.cpp
    ${MERLIN_ROOT}/src/config/config_persistence.cpp
    ${MERLIN_ROOT}/src/config/config_fields.cpp
    ${MERLIN_ROOT}/src/config/geo_coordinates.cpp
    ${MERLIN_ROOT}/src/network/date_time_math.cpp
    ${MERLIN_ROOT}/src/core/pinter_scheduling.cpp
    ${MERLIN_ROOT}/src/core/pinter_persistence.cpp
    ${MERLIN_ROOT}/src/core/pinter_sync.cpp
    ${MERLIN_ROOT}/src/core/cold_crash_weather.cpp
    ${MERLIN_ROOT}/src/core/alert_events.cpp
    ${MERLIN_ROOT}/src/core/calendar_navigation.cpp
    ${MERLIN_ROOT}/src/network/ha_request_plan.cpp
    ${MERLIN_ROOT}/src/network/house_weather.cpp
    ${MERLIN_ROOT}/src/network/ota_upload.cpp
    ${MERLIN_ROOT}/src/network/web_auth.cpp
    ${MERLIN_ROOT}/src/network/mqtt_commands.cpp
    ${MERLIN_ROOT}/src/network/http_response.cpp
    ${MERLIN_ROOT}/src/network/weather_json_scan.cpp
    ${MERLIN_ROOT}/src/network/weather_normalisation.cpp
    ${MERLIN_ROOT}/src/network/weather_forecast_parser.cpp
    ${MERLIN_ROOT}/src/network/home_assistant_weather_parser.cpp
    ${MERLIN_ROOT}/src/network/open_meteo_parser.cpp
    ${MERLIN_ROOT}/src/network/bounded_json.cpp
    ${MERLIN_ROOT}/src/network/share_feed_parser.cpp
    ${MERLIN_ROOT}/src/sensors/local_conditions.cpp
    ${MERLIN_ROOT}/src/sensors/environment_calibration.cpp
    ${MERLIN_ROOT}/src/sensors/tap_to_wake.cpp
    ${MERLIN_ROOT}/src/display/framebuffer.cpp
    ${MERLIN_ROOT}/src/display/raster_builder.cpp
    ${MERLIN_ROOT}/src/display/screen_banners.cpp
    ${MERLIN_ROOT}/src/display/screens.cpp
    ${MERLIN_ROOT}/src/display/calendar_screens.cpp
    ${MERLIN_ROOT}/src/display/pinter_screens.cpp
    ${MERLIN_ROOT}/src/display/alert_screens.cpp
    ${MERLIN_ROOT}/src/display/local_conditions_screens.cpp
    ${MERLIN_ROOT}/src/display/shares_screens.cpp
    ${MERLIN_ROOT}/src/display/text_styles.cpp
    ${MERLIN_ROOT}/src/display/settings_screens.cpp
    ${MERLIN_ROOT}/src/display/status_screens.cpp
    ${MERLIN_ROOT}/src/display/weather_screens.cpp
    ${MERLIN_ROOT}/src/core/console_controller.cpp
    ${MERLIN_ROOT}/src/core/pinter_controller.cpp
    ${MERLIN_ROOT}/src/core/alert_controller.cpp
    ${MERLIN_ROOT}/src/core/alert_history.cpp
    ${MERLIN_ROOT}/src/core/calendar_controller.cpp
    ${MERLIN_ROOT}/src/core/settings_controller.cpp
    ${MERLIN_ROOT}/src/core/softkey_builders.cpp
    ${MERLIN_ROOT}/src/core/cursor_navigation.cpp
    ${MERLIN_ROOT}/src/core/status_controller.cpp
    ${MERLIN_ROOT}/src/core/weather_extremes.cpp
    ${MERLIN_ROOT}/src/core/reset_reason.cpp
    ${MERLIN_ROOT}/src/display/png_encoder.cpp
    ${MERLIN_ROOT}/src/display/weather_icons.cpp
    ${MERLIN_ROOT}/src/network/home_controls.cpp
    ${MERLIN_ROOT}/src/network/unit_fleet.cpp
    ${MERLIN_ROOT}/src/network/status_json.cpp
    ${MERLIN_ROOT}/src/network/weather_acks.cpp
    ${MERLIN_ROOT}/src/core/calendar_demo.cpp
    ${MERLIN_ROOT}/src/network/cert_pin.cpp
    ${MERLIN_ROOT}/src/core/ha_key_list.cpp
    ${MERLIN_ROOT}/src/core/home_controller.cpp
    ${MERLIN_ROOT}/src/core/page_table.cpp
)

target_include_directories(host_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${MERLIN_ROOT}/include
    ${MERLIN_ROOT}/include/core
    ${MERLIN_ROOT}/include/sensors
    ${MERLIN_ROOT}/include/config
    ${MERLIN_ROOT}/include/network
    ${MERLIN_ROOT}/include/display
    ${MERLIN_ROOT}/include/display/fonts
    ${MERLIN_ROOT}/config
)

# Golden-image (pixel snapshot) references live alongside the test sources,
# not under the build directory, so they survive a clean rebuild and are
# reviewable/diffable in version control -- see golden_test_support.h.
target_compile_definitions(host_tests PRIVATE
    MERLINCCU_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
)

# Issue #69: the only static-analysis net for this native build was previously
# .clang-tidy, which needs a manual/IDE invocation rather than running on
# every build. MSVC's /W4 and GCC/Clang's -Wall -Wextra are each the closest
# native equivalent for whichever compiler configures this project.
target_compile_options(host_tests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra>
)

enable_testing()
add_test(NAME host_tests COMMAND host_tests)
