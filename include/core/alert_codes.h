#pragma once

#include <cstddef>
#include <cstdint>

/// @brief Every alert type the CCU can raise.
/// @details Each type has at most one entry in the active alert list, so the
/// list is sized from `Count` (NAV-6a). Adding a code here grows the list
/// with no other edit. Values are stored in `ActiveAlert::code`.
enum class AlertCode : uint8_t
{
    WifiDisconnected = 0,
    WifiAuthFailed,
    TimeNotSynced,
    HomeAssistantOffline,
    HomeAssistantUnauthorized,
    HomeAssistantEntityMissing,
    WeatherUnavailable,
    WeatherProviderWarning,
    WeatherTemperatureWarning,
    WeatherWindWarning,
    MqttOffline,
    KeypadLineFault,
    EnvironmentSensorFault,
    LocalPressureStormWarning,
    DisplayPipelineLag,
    StackLow,
    ShareDataUnavailable,
    PinterScheduleConflict,
    FirmwareUpdateRolledBack,
    HomeAssistantMessage,
    /// The CCU restarted on its own: watchdog, fault or brown-out (#155).
    UnexpectedRestart,
    /// A Controls key press HA refused or did not answer (#152).
    ControlFailed,
    /// A Met Office weather warning or Environment Agency flood warning is in
    /// force (#202).
    OfficialWeatherWarning,
    /// The heap came within `kHeapLowFreeBytes` of full at some point since
    /// boot (#206).
    HeapLow,
    /// Another unit has been offline for unit_fleet::kOfflineAlertMs (#210).
    UnitOffline,
    /// The units have run different firmware for unit_fleet::kMixedFirmwareMs
    /// (#210).
    MixedFirmware,
    /// The room's VOC Index has been Poor for kAirQualityPoorSamples (#157).
    AirQualityPoor,
    /// A Pinter cold crashing outside faces frost or a warm spell (#232).
    PinterColdCrashWeather,
    Count,
};

/// @brief Number of alert types, and so the most alerts that can be active.
inline constexpr size_t kAlertCodeCount = static_cast<size_t>(AlertCode::Count);
