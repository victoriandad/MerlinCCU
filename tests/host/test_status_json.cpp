#include "status_json.h"

#include <cstring>
#include <string>

#include "test_framework.h"

namespace
{

status_json::Status sample()
{
    status_json::Status status = {};
    status.unit = "merlinccu2";
    status.label = "Merlin CCU (Dev)";
    status.firmware = "cc3953d";
    status.board = "pico2_w";
    status.uptime_s = 3725U;
    status.wifi_connected = true;
    status.rssi_dbm = -61;
    status.ha_connected = true;
    status.mqtt_connected = false;
    status.free_heap = 12288U;
    status.current_page = "HOME";
    status.alerts_active = 2U;
    status.top_alert = "HEAP LOW";
    status.units_online = 1U;
    status.units_known = 2U;
    status.temperature_deci_c = 214;
    status.humidity_deci_pct = 480;
    status.pressure_deci_hpa = 10132;
    status.air_quality_fitted = true;
    status.air_quality = "normal";
    return status;
}

} // namespace

HOST_TEST(status_json_reports_every_field)
{
    char out[status_json::kMaxBytes] = {};
    EXPECT_TRUE(status_json::build(sample(), out, sizeof(out)));
    EXPECT_TRUE(std::string(out) ==
                "{\"unit\":\"merlinccu2\",\"label\":\"Merlin CCU (Dev)\",\"firmware\":\"cc3953d\","
                "\"board\":\"pico2_w\",\"uptime_s\":3725,\"wifi_connected\":true,\"rssi\":-61,"
                "\"ha_connected\":true,\"mqtt_connected\":false,\"free_heap\":12288,"
                "\"current_page\":\"HOME\",\"alerts_active\":2,\"top_alert\":\"HEAP LOW\","
                "\"units_online\":1,\"units_known\":2,\"temperature_c\":21.4,"
                "\"humidity_pct\":48.0,\"pressure_hpa\":1013.2,\"air_quality\":\"normal\"}\n");
}

HOST_TEST(status_json_escapes_text_and_gives_null_for_an_unknown_signal)
{
    status_json::Status status = sample();
    status.label = "Say \"hi\"\\\n";
    status.rssi_dbm.reset();
    status.top_alert = nullptr;
    char out[status_json::kMaxBytes] = {};
    EXPECT_TRUE(status_json::build(status, out, sizeof(out)));
    EXPECT_TRUE(std::strstr(out, "\"label\":\"Say \\\"hi\\\"\\\\\\u000a\"") != nullptr);
    EXPECT_TRUE(std::strstr(out, "\"rssi\":null") != nullptr);
    EXPECT_TRUE(std::strstr(out, "\"top_alert\":\"\"") != nullptr);
}

HOST_TEST(status_json_writes_negative_and_whole_readings_with_one_decimal)
{
    status_json::Status status = sample();
    status.temperature_deci_c = -5;
    status.humidity_deci_pct = 1000;
    char out[status_json::kMaxBytes] = {};
    EXPECT_TRUE(status_json::build(status, out, sizeof(out)));
    EXPECT_TRUE(std::strstr(out, "\"temperature_c\":-0.5,") != nullptr);
    EXPECT_TRUE(std::strstr(out, "\"humidity_pct\":100.0,") != nullptr);
}

HOST_TEST(status_json_gives_null_readings_without_a_sensor_or_a_reading)
{
    status_json::Status status = sample();
    status.temperature_deci_c.reset();
    status.humidity_deci_pct.reset();
    status.pressure_deci_hpa.reset();
    status.air_quality = nullptr;
    char out[status_json::kMaxBytes] = {};
    EXPECT_TRUE(status_json::build(status, out, sizeof(out)));
    EXPECT_TRUE(std::strstr(out, "\"temperature_c\":null,\"humidity_pct\":null,"
                                 "\"pressure_hpa\":null,\"air_quality\":null}") != nullptr);
}

HOST_TEST(status_json_leaves_out_air_quality_without_an_sgp40)
{
    status_json::Status status = sample();
    status.air_quality_fitted = false;
    char out[status_json::kMaxBytes] = {};
    EXPECT_TRUE(status_json::build(status, out, sizeof(out)));
    EXPECT_TRUE(std::strstr(out, "air_quality") == nullptr);
    EXPECT_TRUE(std::strstr(out, "\"pressure_hpa\":1013.2}\n") != nullptr);
}

HOST_TEST(status_json_fits_the_longest_ordinary_values)
{
    // Full-length label, unit and alert summary, the widest numbers, and the
    // longest air-quality state: the object must still fit kMaxBytes.
    status_json::Status status = sample();
    status.unit = "merlinccu123456";
    status.label = "Merlin CCU Workshop Annunciator";
    status.firmware = "0123456789ab+dirty";
    status.board = "pimoroni_pico_plus2_w_rp2350";
    status.uptime_s = 4294967295U;
    status.rssi_dbm = -100;
    status.free_heap = 4294967295U;
    status.current_page = "SCREEN SAVER";
    status.alerts_active = 255U;
    status.top_alert = "OFFICIAL WARNING RED WIND XX";
    status.units_online = 255U;
    status.units_known = 255U;
    status.temperature_deci_c = -400;
    status.humidity_deci_pct = 1000;
    status.pressure_deci_hpa = 11000;
    status.air_quality = "learning";
    char out[status_json::kMaxBytes] = {};
    EXPECT_TRUE(status_json::build(status, out, sizeof(out)));
}

HOST_TEST(status_json_gives_an_empty_object_when_the_buffer_is_too_small)
{
    char out[40] = {};
    EXPECT_FALSE(status_json::build(sample(), out, sizeof(out)));
    EXPECT_TRUE(std::string(out) == "{}\n");
}
