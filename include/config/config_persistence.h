#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "config_manager.h"

/// @brief Pure flash-config persistence logic shared between the firmware and
/// host tests (see issue #14/#66 pattern): CRC, slot validation, legacy
/// migration, and settings sanitization. Knows nothing about actual flash
/// reads/writes or hardware addresses -- config_manager.cpp owns those and
/// calls into this for the decision logic. A bug here is user config data
/// loss on next boot, not a cosmetic glitch, which is why it's worth testing
/// directly against synthetic slot data rather than only via manual bring-up.
namespace config_persistence
{

inline constexpr uint32_t kConfigMagic = 0x4D434355U; // "MCCU"
inline constexpr uint16_t kConfigVersion = 12;
inline constexpr uint16_t kLegacyConfigVersion = 1;
inline constexpr uint16_t kLegacyConfigVersionV2 = 2;
inline constexpr uint16_t kLegacyConfigVersionV3 = 3;
inline constexpr uint16_t kLegacyConfigVersionV4 = 4;
inline constexpr uint16_t kLegacyConfigVersionV5 = 5;
inline constexpr uint16_t kLegacyConfigVersionV6 = 6;
inline constexpr uint16_t kLegacyConfigVersionV7 = 7;
inline constexpr uint16_t kLegacyConfigVersionV8 = 8;
inline constexpr uint16_t kLegacyConfigVersionV9 = 9;
inline constexpr uint16_t kLegacyConfigVersionV10 = 10;
inline constexpr uint16_t kLegacyConfigVersionV11 = 11;
inline constexpr uint16_t kMaxScreenSaverTimeoutMinutes = 120U;
inline constexpr char kDefaultDeviceName[] = "MerlinCCU";

/// @brief One flash-backed configuration slot (current version).
/// @details Two slots are alternated by sequence number so a power loss during
/// one write still leaves the previous complete configuration available.
struct ConfigSlot
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    RuntimeConfig settings;
};

/// @brief Runtime configuration layout used by config version 1.
/// @details This mirrors the previous flash payload exactly so existing saved
/// settings can be migrated when new fields are added.
struct LegacyRuntimeConfigV1
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    std::array<char, 32> admin_password;
    bool remote_config_enabled;
    bool require_admin_password;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, 128> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;
};

struct LegacyConfigSlotV1
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV1 settings;
};

/// @brief Runtime configuration layout used by config version 2.
/// @details This mirrors the RuntimeConfig payload as it existed immediately
/// before watched-share fields were added, so existing saved settings can be
/// migrated forward without losing Wi-Fi/integration credentials.
struct LegacyRuntimeConfigV2
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, 128> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    bool air_traffic_enabled;
    std::array<char, 64> air_traffic_host;
    uint16_t air_traffic_port;
    std::array<char, 128> air_traffic_api_key;
    std::array<char, 64> air_traffic_coordinates;
    uint16_t air_traffic_radius_nm;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;
};

struct LegacyConfigSlotV2
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV2 settings;
};

/// @brief Runtime configuration layout used by config version 3.
/// @details This mirrors the RuntimeConfig payload as it existed immediately
/// before the local share-price feed fields were added (issue #42), so
/// existing saved settings -- including the issue #9 watchlist -- migrate
/// forward without loss.
struct LegacyRuntimeConfigV3
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, 128> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    bool air_traffic_enabled;
    std::array<char, 64> air_traffic_host;
    uint16_t air_traffic_port;
    std::array<char, 128> air_traffic_api_key;
    std::array<char, 64> air_traffic_coordinates;
    uint16_t air_traffic_radius_nm;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;
};

struct LegacyConfigSlotV3
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV3 settings;
};

/// @brief Runtime configuration layout used by config version 4.
/// @details This mirrors the RuntimeConfig payload as it existed immediately
/// before the Home Assistant token grew from 128 to 256 bytes, so existing
/// saved settings migrate forward without loss.
struct LegacyRuntimeConfigV4
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, 128> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    bool air_traffic_enabled;
    std::array<char, 64> air_traffic_host;
    uint16_t air_traffic_port;
    std::array<char, 128> air_traffic_api_key;
    std::array<char, 64> air_traffic_coordinates;
    uint16_t air_traffic_radius_nm;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;

    bool shares_feed_enabled;
    std::array<char, 128> shares_feed_token;
};

struct LegacyConfigSlotV4
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV4 settings;
};

/// @brief Runtime configuration layout used by config version 5.
/// @details This mirrors the RuntimeConfig payload as it existed immediately
/// before the ADS-B air-traffic fields were removed (#166). Those fields are
/// dropped on migration; everything else carries forward.
struct LegacyRuntimeConfigV5
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, kHomeAssistantTokenCapacity> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    bool air_traffic_enabled;
    std::array<char, 64> air_traffic_host;
    uint16_t air_traffic_port;
    std::array<char, 128> air_traffic_api_key;
    std::array<char, 64> air_traffic_coordinates;
    uint16_t air_traffic_radius_nm;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;

    bool shares_feed_enabled;
    std::array<char, 128> shares_feed_token;
};

struct LegacyConfigSlotV5
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV5 settings;
};

/// @brief Runtime configuration layout used by config version 6.
/// @details This mirrors the RuntimeConfig payload as it existed immediately
/// before the web PIN fields were added (#158). Migration carries everything
/// forward with no PIN set.
struct LegacyRuntimeConfigV6
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, kHomeAssistantTokenCapacity> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;

    bool shares_feed_enabled;
    std::array<char, 128> shares_feed_token;
};

struct LegacyConfigSlotV6
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV6 settings;
};

/// @brief Runtime configuration layout used by config version 7: version 6
/// plus the web PIN (#158), before the HA key mask was added (#151).
/// Listed field by field rather than embedding LegacyRuntimeConfigV6, whose
/// tail padding would shift the PIN fields.
struct LegacyRuntimeConfigV7
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, kHomeAssistantTokenCapacity> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;

    bool shares_feed_enabled;
    std::array<char, 128> shares_feed_token;

    bool web_pin_set;
    std::array<uint8_t, kWebPinSaltBytes> web_pin_salt;
    std::array<uint8_t, kWebPinHashBytes> web_pin_hash;
};

struct LegacyConfigSlotV7
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV7 settings;
};

/// @brief Runtime configuration layout used by config version 8: version 7
/// plus the HA key mask (#151), before font choices were added (#123).
struct LegacyRuntimeConfigV8
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, kHomeAssistantTokenCapacity> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;

    bool shares_feed_enabled;
    std::array<char, 128> shares_feed_token;

    bool web_pin_set;
    std::array<uint8_t, kWebPinSaltBytes> web_pin_salt;
    std::array<uint8_t, kWebPinHashBytes> web_pin_hash;

    uint64_t ha_key_mask;
};

struct LegacyConfigSlotV8
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV8 settings;
};

/// @brief Runtime configuration layout used by config version 9: version 8
/// plus font choices (#123), before the HA certificate pin was added (#17).
struct LegacyRuntimeConfigV9
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, kHomeAssistantTokenCapacity> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;

    bool shares_feed_enabled;
    std::array<char, 128> shares_feed_token;

    bool web_pin_set;
    std::array<uint8_t, kWebPinSaltBytes> web_pin_salt;
    std::array<uint8_t, kWebPinHashBytes> web_pin_hash;

    uint64_t ha_key_mask;

    std::array<uint8_t, kFontChoiceCount> font_choices;
};

struct LegacyConfigSlotV9
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV9 settings;
};

/// @brief Runtime configuration layout used by config version 10: version 9
/// plus the HA certificate pin (#17), before sensor calibration (#157).
struct LegacyRuntimeConfigV10
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, kHomeAssistantTokenCapacity> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;

    bool shares_feed_enabled;
    std::array<char, 128> shares_feed_token;

    bool web_pin_set;
    std::array<uint8_t, kWebPinSaltBytes> web_pin_salt;
    std::array<uint8_t, kWebPinHashBytes> web_pin_hash;

    uint64_t ha_key_mask;

    std::array<uint8_t, kFontChoiceCount> font_choices;

    bool home_assistant_cert_pinned;
    std::array<uint8_t, 32> home_assistant_cert_sha256;
};

struct LegacyConfigSlotV10
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV10 settings;
};

/// @brief Runtime configuration layout used by config version 11: version 10
/// plus sensor calibration (#157), before tap to wake (#223).
/// Flat rather than wrapping v10, whose tail padding would move the fields.
struct LegacyRuntimeConfigV11
{
    std::array<char, 32> device_name;
    std::array<char, 32> device_label;
    std::array<char, 32> location;
    std::array<char, 32> room;
    bool remote_config_enabled;

    std::array<char, 33> wifi_ssid;
    std::array<char, 64> wifi_password;

    bool home_assistant_enabled;
    std::array<char, 64> home_assistant_host;
    uint16_t home_assistant_port;
    std::array<char, kHomeAssistantTokenCapacity> home_assistant_token;
    std::array<char, 64> home_assistant_entity_id;
    std::array<char, 64> home_assistant_self_entity_id;
    std::array<char, 64> weather_entity_id;
    std::array<char, 64> sun_entity_id;
    std::array<char, 64> weather_coordinates;

    bool mqtt_enabled;
    std::array<char, 64> mqtt_host;
    uint16_t mqtt_port;
    std::array<char, 64> mqtt_username;
    std::array<char, 64> mqtt_password;
    std::array<char, 32> mqtt_discovery_prefix;
    std::array<char, 64> mqtt_base_topic;

    WeatherSource weather_source;
    TimeZoneSelection time_zone;
    ScreenSaverSelection screen_saver;
    uint16_t screen_saver_timeout_minutes;

    uint8_t watched_share_count;
    std::array<WatchedShareConfig, kMaxWatchedShares> watched_shares;

    bool shares_feed_enabled;
    std::array<char, 128> shares_feed_token;

    bool web_pin_set;
    std::array<uint8_t, kWebPinSaltBytes> web_pin_salt;
    std::array<uint8_t, kWebPinHashBytes> web_pin_hash;

    uint64_t ha_key_mask;

    std::array<uint8_t, kFontChoiceCount> font_choices;

    bool home_assistant_cert_pinned;
    std::array<uint8_t, 32> home_assistant_cert_sha256;

    int16_t environment_temperature_offset_deci_celsius;
    int16_t environment_height_m;
};

struct LegacyConfigSlotV11
{
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    uint32_t sequence;
    uint32_t payload_size;
    uint32_t crc32;
    LegacyRuntimeConfigV11 settings;
};

/// @brief One flash slot's header verdict: whether it is valid and its sequence.
/// @details Holds no settings, so both slots can be compared without two
/// RuntimeConfig copies on the 4 KB core-0 stack (#164). Only the chosen slot
/// is then decoded.
struct ConfigCandidate
{
    bool valid;
    uint32_t sequence;
};

/// @brief Calculates a standard CRC-32 (IEEE 802.3 / zlib polynomial) over a byte buffer.
uint32_t crc32(const uint8_t* data, size_t length);

/// @brief Returns true when a stored slot header and payload are valid.
bool validate_slot(const ConfigSlot& slot);

/// @brief Returns true when a stored legacy (v1) slot header and payload are valid.
bool validate_legacy_slot_v1(const LegacyConfigSlotV1& slot);

/// @brief Returns true when a stored legacy (v2) slot header and payload are valid.
bool validate_legacy_slot_v2(const LegacyConfigSlotV2& slot);

/// @brief Returns true when a stored legacy (v3) slot header and payload are valid.
bool validate_legacy_slot_v3(const LegacyConfigSlotV3& slot);

/// @brief Returns true when a stored legacy (v4) slot header and payload are valid.
bool validate_legacy_slot_v4(const LegacyConfigSlotV4& slot);

/// @brief Returns true when a stored legacy (v5) slot header and payload are valid.
bool validate_legacy_slot_v5(const LegacyConfigSlotV5& slot);

/// @brief Returns true when a stored legacy (v11) slot header and payload are valid.
bool validate_legacy_slot_v11(const LegacyConfigSlotV11& slot);

/// @brief Converts a validated legacy (v11) settings payload to the current
/// layout, with tap to wake at its default.
RuntimeConfig migrate_legacy_settings_v11(const LegacyRuntimeConfigV11& legacy);

/// @brief Returns true when a stored legacy (v10) slot header and payload are valid.
bool validate_legacy_slot_v10(const LegacyConfigSlotV10& slot);

/// @brief Converts a validated legacy (v10) settings payload to the current
/// layout, with the environment sensor uncalibrated.
RuntimeConfig migrate_legacy_settings_v10(const LegacyRuntimeConfigV10& legacy);

/// @brief Returns true when a stored legacy (v9) slot header and payload are valid.
bool validate_legacy_slot_v9(const LegacyConfigSlotV9& slot);

/// @brief Converts a validated legacy (v9) settings payload to the current
/// layout, with no HA certificate pinned.
RuntimeConfig migrate_legacy_settings_v9(const LegacyRuntimeConfigV9& legacy);

/// @brief Returns true when a stored legacy (v8) slot header and payload are valid.
bool validate_legacy_slot_v8(const LegacyConfigSlotV8& slot);

/// @brief Converts a validated legacy (v8) settings payload to the current
/// layout, with every font at its default.
RuntimeConfig migrate_legacy_settings_v8(const LegacyRuntimeConfigV8& legacy);

/// @brief Returns true when a stored legacy (v7) slot header and payload are valid.
bool validate_legacy_slot_v7(const LegacyConfigSlotV7& slot);

/// @brief Converts a validated legacy (v7) settings payload to the current
/// layout, with no HA keys.
RuntimeConfig migrate_legacy_settings_v7(const LegacyRuntimeConfigV7& legacy);

/// @brief Returns true when a stored legacy (v6) slot header and payload are valid.
bool validate_legacy_slot_v6(const LegacyConfigSlotV6& slot);

/// @brief Converts a validated legacy (v6) settings payload to the current
/// layout, with no web PIN set.
RuntimeConfig migrate_legacy_settings_v6(const LegacyRuntimeConfigV6& legacy);

/// @brief Converts a validated legacy (v1) settings payload to the current layout.
RuntimeConfig migrate_legacy_settings(const LegacyRuntimeConfigV1& legacy);

/// @brief Converts a validated legacy (v2) settings payload to the current layout.
RuntimeConfig migrate_legacy_settings_v2(const LegacyRuntimeConfigV2& legacy);

/// @brief Converts a validated legacy (v3) settings payload to the current layout.
RuntimeConfig migrate_legacy_settings_v3(const LegacyRuntimeConfigV3& legacy);

/// @brief Converts a validated legacy (v4) settings payload to the current layout.
RuntimeConfig migrate_legacy_settings_v4(const LegacyRuntimeConfigV4& legacy);

/// @brief Converts a validated legacy (v5) settings payload to the current layout.
RuntimeConfig migrate_legacy_settings_v5(const LegacyRuntimeConfigV5& legacy);

/// @brief Returns the default watchlist seeded for new/migrated configurations.
/// @details Reproduces the single BAE Systems placeholder watched pre-#9, so
/// upgrading firmware or a factory reset does not silently empty the shares
/// page.
std::array<WatchedShareConfig, kMaxWatchedShares> default_watched_shares();

/// @brief Builds the factory/default configuration used when flash is empty.
RuntimeConfig make_default_settings();

/// @brief Mask for the part of the board's unique id used in default names.
inline constexpr uint32_t kUnitSuffixMask = 0xFFFFFFU;

/// @brief Gives a factory-fresh unit names no other unit shares (#149).
/// @details Several CCUs share one LAN and one Home Assistant. Without this,
/// every fresh unit would answer to the same host name and post to the same
/// HA self entity. `unit_suffix` comes from the board's unique id; its low 24
/// bits make the names, e.g. `merlin-3a4b5c`, `Merlin CCU 3A4B5C` and
/// `sensor.merlin_3a4b5c_status`. Saved configurations are never changed.
void apply_unit_defaults(RuntimeConfig& settings, uint32_t unit_suffix);

/// @brief Returns whether HA should be auto-enabled from configured credentials.
/// @details A previous web-form truncation bug could clear only the HA enable
/// checkbox while leaving host, token, and entity fields intact in flash. This
/// guard repairs that partial-save state so integration resumes automatically.
bool should_auto_enable_home_assistant(const RuntimeConfig& settings);

/// @brief Applies the same defaulting/clamping/migration rules every save goes through.
RuntimeConfig sanitize_settings(const RuntimeConfig& settings);

/// @brief Applies sanitize_settings() rules in place, without a copy.
void sanitize_settings_in_place(RuntimeConfig& settings);

/// @brief Fills the change record for a settings save (#158), e.g.
/// "21:45 web 192.168.1.23" or "--:-- panel" before the clock is set.
void record_change(config_manager::ChangeRecord& record, const TimeStatus& time,
                   config_manager::ChangeSource source, const char* detail);

/// @brief Chooses the newer of two read candidates, or nullptr if neither is valid.
/// @details The returned pointer aliases whichever input candidate won; the
/// caller must keep both candidates alive for as long as the result is used.
const ConfigCandidate* choose_newest_candidate(const ConfigCandidate& a, const ConfigCandidate& b);

} // namespace config_persistence
