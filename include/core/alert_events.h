#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "alert_codes.h"
#include "console_model.h"

/// @brief Alerts as events for Home Assistant (#234): raised, cleared or
/// accepted, so an automation can tell a phone.
/// @details alert_controller queues an event at each change; mqtt_manager
/// publishes them, not retained, on `<prefix>/alert` for an MQTT event
/// entity. Pure, so host tests cover the queue and the payload.
namespace alert_events
{

/// @brief What happened to the alert. Order matches kEventTypesJson.
enum class Kind : uint8_t
{
    /// Went from clear to active, or became more severe while active.
    Raised = 0,
    Cleared,
    Accepted,
};

/// @brief The event types the HA entity declares.
inline constexpr char kEventTypesJson[] = "[\"raised\",\"cleared\",\"accepted\"]";

/// @brief One change to one alert.
struct Event
{
    AlertCode code = AlertCode::Count;
    Kind kind = Kind::Raised;
    AlertSeverity severity = AlertSeverity::None;
    /// Times it has been raised since last accepted (ActiveAlert::occurrence_count).
    uint8_t count = 0U;
    std::array<char, 32> summary = {};
};

/// @brief Events waiting for MQTT. Holds the newest kCapacity; an older one
/// is dropped when full, since a burst (a restart raising several at once)
/// matters less than what happens next.
class Queue
{
  public:
    static constexpr size_t kCapacity = 8U;

    void push(const Event& event);
    std::optional<Event> pop();
    void clear();
    size_t size() const
    {
        return count_;
    }

  private:
    std::array<Event, kCapacity> events_ = {};
    size_t head_ = 0U;
    size_t count_ = 0U;
};

/// @brief `raised`, `cleared` or `accepted`.
const char* kind_name(Kind kind);

/// @brief `message`, `warning` or `alert` (`none` for None).
const char* severity_name(AlertSeverity severity);

/// @brief A stable lower-case name for an alert code, e.g.
/// `pinter_cold_crash_weather`, for automations to match.
const char* code_slug(AlertCode code);

/// @brief True for alerts every panel raises alike from household data
/// (weather, warnings, the other units, the shared Pinters), so one panel
/// should report them, not all.
bool household(AlertCode code);

/// @brief What the payload says besides the event itself.
struct Context
{
    /// This panel's name, e.g. `merlinccu1`.
    const char* unit = "";
    /// The alert's detail text, for a raised event; may be empty.
    const char* detail = "";
    /// household(code).
    bool shared = false;
    /// Raised within kStartQuietMs of start-up: a restart re-raises what was
    /// already active, which an automation may not want to send again.
    bool at_start = false;
};

/// @brief After a restart, events raised this soon carry `at_start`.
inline constexpr uint32_t kStartQuietMs = 120000U;

/// @brief Writes the event as compact JSON with `event_type` first, as HA's
/// MQTT event entity expects. Text is JSON-escaped; a detail too long for
/// `out` is shortened, never the rest.
/// @return false only when even the shortest payload does not fit.
bool format(const Event& event, const Context& context, char* out, size_t out_size);

} // namespace alert_events
