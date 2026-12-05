#include "web_config_server.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string_view>

#include "alert_controller.h"
#include "alert_history.h"
#include "cert_pin.h"
#include "config_fields.h"
#include "config_manager.h"
#include "console_controller.h"
#include "date_time_math.h"
#include "debug_logging.h"
#include "environment_calibration.h"
#include "environment_sensor_manager.h"
#include "firmware_version.h"
#include "framebuffer.h"
#include "geo_coordinates.h"
#include "ha_key_list.h"
#include "home_assistant_manager.h"
#include "input.h"
#include "local_conditions.h"
#include "lwip/ip_addr.h"
#include "lwip/memp.h"
#include "lwip/pbuf.h"
#include "lwip/stats.h"
#include "lwip/tcp.h"
#include "mbedtls/sha256.h"
#include "mqtt_manager.h"
#include "ota_manager.h"
#include "ota_upload.h"
#include "page_table.h"
#include "panel_config.h"
#include "pico/cyw43_arch.h"
#include "pico/rand.h"
#include "pico/time.h"
#include "png_encoder.h"
#include "psram.h"
#include "share_price_manager.h"
#include "status_json.h"
#include "tap_to_wake.h"
#include "text_styles.h"
#include "text_utils.h"
#include "web_auth.h"
#include "wifi_manager.h"

namespace web_config_server
{

namespace
{

constexpr uint16_t kHttpPort = 80;
constexpr size_t kRequestCapacity = 4096;
constexpr size_t kResponseCapacity = 24576;
/// @brief Longest text the HA certificate field takes: a formatted SHA-256
/// fingerprint with room for an openssl "sha256 Fingerprint=" prefix (#17).
constexpr size_t kCertPinInputLength = 128U;
constexpr u16_t kTcpWriteChunkMax = 1024;
// lwIP's own TCP retransmission/error detection can take tens of seconds to
// give up on a silently-vanished peer (a dropped Wi-Fi packet, or a browser
// abandoning a fetch without a clean FIN/RST reaching us). Nothing else frees
// a stuck singleton session in that case, since this server registers no
// tcp_poll callback today. kSessionIdleTimeoutMs bounds that with an
// app-level watchdog well below lwIP's own timeout, so one stalled preview
// poll can't block every other request for tens of seconds.
// last_activity is refreshed on every real recv/send progress (see
// on_recv/send_pending_response), so this only fires for a session making no
// progress. While the request is arriving the limit stays short, so a client
// that never finishes its request frees the slot quickly.
constexpr uint32_t kSessionIdleTimeoutMs = 1200U;
// Once a reply is being sent, progress waits on the client's ACKs. On a weak
// Wi-Fi link one lost segment waits a full lwIP retransmission timeout (about
// 1-3 s) before it is resent, so the 1.2 s limit cut larger pages (the home
// page, the preview) off part-way. A firmware upload waits on the sender's
// retransmissions the same way, so it gets the longer limit too. Preview
// frames are not held up by this: a new connection still pre-empts a
// low-priority reply (on_accept).
constexpr uint32_t kResponseIdleTimeoutMs = 8000U;
// tcp_poll's interval is in units of lwIP's coarse TCP timer (~500 ms), not
// milliseconds directly; 1 is the finest granularity available without
// changing lwIP's own TCP_SLOW_INTERVAL.
constexpr u8_t kSessionPollInterval = 1U;
constexpr char kHttpOkHeader[] =
    "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store, "
    "max-age=0\r\nPragma: no-cache\r\nConnection: close\r\n\r\n";
constexpr char kHttpBadRequestHeader[] = "HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain; "
                                         "charset=utf-8\r\nConnection: close\r\n\r\n";
constexpr char kHttpBinaryHeader[] =
    "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nCache-Control: no-store\r\n"
    "Connection: close\r\n\r\n";
constexpr char kHttpPbmHeader[] =
    "HTTP/1.1 200 OK\r\nContent-Type: image/x-portable-bitmap\r\nCache-Control: no-store\r\n"
    "Connection: close\r\n\r\n";
// The panel as a picture for Home Assistant dashboards and browsers (#159).
// A short max-age lets a dashboard showing several panels reuse one fetch.
constexpr char kHttpPngHeader[] =
    "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nCache-Control: max-age=2\r\n"
    "Connection: close\r\n\r\n";
constexpr char kHttpTextHeader[] =
    "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nConnection: close\r\n\r\n";
constexpr char kHttpJsonHeader[] =
    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nCache-Control: no-store\r\n"
    "Connection: close\r\n\r\n";
constexpr char kHttpBusyResponse[] =
    "HTTP/1.1 503 Service Unavailable\r\nContent-Type: text/plain; charset=utf-8\r\n"
    "Connection: close\r\nRetry-After: 1\r\n\r\nMerlinCCU web server is busy, retry shortly.\n";

struct WebSession
{
    tcp_pcb* pcb;
    size_t request_len;
    size_t response_len;
    size_t response_sent;
    bool close_pending;
    bool low_priority_response;
    // Updated on accept and on any recv/send progress; on_poll aborts the
    // session once this is older than kSessionIdleTimeoutMs, or
    // kResponseIdleTimeoutMs while a reply is being sent.
    absolute_time_t last_activity;
    // Firmware upload (#154): once a `POST /api/ota` request's headers pass,
    // the body bypasses `request` parsing. Received pbufs wait in ota_held,
    // unacknowledged, so the TCP window throttles the sender to the flash
    // write rate; update() copies them a sector at a time into `request`,
    // which then serves as the sector buffer.
    bool ota_upload;
    pbuf* ota_held;
    size_t ota_fill;
    uint32_t ota_remaining;
    // Holds whole sectors: the boot ROM wants 4 KB erase units, and a short
    // final sector is padded in place.
    alignas(4) char request[kRequestCapacity];
};
static_assert(kRequestCapacity == ota_upload::kSectorBytes,
              "the request buffer doubles as the upload's flash sector buffer");

tcp_pcb* g_listener = nullptr;
WebSession g_session = {};

// Web PIN login (#158). One request is handled at a time, so these are only
// touched from inside handle_request().
web_auth::SessionTable g_sessions;
web_auth::Lockout g_login_lockout;
// The current request's browser address, for the settings change record.
char g_peer_address[IPADDR_STRLEN_MAX] = {};

/// @brief Clears the singleton session, releasing a firmware upload's held
/// pbufs and abandoning the upload if it was still arriving.
/// @details Every path that drops a session (close, error, idle abort,
/// pre-emption, server stop) goes through here, so an upload cut off at any
/// point leaves the running firmware untouched and leaks nothing.
void reset_session()
{
    if (g_session.ota_held != nullptr)
    {
        pbuf_free(g_session.ota_held);
    }
    if (g_session.ota_upload)
    {
        ota_manager::abort();
    }
    g_session = {};
}
// PSRAM on boards that have it (#162): tcp_write() copies out of it
// (TCP_WRITE_FLAG_COPY), so lwIP and the Wi-Fi DMA never read it directly.
MERLIN_PSRAM_BSS char g_response[kResponseCapacity];
// Issue #104: high-water mark across every response shape this buffer
// serves (HTML pages, PBM/raw framebuffer dumps) -- see send_response_with_length().
size_t g_response_peak_len = 0;

/// @brief Maps web button identifiers to logical firmware button ids.
struct WebButtonBinding
{
    const char* web_id;
    ButtonId button_id;
};

constexpr size_t kLegacyDigitWebBindingCount = 10U;
constexpr size_t kWebButtonBindingCount =
    static_cast<size_t>(ButtonId::Count) + kLegacyDigitWebBindingCount;

constexpr std::array<WebButtonBinding, kWebButtonBindingCount> kWebButtonBindings = {{
    {"LeftTop", ButtonId::LeftTop},         {"LeftUpper", ButtonId::LeftUpper},
    {"LeftMiddle", ButtonId::LeftMiddle},   {"LeftLower", ButtonId::LeftLower},
    {"LeftBottom", ButtonId::LeftBottom},   {"RightTop", ButtonId::RightTop},
    {"RightUpper", ButtonId::RightUpper},   {"RightMiddle", ButtonId::RightMiddle},
    {"RightLower", ButtonId::RightLower},   {"RightBottom", ButtonId::RightBottom},
    {"Alert", ButtonId::Alert},             {"Test", ButtonId::Test},
    {"Brt", ButtonId::Brt},                 {"Dim", ButtonId::Dim},
    {"Ltrs", ButtonId::Ltrs},               {"BackStep", ButtonId::BackStep},
    {"CursorLeft", ButtonId::CursorLeft},   {"CursorRight", ButtonId::CursorRight},
    {"Slash", ButtonId::Slash},             {"Clr", ButtonId::Clr},
    {"AlphaA", ButtonId::AlphaA},           {"AlphaB", ButtonId::AlphaB},
    {"AlphaC", ButtonId::AlphaC},           {"AlphaD", ButtonId::AlphaD},
    {"AlphaE", ButtonId::AlphaE},           {"AlphaF", ButtonId::AlphaF},
    {"AlphaG", ButtonId::AlphaG},           {"AlphaH", ButtonId::AlphaH},
    {"AlphaI", ButtonId::AlphaI},           {"AlphaJ", ButtonId::AlphaJ},
    {"AlphaK", ButtonId::AlphaK},           {"AlphaL", ButtonId::AlphaL},
    {"AlphaM", ButtonId::AlphaM},           {"AlphaN", ButtonId::AlphaN},
    {"AlphaO", ButtonId::AlphaO},           {"AlphaP", ButtonId::AlphaP},
    {"AlphaQ", ButtonId::AlphaQ},           {"AlphaR", ButtonId::AlphaR},
    {"AlphaS", ButtonId::AlphaS},           {"AlphaT", ButtonId::AlphaT},
    {"AlphaU", ButtonId::AlphaU},           {"AlphaV", ButtonId::AlphaV},
    {"AlphaW", ButtonId::AlphaW},           {"AlphaX", ButtonId::AlphaX},
    {"AlphaY", ButtonId::AlphaY},           {"AlphaZ", ButtonId::AlphaZ},
    {"TFunc", ButtonId::TFunc},             {"Dot", ButtonId::Dot},
    {"Zero", ButtonId::Zero},               {"Spc", ButtonId::Spc},
    // Keep old preview pages and cached browser scripts working after the
    // internal model switched from number IDs to physical key IDs.
    {"Digit1", ButtonId::AlphaJ},           {"Digit2", ButtonId::AlphaK},
    {"Digit3", ButtonId::AlphaL},           {"Digit4", ButtonId::AlphaP},
    {"Digit5", ButtonId::AlphaQ},           {"Digit6", ButtonId::AlphaR},
    {"Digit7", ButtonId::AlphaV},           {"Digit8", ButtonId::AlphaW},
    {"Digit9", ButtonId::AlphaX},           {"Digit0", ButtonId::Zero},
}};

constexpr size_t kAlertLampIndex = static_cast<size_t>(LampId::AlertLamp);
constexpr size_t kTestLampIndex = static_cast<size_t>(LampId::TestLamp);

/// @brief Clears callbacks and closes a completed HTTP session.
/// @details lwIP raw TCP can reject `tcp_close` while buffers are still tight.
/// In that case the session is marked pending and the sent callback retries
/// once ACKs free enough space.
err_t close_session(WebSession* session, tcp_pcb* pcb)
{
    if (session == nullptr || pcb == nullptr)
    {
        return ERR_ARG;
    }

    const err_t rc = tcp_close(pcb);
    if (rc == ERR_OK)
    {
        // Disarm callbacks now rather than leaving them wired: tcp_close can
        // leave the pcb lingering in FIN_WAIT/TIME_WAIT with tcp_err/tcp_poll
        // still armed. If the singleton slot gets reused for a new session
        // before this pcb is fully gone, a late callback firing on the old
        // pcb would otherwise still see arg == &g_session and could clobber
        // the new session's state.
        tcp_arg(pcb, nullptr);
        tcp_recv(pcb, nullptr);
        tcp_sent(pcb, nullptr);
        tcp_err(pcb, nullptr);
        tcp_poll(pcb, nullptr, 0);
        if (g_session.pcb == pcb)
        {
            reset_session();
        }
    }
    else
    {
        // tcp_close can reject while send buffers are still tight; on_sent
        // retries once ACKs free space. Refresh last_activity here so the
        // idle-timeout poll doesn't mistake a legitimate close-retry wait for
        // a stalled connection and abort it (which would surface to the
        // browser as an RST instead of a clean close).
        session->close_pending = true;
        session->last_activity = get_absolute_time();
    }

    return rc;
}

/// @brief Queues as much of the pending HTTP response as lwIP can accept.
/// @details Pico W builds commonly have a TCP send buffer smaller than the
/// full configuration page, so the response must be dribbled out over sent
/// callbacks rather than written in a single `tcp_write` call.
err_t send_pending_response(WebSession* session, tcp_pcb* pcb)
{
    if (session == nullptr || pcb == nullptr)
    {
        return ERR_ARG;
    }

    bool wrote_any = false;

    while (session->response_sent < session->response_len)
    {
        const u16_t available = tcp_sndbuf(pcb);
        if (available == 0)
        {
            break;
        }

        const size_t remaining = session->response_len - session->response_sent;
        const auto writable =
            static_cast<u16_t>(std::min(remaining, static_cast<size_t>(available)));
        const u16_t chunk = std::min(writable, kTcpWriteChunkMax);

        const err_t rc =
            tcp_write(pcb, g_response + session->response_sent, chunk, TCP_WRITE_FLAG_COPY);
        if (rc == ERR_MEM)
        {
            PERIODIC_LOG("Web config tcp_write waiting for buffer space at %u/%u bytes\n",
                         static_cast<unsigned>(session->response_sent),
                         static_cast<unsigned>(session->response_len));
            break;
        }
        if (rc != ERR_OK)
        {
            PERIODIC_LOG("Web config tcp_write failed: %d\n", static_cast<int>(rc));
            tcp_abort(pcb);
            if (g_session.pcb == pcb)
            {
                reset_session();
            }
            return ERR_ABRT;
        }

        session->response_sent += chunk;
        wrote_any = true;
    }

    // Only refresh last_activity when bytes actually moved. This is called
    // once per main-loop tick from update() whenever a response is still
    // pending, not just from real lwIP send events; stamping unconditionally
    // would mask a genuinely stalled send (tcp_sndbuf staying at 0) from the
    // idle-timeout poll, reintroducing the hang this fix was meant to catch.
    if (wrote_any)
    {
        session->last_activity = get_absolute_time();
    }

    (void)tcp_output(pcb);
    if (session->response_sent >= session->response_len)
    {
        return close_session(session, pcb);
    }

    return ERR_OK;
}

err_t on_sent(void* arg, tcp_pcb* pcb, u16_t len)
{
    (void)len;
    auto* session = static_cast<WebSession*>(arg);
    if (session == nullptr)
    {
        return ERR_OK;
    }

    if (session->close_pending)
    {
        (void)close_session(session, pcb);
        return ERR_OK;
    }

    return send_pending_response(session, pcb);
}

/// @brief Aborts a preview-style transfer so control requests can take priority.
/// @details The preview framebuffer is deliberately lossy: the browser can
/// request another frame. Button/control requests should not wait behind a slow
/// frame response on the single-session Pico HTTP server.
void abort_active_session()
{
    if (g_session.pcb == nullptr)
    {
        return;
    }

    tcp_arg(g_session.pcb, nullptr);
    tcp_recv(g_session.pcb, nullptr);
    tcp_sent(g_session.pcb, nullptr);
    tcp_err(g_session.pcb, nullptr);
    tcp_abort(g_session.pcb);
    reset_session();
}

using text_utils::copy_text;

/// @brief Returns a lower-case hexadecimal value or -1 for non-hex characters.
int hex_value(char c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + 10;
    }
    return -1;
}

/// @brief Decodes the URL-encoded character at `in` and advances past it.
/// @details `+` is a space and `%XX` is one byte. A `%` without two hex
/// digits before `end` is kept as a literal `%`.
char next_form_char(const char*& in, const char* end)
{
    const char c = *in++;
    if (c == '+')
    {
        return ' ';
    }
    if (c == '%' && (end - in) >= 2)
    {
        const int hi = hex_value(in[0]);
        const int lo = hex_value(in[1]);
        if (hi >= 0 && lo >= 0)
        {
            in += 2;
            return static_cast<char>((hi << 4) | lo);
        }
    }
    return c;
}

/// @brief Returns whether the encoded name in [begin, end) decodes to `key`.
bool form_name_matches(const char* begin, const char* end, const char* key)
{
    const char* in = begin;
    while (in < end)
    {
        if (*key == '\0' || next_form_char(in, end) != *key)
        {
            return false;
        }
        ++key;
    }
    return *key == '\0';
}

/// @brief Appends formatted text to the response buffer.
bool append(char*& cursor, size_t& remaining, const char* format, ...)
{
    if (remaining == 0)
    {
        return false;
    }

    va_list args;
    va_start(args, format);
    const int written = std::vsnprintf(cursor, remaining, format, args);
    va_end(args);
    if (written < 0 || static_cast<size_t>(written) >= remaining)
    {
        return false;
    }

    cursor += written;
    remaining -= static_cast<size_t>(written);
    return true;
}

/// @brief Escapes a string for safe HTML attribute/body use.
void html_escape(const char* input, char* output, size_t output_size)
{
    if (output_size == 0)
    {
        return;
    }

    output[0] = '\0';
    size_t out = 0;
    const char* source = input != nullptr ? input : "";
    for (size_t i = 0; source[i] != '\0' && out + 1 < output_size; ++i)
    {
        const char* replacement = nullptr;
        switch (source[i])
        {
        case '&':
            replacement = "&amp;";
            break;
        case '<':
            replacement = "&lt;";
            break;
        case '>':
            replacement = "&gt;";
            break;
        case '"':
            replacement = "&quot;";
            break;
        default:
            output[out++] = source[i];
            output[out] = '\0';
            continue;
        }

        const size_t repl_len = std::strlen(replacement);
        if (out + repl_len >= output_size)
        {
            break;
        }
        std::memcpy(output + out, replacement, repl_len);
        out += repl_len;
        output[out] = '\0';
    }
}

/// @brief Appends `text` HTML-escaped straight into the response, so long
/// text needs no escape buffer of its own.
bool append_escaped(char*& cursor, size_t& remaining, const char* text)
{
    if (remaining == 0U)
    {
        return false;
    }
    html_escape(text, cursor, remaining);
    const size_t written = std::strlen(cursor);
    cursor += written;
    remaining -= written;
    return remaining > 1U;
}

/// @brief Returns the machine-readable token for one enum value.
const char* weather_token(WeatherSource source)
{
    switch (source)
    {
    case WeatherSource::HomeAssistant:
        return "home_assistant";
    case WeatherSource::OpenMeteo:
    case WeatherSource::MetNorway:
        return "open_meteo";
    }
    return "home_assistant";
}

const char* time_zone_token(TimeZoneSelection zone)
{
    switch (zone)
    {
    case TimeZoneSelection::AtlanticStandard:
        return "atlantic";
    case TimeZoneSelection::ArgentinaStandard:
        return "argentina";
    case TimeZoneSelection::SouthGeorgia:
        return "south_georgia";
    case TimeZoneSelection::Azores:
        return "azores";
    case TimeZoneSelection::EuropeLondon:
        return "london";
    case TimeZoneSelection::CentralEuropean:
        return "central_european";
    case TimeZoneSelection::EasternEuropean:
        return "eastern_european";
    case TimeZoneSelection::ArabiaStandard:
        return "arabia";
    case TimeZoneSelection::GulfStandard:
        return "gulf";
    }
    return "london";
}

const char* saver_token(ScreenSaverSelection saver)
{
    switch (saver)
    {
    case ScreenSaverSelection::Life:
        return "life";
    case ScreenSaverSelection::Clock:
        return "clock";
    case ScreenSaverSelection::Starfield:
        return "starfield";
    case ScreenSaverSelection::Matrix:
        return "matrix";
    case ScreenSaverSelection::Radar:
        return "radar";
    case ScreenSaverSelection::Rain:
        return "rain";
    case ScreenSaverSelection::Worms:
        return "worms";
    case ScreenSaverSelection::Random:
        return "random";
    }
    return "life";
}

/// @brief Appends one HTML option and marks it selected when appropriate.
bool append_option(char*& cursor, size_t& remaining, const char* value, const char* label,
                   const char* selected)
{
    return append(cursor, remaining, "<option value=\"%s\"%s>%s</option>", value,
                  std::strcmp(value, selected) == 0 ? " selected" : "", label);
}

/// @brief Identifies which of the CCU's web pages is currently being rendered.
enum class ConfigWebPage : uint8_t
{
    Config,
    PinterActivity,
    Preview,
    Firmware,
    Alerts,
};

/// @brief Emits a consistent top navigation bar linking between the CCU's web pages.
/// @details Only links to the other pages, not back to the current one, so the
/// same three pages stay reachable from every page without an inconsistent mix
/// of nav placement/styling per page (previously each page reinvented its own
/// subset of cross-links).
bool append_page_nav(char*& cursor, size_t& remaining, ConfigWebPage current_page)
{
    bool ok = append(cursor, remaining, "<nav class=\"tools\">");
    if (current_page != ConfigWebPage::Config)
    {
        ok = ok && append(cursor, remaining, "<a class=\"ghost\" href=\"/config\">Config</a>");
    }
    if (current_page != ConfigWebPage::PinterActivity)
    {
        ok = ok &&
             append(cursor, remaining, "<a class=\"ghost\" href=\"/pinter\">Pinter Activity</a>");
    }
    if (current_page != ConfigWebPage::Preview)
    {
        ok = ok &&
             append(cursor, remaining, "<a class=\"ghost\" href=\"/preview\">Display Preview</a>");
    }
    if (current_page != ConfigWebPage::Firmware)
    {
        ok = ok && append(cursor, remaining, "<a class=\"ghost\" href=\"/firmware\">Firmware</a>");
    }
    if (current_page != ConfigWebPage::Alerts)
    {
        ok = ok && append(cursor, remaining, "<a class=\"ghost\" href=\"/alerts\">Alerts</a>");
    }
    return ok && append(cursor, remaining, "</nav>");
}

/// @brief Styles shared by the card pages (Firmware, Alerts).
constexpr char kCardPageStyle[] =
    ":root{color-scheme:dark;--panel:#111f1b;--line:#2b4a41;--text:#eefbf3;"
    "--muted:#8eb5a7;--accent:#b7ff57}*{box-sizing:border-box}body{margin:0;background:"
    "#08110f;font:15px/1.45 'Segoe UI',Tahoma,sans-serif;color:var(--text)}"
    ".wrap{max-width:720px;margin:0 auto;padding:32px 16px 48px}h1{margin:0 0 16px;"
    "font-size:28px;letter-spacing:.04em}.card{background:var(--panel);border:1px solid "
    "var(--line);border-radius:18px;padding:18px;margin-bottom:16px}.card h2{margin:0 0 "
    "12px;font-size:15px;letter-spacing:.12em;text-transform:uppercase;color:var(--accent)}"
    "dl{display:grid;grid-template-columns:auto 1fr;gap:6px 16px;margin:0}dt{color:"
    "var(--muted);font-size:12px;text-transform:uppercase;letter-spacing:.08em}dd{margin:0}"
    "label{display:block;color:var(--muted);font-size:12px;text-transform:uppercase;"
    "letter-spacing:.08em;margin:11px 0 5px}input{width:100%;border:1px solid #315348;"
    "background:#0a1411;color:var(--text);border-radius:10px;padding:10px 11px;font:inherit}"
    "button{margin-top:14px;border:0;border-radius:999px;background:var(--accent);color:"
    "#09110d;font-weight:800;padding:12px 20px}.tools{display:flex;gap:10px;flex-wrap:wrap;"
    "margin-bottom:18px}.ghost{border:1px solid var(--line);border-radius:999px;padding:"
    "11px 16px;color:var(--text);text-decoration:none;font-weight:700;font-size:12px;"
    "text-transform:uppercase}.hint{font-size:12px;color:var(--muted)}#m{margin-top:12px;"
    "font-weight:700;color:var(--accent);white-space:pre-wrap}.alert{border-top:1px solid "
    "var(--line);padding:10px 0}.alert:first-of-type{border-top:0}.alert b{color:"
    "var(--accent)}.alert p{margin:6px 0 0;white-space:pre-wrap}";

/// @brief Names a firmware slot for the Firmware page.
const char* slot_name(int8_t slot)
{
    switch (slot)
    {
    case 0:
        return "A";
    case 1:
        return "B";
    default:
        return "none";
    }
}

/// @brief Builds the Firmware page: running slot, last update outcome and
/// the upload form (#154).
/// @details The upload is a raw `POST /api/ota` of the `.bin` file with the
/// token in a header, the same request a script sends. The page then polls
/// `/ping` until the CCU is back.
bool build_firmware_page()
{
    const FirmwareStatus firmware = ota_manager::status();
    const bool token_set = !ota_manager::upload_token().empty();
    const uint32_t spare_bytes = ota_manager::spare_slot_bytes();
    const char* state_text = "Confirmed";
    if (!firmware.partitioned)
    {
        state_text = "No A/B partition table: flash over USB once (docs/ota.md)";
    }
    else if (firmware.trial)
    {
        state_text = "On trial: confirms once Wi-Fi is up";
    }
    else if (firmware.rolled_back)
    {
        state_text = "Last update failed; back on the previous firmware";
    }
    const char* upload_text = "Ready";
    if (!token_set)
    {
        upload_text = "Off: no token built in (config/ota_credentials.h)";
    }
    else if (spare_bytes == 0U)
    {
        upload_text = "Unavailable until the state above is resolved";
    }

    char* cursor = g_response;
    size_t remaining = sizeof(g_response);
    bool ok = append(cursor, remaining,
                     "%s<!doctype html><html><head><meta name=\"viewport\" content=\"width="
                     "device-width,initial-scale=1\"><title>Merlin CCU Firmware</title><style>%s"
                     "</style></head><body><main class=\"wrap\"><h1>Firmware</h1>",
                     kHttpOkHeader, kCardPageStyle);
    ok = ok && append_page_nav(cursor, remaining, ConfigWebPage::Firmware);
    ok = ok && append(cursor, remaining,
                      "<section class=\"card\"><h2>Running</h2><dl><dt>Version</dt><dd>%s</dd>"
                      "<dt>Slot</dt><dd>%s</dd>"
                      "<dt>State</dt><dd>%s</dd><dt>Upload</dt><dd>%s</dd><dt>Spare slot</dt>"
                      "<dd>%lu KB</dd></dl></section>",
                      firmware.version.data(), slot_name(firmware.slot), state_text, upload_text,
                      static_cast<unsigned long>(spare_bytes / 1024U));
    ok = ok &&
         append(cursor, remaining,
                "<section class=\"card\"><h2>Upload</h2><label>Firmware image (.bin)</label>"
                "<input id=\"f\" type=\"file\" accept=\".bin\"><label>Upload token</label>"
                "<input id=\"t\" type=\"password\" autocomplete=\"off\"><button id=\"u\">"
                "Upload and restart</button><div id=\"m\"></div><p class=\"hint\">Use "
                "MerlinCCU.bin from the build folder, not the .uf2 or .elf. The CCU writes it "
                "to the spare slot, restarts into it, and keeps it once Wi-Fi is up. If it "
                "does not come up, the CCU goes back to the current firmware.</p></section>"
                "<script>const m=document.getElementById('m');"
                "function wait(){let n=0;const tick=async()=>{n++;try{const r=await fetch("
                "'/ping',{cache:'no-store'});if(r.ok&&n>2){m.textContent+='\\nBack online. "
                "Reload this page in a minute to check it confirmed.';return}}catch(e){}"
                "if(n<60){setTimeout(tick,2000)}};setTimeout(tick,5000)}"
                "document.getElementById('u').onclick=async()=>{const f=document."
                "getElementById('f').files[0];if(!f){m.textContent='Choose the .bin file "
                "first.';return}m.textContent='Uploading '+Math.round(f.size/1024)+' KB...';"
                "try{const r=await fetch('/api/ota',{method:'POST',headers:{'X-OTA-Token':"
                "document.getElementById('t').value,'Content-Type':'application/octet-stream'}"
                ",body:f});m.textContent=await r.text();if(r.ok){wait()}}catch(e){"
                "m.textContent='Upload failed: '+e}};</script></main></body></html>");
    return ok;
}

/// @brief Lower-case severity word for the Alerts page and /api/alerts.
const char* severity_word(AlertSeverity severity)
{
    switch (severity)
    {
    case AlertSeverity::Alert:
        return "alert";
    case AlertSeverity::Warning:
        return "warning";
    case AlertSeverity::Message:
    case AlertSeverity::None:
        break;
    }
    return "message";
}

/// @brief Room kept for one more alert on the Alerts page: its summary and
/// detail with every character escaped, plus its markup.
constexpr size_t kAlertsPageEntryReserve = 2600U;

/// @brief Builds the Alerts page: active alerts as the panel lists them,
/// then past alerts newest first, each with its full detail (#203).
/// @details Text is escaped straight into the response. If the response
/// fills, the rest are counted rather than cut off mid-entry.
bool build_alerts_page()
{
    const ConsoleState& console = console_controller::state();

    char* cursor = g_response;
    size_t remaining = sizeof(g_response);
    bool ok = append(cursor, remaining,
                     "%s<!doctype html><html><head><meta name=\"viewport\" content=\"width="
                     "device-width,initial-scale=1\"><title>Merlin CCU Alerts</title><style>%s"
                     "</style></head><body><main class=\"wrap\"><h1>Alerts</h1>",
                     kHttpOkHeader, kCardPageStyle);
    ok = ok && append_page_nav(cursor, remaining, ConfigWebPage::Alerts);

    std::array<uint8_t, kActiveAlertCapacity> order = {};
    uint8_t active_count = 0U;
    alert_controller::build_display_indices(console, order, &active_count);
    ok = ok && append(cursor, remaining, "<section class=\"card\"><h2>Active</h2>");
    if (active_count == 0U)
    {
        ok = ok && append(cursor, remaining, "<p class=\"hint\">None.</p>");
    }
    for (uint8_t i = 0U; ok && i < active_count; ++i)
    {
        const ActiveAlert& alert = console.active_alerts[order[i]];
        if (remaining < kAlertsPageEntryReserve)
        {
            ok = append(cursor, remaining, "<p class=\"hint\">%u more; see the panel.</p>",
                        static_cast<unsigned>(active_count - i));
            break;
        }
        char raised[20] = {};
        char times[24] = {};
        alert_history::format_date_time(alert.raised_minute, raised, sizeof(raised));
        if (alert.occurrence_count > 1U)
        {
            std::snprintf(times, sizeof(times), ", %u times",
                          static_cast<unsigned>(alert.occurrence_count));
        }
        ok = append(cursor, remaining, "<div class=\"alert\"><b>") &&
             append_escaped(cursor, remaining, alert.summary.data()) &&
             append(cursor, remaining, "</b> %s, raised %s%s%s<p>", severity_word(alert.severity),
                    raised, times, alert.ignored ? ", ignored" : "") &&
             append_escaped(cursor, remaining, alert.detail.data()) &&
             append(cursor, remaining, "</p></div>");
    }
    ok = ok && append(cursor, remaining, "</section><section class=\"card\"><h2>History</h2>");

    const uint8_t past_count = alert_history::count();
    if (past_count == 0U)
    {
        ok = ok && append(cursor, remaining, "<p class=\"hint\">None.</p>");
    }
    for (uint8_t i = 0U; ok && i < past_count; ++i)
    {
        const alert_history::Entry& entry = alert_history::entry(i);
        if (remaining < kAlertsPageEntryReserve)
        {
            ok = append(cursor, remaining, "<p class=\"hint\">%u more; see the panel.</p>",
                        static_cast<unsigned>(past_count - i));
            break;
        }
        char raised[20] = {};
        char ended[20] = {};
        char ignored[40] = {};
        alert_history::format_date_time(entry.raised_minute, raised, sizeof(raised));
        alert_history::format_date_time(entry.ended_minute, ended, sizeof(ended));
        if (entry.ignored)
        {
            char when[20] = {};
            alert_history::format_date_time(entry.ignored_minute, when, sizeof(when));
            std::snprintf(ignored, sizeof(ignored), ", ignored %s", when);
        }
        ok = append(cursor, remaining, "<div class=\"alert\"><b>") &&
             append_escaped(cursor, remaining, entry.summary.data()) &&
             append(cursor, remaining, "</b> %s, raised %s%s, %s %s, ended %u time%s<p>",
                    severity_word(entry.severity), raised, ignored,
                    entry.ending == alert_history::Ending::Accepted ? "accepted" : "cleared", ended,
                    static_cast<unsigned>(entry.count), entry.count == 1U ? "" : "s") &&
             append_escaped(cursor, remaining, entry.detail.data()) &&
             append(cursor, remaining, "</p></div>");
    }
    ok = ok && append(cursor, remaining,
                      "<p class=\"hint\">The newest %u past alerts are kept, across restarts. "
                      "An alert that ends again within an hour counts against the same entry."
                      "</p></section></main></body></html>",
                      static_cast<unsigned>(alert_history::kCapacity));
    return ok;
}

/// @brief The unit's network name: as advertised, or its setting before Wi-Fi
/// has advertised it.
const char* unit_name(const ConsoleState& console)
{
    return console.wifi_status.host_name[0] != '\0' ? console.wifi_status.host_name.data()
                                                    : config_manager::device_name();
}

/// @brief Builds /api/status.json for the house dashboard
/// (docs/network-deployment.md): a small JSON object from state already held,
/// so it is cheap to answer from the lwIP callback.
void build_status_json()
{
    const ConsoleState& console = console_controller::state();
    const RuntimeConfig& config = config_manager::settings();
    const ImageFootprintStatus& footprint = console.image_footprint_status;
    const uint32_t heap_bytes = footprint.total_ram_bytes > footprint.static_ram_bytes
                                    ? footprint.total_ram_bytes - footprint.static_ram_bytes
                                    : 0U;

    // The most serious active alert, newest first among equals.
    const ActiveAlert* top = nullptr;
    for (uint8_t i = 0U; i < console.alert_count; ++i)
    {
        const ActiveAlert& alert = console.active_alerts[i];
        if (top == nullptr || alert.severity > top->severity ||
            (alert.severity == top->severity && alert.sequence > top->sequence))
        {
            top = &alert;
        }
    }
    uint8_t units_online = 0U;
    for (size_t i = 0U; i < console.unit_fleet.count; ++i)
    {
        units_online =
            static_cast<uint8_t>(units_online + (console.unit_fleet.peers[i].online ? 1U : 0U));
    }

    status_json::Status status = {};
    status.unit = unit_name(console);
    status.label = config.device_label[0] != '\0' ? config.device_label.data() : status.unit;
    status.firmware = console.firmware_status.version.data();
    status.board = kFirmwareBoard;
    status.uptime_s = to_ms_since_boot(get_absolute_time()) / 1000U;
    status.wifi_connected = console.wifi_status.state == WifiConnectionState::Connected;
    status.rssi_dbm = wifi_manager::rssi_dbm();
    status.ha_connected =
        console.home_assistant_status.state == HomeAssistantConnectionState::Connected;
    status.mqtt_connected = console.mqtt_status.state == MqttConnectionState::Connected;
    status.free_heap = heap_bytes > console.heap_status.used_bytes
                           ? heap_bytes - console.heap_status.used_bytes
                           : 0U;
    status.current_page = console_controller::screen_saver_active()
                              ? "SCREEN SAVER"
                              : page_table::describe(console.active_page).title;
    status.alerts_active = console.alert_count;
    status.top_alert = top != nullptr ? top->summary.data() : "";
    status.units_online = units_online;
    status.units_known = console.unit_fleet.count;
    // The calibrated values MQTT publishes, rounded the same way.
    const environment_sensor_manager::EnvironmentSensorStatus& environment =
        environment_sensor_manager::status();
    using local_conditions::RoomReading;
    status.temperature_deci_c =
        local_conditions::room_reading_tenths(RoomReading::Temperature, environment);
    status.humidity_deci_pct =
        local_conditions::room_reading_tenths(RoomReading::Humidity, environment);
    status.pressure_deci_hpa =
        local_conditions::room_reading_tenths(RoomReading::Pressure, environment);
    status.air_quality_fitted = local_conditions::air_quality_sensor_fitted(environment);
    status.air_quality = local_conditions::air_quality_state(environment);

    const size_t header = std::strlen(kHttpJsonHeader);
    std::memcpy(g_response, kHttpJsonHeader, header);
    (void)status_json::build(status, g_response + header, sizeof(g_response) - header);
}

/// @brief Builds /api/alerts: one tab-separated line per alert, active then
/// past, for scripts (#203). Times are `24 Nov 06:12`, or `--:--` when the
/// clock had not synced.
void build_alerts_api()
{
    const ConsoleState& console = console_controller::state();
    char* cursor = g_response;
    size_t remaining = sizeof(g_response);
    bool ok = append(cursor, remaining,
                     "%s# active\tsummary\tseverity\traised\ttimes\n"
                     "# past\tsummary\tseverity\traised\tended\thow\tignored\ttimes\n",
                     kHttpTextHeader);
    std::array<uint8_t, kActiveAlertCapacity> order = {};
    uint8_t active_count = 0U;
    alert_controller::build_display_indices(console, order, &active_count);
    for (uint8_t i = 0U; ok && i < active_count; ++i)
    {
        const ActiveAlert& alert = console.active_alerts[order[i]];
        char raised[20] = {};
        alert_history::format_date_time(alert.raised_minute, raised, sizeof(raised));
        ok = append(cursor, remaining, "active\t%s\t%s\t%s\t%u\n", alert.summary.data(),
                    severity_word(alert.severity), raised,
                    static_cast<unsigned>(std::max<uint8_t>(alert.occurrence_count, 1U)));
    }
    for (uint8_t i = 0U; ok && i < alert_history::count(); ++i)
    {
        const alert_history::Entry& entry = alert_history::entry(i);
        char raised[20] = {};
        char ended[20] = {};
        char ignored[20] = {"-"};
        alert_history::format_date_time(entry.raised_minute, raised, sizeof(raised));
        alert_history::format_date_time(entry.ended_minute, ended, sizeof(ended));
        if (entry.ignored)
        {
            alert_history::format_date_time(entry.ignored_minute, ignored, sizeof(ignored));
        }
        ok = append(cursor, remaining, "past\t%s\t%s\t%s\t%s\t%s\t%s\t%u\n", entry.summary.data(),
                    severity_word(entry.severity), raised, ended,
                    entry.ending == alert_history::Ending::Accepted ? "accepted" : "cleared",
                    ignored, static_cast<unsigned>(entry.count));
    }
}

/// @brief Builds the professional single-page configuration UI.
void build_config_page(const char* message)
{
    const RuntimeConfig& cfg = config_manager::settings();
    char* cursor = g_response;
    size_t remaining = sizeof(g_response);
    // Static: together these are about 1.4 KB, too much for the 4 KB core-0
    // stack under an lwIP callback (#164). html_escape() rewrites each one in
    // full, and the server builds one page at a time.
    static char device_name[64] = {};
    static char device_label[64] = {};
    static char location[64] = {};
    static char room[64] = {};
    static char wifi_ssid[80] = {};
    static char ha_host[96] = {};
    static char ha_entity[96] = {};
    static char ha_self[96] = {};
    static char weather_coordinates[96] = {};
    static char mqtt_host[96] = {};
    static char mqtt_user[96] = {};
    static char mqtt_prefix[64] = {};
    static char mqtt_topic[96] = {};
    static char escaped_message[160] = {};

    html_escape(cfg.device_name.data(), device_name, sizeof(device_name));
    html_escape(cfg.device_label.data(), device_label, sizeof(device_label));
    html_escape(cfg.location.data(), location, sizeof(location));
    html_escape(cfg.room.data(), room, sizeof(room));
    html_escape(cfg.wifi_ssid.data(), wifi_ssid, sizeof(wifi_ssid));
    html_escape(cfg.home_assistant_host.data(), ha_host, sizeof(ha_host));
    html_escape(cfg.home_assistant_entity_id.data(), ha_entity, sizeof(ha_entity));
    html_escape(cfg.home_assistant_self_entity_id.data(), ha_self, sizeof(ha_self));
    // The pinned HA certificate (#17), hex and colons only, so no escaping.
    static char ha_cert_pin[cert_pin::kFormattedLength + 1U] = {};
    ha_cert_pin[0] = '\0';
    if (cfg.home_assistant_cert_pinned)
    {
        cert_pin::format(cfg.home_assistant_cert_sha256, ha_cert_pin, sizeof(ha_cert_pin));
    }
    // Shown as degrees and minutes; the degree sign is an HTML entity, and
    // the rest of the text is digits, letters, spaces, dots and primes.
    weather_coordinates[0] = '\0';
    if (const std::optional<geo_coordinates::GeoPoint> point =
            geo_coordinates::parse(cfg.weather_coordinates.data()))
    {
        (void)geo_coordinates::format_degrees_minutes(*point, "&#176;", 2, weather_coordinates,
                                                      sizeof(weather_coordinates));
    }
    html_escape(cfg.mqtt_host.data(), mqtt_host, sizeof(mqtt_host));
    html_escape(cfg.mqtt_username.data(), mqtt_user, sizeof(mqtt_user));
    html_escape(cfg.mqtt_discovery_prefix.data(), mqtt_prefix, sizeof(mqtt_prefix));
    html_escape(cfg.mqtt_base_topic.data(), mqtt_topic, sizeof(mqtt_topic));
    html_escape(message, escaped_message, sizeof(escaped_message));
    static char ha_keys_list[200] = {};
    static char ha_keys_text[260] = {};
    ha_keys::format_list(cfg.ha_key_mask, input::button_name, ha_keys_list,
                         sizeof(ha_keys_list));
    html_escape(ha_keys_list, ha_keys_text, sizeof(ha_keys_text));

    (void)append(
        cursor, remaining,
        "%s"
        "<!doctype html><html><head><meta name=\"viewport\" content=\"width=device-width,"
        "initial-scale=1\"><title>Merlin CCU</title><style>"
        ":root{color-scheme:dark;--bg:#08110f;--panel:#111f1b;--panel2:#162a24;"
        "--line:#2b4a41;--text:#eefbf3;--muted:#8eb5a7;--accent:#b7ff57}"
        "*{box-sizing:border-box}body{margin:0;background:"
        "radial-gradient(circle at 20%% 0,#193c31 0,#08110f 42%%,#050807 100%%);"
        "font:15px/1.45 'Segoe UI',Tahoma,sans-serif;color:var(--text)}"
        ".wrap{max-width:1080px;margin:0 auto;padding:32px 18px 48px}.hero{display:flex;"
        "justify-content:space-between;gap:18px;align-items:flex-end;margin-bottom:22px}"
        ".hero-tools{display:flex;flex-direction:column;gap:10px;align-items:flex-end}"
        "h1{font-size:34px;margin:0;letter-spacing:.04em}.tag{color:var(--accent);"
        "font-weight:700;text-transform:uppercase;font-size:12px;letter-spacing:.18em}"
        ".sub{color:var(--muted);max-width:620px}.pill{border:1px solid var(--line);"
        "border-radius:999px;padding:10px 14px;color:var(--accent);background:#0d1815}"
        ".grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:16px}"
        ".card{background:linear-gradient(180deg,var(--panel),#0c1714);border:1px solid"
        " var(--line);border-radius:18px;padding:18px;box-shadow:0 20px 70px #0008}"
        ".card h2{margin:0 0 12px;font-size:15px;letter-spacing:.12em;text-transform:"
        "uppercase;color:var(--accent)}label{display:block;color:var(--muted);font-size:"
        "12px;text-transform:uppercase;letter-spacing:.08em;margin:11px 0 5px}"
        "input,select{width:100%%;border:1px solid #315348;background:#0a1411;color:"
        "var(--text);border-radius:10px;padding:10px 11px;font:inherit}input:focus,"
        "select:focus{outline:2px solid #8fdc4b66;border-color:var(--accent)}"
        "fieldset{border:0;margin:0;padding:0}fieldset.disabled{opacity:.38}"
        "fieldset.disabled input,fieldset.disabled select{cursor:not-allowed;background:#101916;"
        "color:#6f8a80;border-color:#20362f}"
        ".row{display:grid;grid-template-columns:1fr 1fr;gap:10px}.check{display:flex;"
        "gap:9px;align-items:center;margin-top:12px;color:var(--muted)}.check input{"
        "width:auto}.actions{position:sticky;bottom:0;margin-top:18px;background:"
        "linear-gradient(180deg,#08110f00,#08110fee 26%%,#08110f);padding-top:18px;"
        "display:flex;justify-content:space-between;gap:12px;align-items:center}"
        ".tools{display:flex;gap:10px;align-items:center;flex-wrap:wrap}"
        ".ghost{border:1px solid var(--line);border-radius:999px;padding:11px 16px;"
        "color:var(--text);text-decoration:none;background:#0d1815;font-weight:700;"
        "letter-spacing:.04em;font-size:12px;text-transform:uppercase}"
        "button{border:0;border-radius:999px;background:var(--accent);color:#09110d;"
        "font-weight:800;padding:12px 20px;letter-spacing:.05em}.msg{font-weight:700}"
        ".msg.ok{color:var(--accent)}.msg.error{color:#ff6b6b}"
        ".hint{font-size:12px;color:var(--muted);margin-top:6px}"
        "@media(max-width:760px){.grid,.row{grid-template-columns:1fr}.hero{display:block}"
        ".actions{align-items:flex-start;flex-direction:column}"
        "h1{font-size:28px}}</style></head><body><main class=\"wrap\"><div class=\"hero\">"
        "<div><div class=\"tag\">Merlin CCU Control Surface</div><h1>%s</h1><p class=\"sub\">"
        "Configure this CCU from your local network. Settings are saved in reserved onboard "
        "flash sectors, not RAM, and loaded at boot. Display settings apply immediately; "
        "Wi-Fi, Home Assistant and MQTT changes take effect after reboot. A full flash erase "
        "or firmware image that overwrites the reserved area will remove saved settings.</p></div>"
        "<div class=\"hero-tools\">",
        kHttpOkHeader, device_label[0] ? device_label : device_name);
    (void)append_page_nav(cursor, remaining, ConfigWebPage::Config);
    (void)append(cursor, remaining,
                "<div class=\"pill\">Local intranet configuration</div></div></div>");

    if (escaped_message[0] != '\0')
    {
        const bool is_error = std::strncmp(message, "Configuration not saved", 24) == 0;
        (void)append(cursor, remaining, "<p class=\"msg %s\">%s</p>", is_error ? "error" : "ok",
                    escaped_message);
    }

    // Every maxlength and stated limit comes from config_fields, the same
    // table the save handler checks against (#185).
    using config_fields::Field;
    const auto max_len = [](Field field)
    { return static_cast<unsigned>(config_fields::limit(field).max_length); };
    (void)append(
        cursor, remaining,
        "<form method=\"post\" action=\"/config\"><input type=\"hidden\" "
        "name=\"config_form_marker\" value=\"1\"><div class=\"grid\"><section class=\"card\">"
        "<h2>Device Identity</h2><label>Device name</label><input name=\"device_name\" "
        "maxlength=\"%u\" required pattern=\"[A-Za-z0-9_-]+\" value=\"%s\"><label>"
        "Display label</label><input name=\"device_label\" "
        "maxlength=\"%u\" value=\"%s\"><div class=\"row\"><div><label>Location</label><input "
        "name=\"location\" maxlength=\"%u\" value=\"%s\"></div><div><label>Room</label><input "
        "name=\"room\" maxlength=\"%u\" value=\"%s\"></div></div><p class=\"hint\">Give each CCU "
        "its own device name, such as merlinccu1: it is the unit's network name "
        "(http://merlinccu1/), up to %u letters, digits, - and _. The display label names "
        "the unit on its Status page and in Home Assistant.</p></section>",
        max_len(Field::DeviceName), device_name, max_len(Field::DeviceLabel), device_label,
        max_len(Field::Location), location, max_len(Field::Room), room,
        max_len(Field::DeviceName));

    (void)append(
        cursor, remaining,
        // No switch for this page here: turning it off from the page itself
        // leaves no way back from a browser. The panel's REMOTE CONFIG key or
        // Home Assistant's Web config control turn it off and on.
        "<section class=\"card\"><h2>Remote Access</h2><p class=\"hint\">To turn this web "
        "page off, use REMOTE CONFIG on the panel's Settings page, or Web config in Home "
        "Assistant, which can also turn it back on.</p>");

    // Web PIN (#158). Never echoed: the boxes are always empty.
    if (cfg.web_pin_set)
    {
        (void)append(cursor, remaining,
                     "<label>Web PIN</label><p class=\"hint\">Set. To change or remove it, "
                     "enter the current PIN.</p><label>Current PIN</label><input "
                     "name=\"web_pin_current\" type=\"password\" autocomplete=\"current-password\" "
                     "maxlength=\"%u\"><label>New PIN</label><input name=\"web_pin_new\" "
                     "type=\"password\" autocomplete=\"new-password\" maxlength=\"%u\" "
                     "placeholder=\"Leave blank to keep current\"><label class=\"check\"><input "
                     "type=\"checkbox\" name=\"web_pin_remove\">Remove the PIN</label>"
                     "<p class=\"hint\"><a href=\"/logout\" class=\"ghost\">Log out</a> Forgot "
                     "it? Clear it on the unit: Settings &gt; Device Identity &gt; WEB PIN.</p>",
                     static_cast<unsigned>(web_auth::kMaxPinLength),
                     static_cast<unsigned>(web_auth::kMaxPinLength));
    }
    else
    {
        (void)append(cursor, remaining,
                     "<label>Web PIN (optional)</label><input name=\"web_pin_new\" "
                     "type=\"password\" autocomplete=\"new-password\" maxlength=\"%u\" "
                     "placeholder=\"No PIN: anyone on the network can change settings\">"
                     "<p class=\"hint\">4-32 characters. With a PIN, every page asks for it. "
                     "It is sent unencrypted on your home network.</p>",
                     static_cast<unsigned>(web_auth::kMaxPinLength));
    }
    (void)append(cursor, remaining, "</section>");

    (void)append(
        cursor, remaining,
        "<section class=\"card\"><h2>Network</h2><label>Wi-Fi SSID</label><input "
        "name=\"wifi_ssid\" maxlength=\"%u\" value=\"%s\"><label>Wi-Fi password</label>"
        "<input name=\"wifi_password\" type=\"password\" maxlength=\"%u\" placeholder=\"Leave "
        "blank to keep current\">"
        "<p class=\"hint\">The web server starts once the CCU joins Wi-Fi. Changing Wi-Fi requires "
        "a reboot.</p></section>",
        max_len(Field::WifiSsid), wifi_ssid, max_len(Field::WifiPassword));

    (void)append(
        cursor, remaining,
        "<section class=\"card\"><h2>Home Assistant</h2><input type=\"hidden\" "
        "name=\"ha_enabled_present\" value=\"1\"><label class=\"check\"><input "
        "type=\"checkbox\" name=\"ha_enabled\" data-controls=\"ha_fields\" %s>Enable "
        "REST integration</label><fieldset id=\"ha_fields\" class=\"%s\"><label>Host</label>"
        "<input name=\"ha_host\" maxlength=\"%u\" value=\"%s\"><label>Port</label>"
        "<input name=\"ha_port\" type=\"number\" min=\"1\" max=\"65535\" "
        "inputmode=\"numeric\" value=\"%u\"><label>Access token</label><input "
        "name=\"ha_token\" type=\"password\" maxlength=\"%u\" placeholder=\"Leave blank to keep "
        "current\"><label>Tracked entity</label><input name=\"ha_entity\" maxlength=\"%u\" "
        "value=\"%s\"><label>Self entity</label><input name=\"ha_self\" maxlength=\"%u\" "
        "value=\"%s\" placeholder=\"sensor.merlin_ground_status\"><p class=\"hint\">Each CCU needs "
        "its own self entity. A bare host such as ha.lan uses the Port above. A URL "
        "brings its own port: http:// means 80 and https:// means 443, unless it ends in "
        ":port.</p><label>HA certificate SHA-256 (https:// only)</label><input "
        "name=\"ha_cert_pin\" maxlength=\"%u\" value=\"%s\" placeholder=\"AB:CD:... "
        "(blank: https:// is refused)\"><p class=\"hint\">The CCU trusts HA over https:// "
        "only when HA's certificate has this fingerprint. Get it from the browser's "
        "certificate viewer or <code>openssl x509 -noout -fingerprint -sha256</code>; the "
        "serial log also prints the one HA presents. Not needed for http://.</p>"
        "</fieldset></section>",
        cfg.home_assistant_enabled ? "checked" : "", cfg.home_assistant_enabled ? "" : "disabled",
        max_len(Field::HomeAssistantHost), ha_host, static_cast<unsigned>(cfg.home_assistant_port),
        max_len(Field::HomeAssistantToken), max_len(Field::TrackedEntity), ha_entity,
        max_len(Field::SelfEntity), ha_self, static_cast<unsigned>(kCertPinInputLength),
        ha_cert_pin);

    (void)append(cursor, remaining,
                 "<section class=\"card\"><h2>MQTT Discovery</h2><input type=\"hidden\" "
                 "name=\"mqtt_enabled_present\" value=\"1\"><label class=\"check\"><input "
                 "type=\"checkbox\" name=\"mqtt_enabled\" data-controls=\"mqtt_fields\" %s>Enable "
                 "MQTT</label><fieldset id=\"mqtt_fields\" class=\"%s\"><label>Broker host</label>"
                 "<input name=\"mqtt_host\" maxlength=\"%u\" value=\"%s\"><div "
                 "class=\"row\"><div><label>Port</label>"
                 "<input name=\"mqtt_port\" type=\"number\" min=\"1\" max=\"65535\" "
                 "inputmode=\"numeric\" value=\"%u\"></div><div><label>Username</label>"
                 "<input name=\"mqtt_username\" maxlength=\"%u\" "
                 "value=\"%s\"></div></div><label>Password</label>"
                 "<input name=\"mqtt_password\" type=\"password\" maxlength=\"%u\" "
                 "placeholder=\"Leave blank to keep current\">"
                 "<div class=\"row\"><div><label>Discovery prefix</label><input "
                 "name=\"mqtt_prefix\" maxlength=\"%u\" "
                 "value=\"%s\"></div><div><label>Base topic</label><input name=\"mqtt_topic\" "
                 "maxlength=\"%u\" "
                 "value=\"%s\"></div></div><label>HA keys</label><input name=\"ha_keys\" "
                 "maxlength=\"200\" value=\"%s\" placeholder=\"None: every key works the panel\">"
                 "<p class=\"hint\">Keys Home Assistant owns, by their legend, e.g. "
                 "<code>F1, T FUNC</code>. They do nothing on the panel; each press is an HA "
                 "device trigger (pick it in the automation editor).</p></fieldset></section>",
                 cfg.mqtt_enabled ? "checked" : "", cfg.mqtt_enabled ? "" : "disabled",
                 max_len(Field::MqttHost), mqtt_host, static_cast<unsigned>(cfg.mqtt_port),
                 max_len(Field::MqttUsername), mqtt_user, max_len(Field::MqttPassword),
                 max_len(Field::MqttDiscoveryPrefix), mqtt_prefix, max_len(Field::MqttBaseTopic),
                 mqtt_topic, ha_keys_text);

    (void)append(cursor, remaining,
                 "<section class=\"card\"><h2>Watched Shares</h2><p class=\"hint\">Up to %u "
                 "symbols shown on the Shares page. Leave Symbol blank to remove a row; live "
                 "quotes are demo-only until the Share Price Feed below is enabled and a fetch "
                 "succeeds.</p>",
                 static_cast<unsigned>(kMaxWatchedShares));
    for (size_t i = 0; i < kMaxWatchedShares; ++i)
    {
        char symbol[24] = {};
        char share_name[64] = {};
        html_escape(cfg.watched_shares[i].symbol.data(), symbol, sizeof(symbol));
        html_escape(cfg.watched_shares[i].display_name.data(), share_name, sizeof(share_name));
        (void)append(cursor, remaining,
                     "<div class=\"row\"><div><label>Symbol %u</label><input "
                     "name=\"share%u_symbol\" maxlength=\"%u\" value=\"%s\"></div>"
                     "<div><label>Display name %u</label><input name=\"share%u_name\" "
                     "maxlength=\"%u\" value=\"%s\"></div></div>",
                     static_cast<unsigned>(i + 1), static_cast<unsigned>(i + 1),
                     max_len(Field::ShareSymbol), symbol, static_cast<unsigned>(i + 1),
                     static_cast<unsigned>(i + 1), max_len(Field::ShareName), share_name);
    }
    (void)append(cursor, remaining, "</section>");

    (void)append(
        cursor, remaining,
        "<section class=\"card\"><h2>Share Price Feed</h2><input type=\"hidden\" "
        "name=\"shares_feed_enabled_present\" value=\"1\"><label class=\"check\"><input "
        "type=\"checkbox\" name=\"shares_feed_enabled\" %s>Enable local share feed</label>"
        "<p class=\"hint\">Reuses the Home Assistant host/port configured above -- expects a "
        "small local endpoint at <code>GET /api/merlinccu/shares?period=...</code>, served by "
        "the MerlinCCU Home Assistant integration in the repository's ha/ folder. See "
        "docs/home-assistant-setup.md.</p><label>Feed token (optional)</label><input "
        "name=\"shares_feed_token\" type=\"password\" maxlength=\"%u\" placeholder=\"Leave "
        "blank to keep current\"><p class=\"hint\">Sent as an Authorization: Bearer header if "
        "set. Use the integration's feed_token, not the Home Assistant token above.</p>"
        "</section>",
        cfg.shares_feed_enabled ? "checked" : "", max_len(Field::SharesFeedToken));

    (void)append(cursor, remaining,
                 "<section class=\"card\"><h2>Weather Source</h2><label>Weather source</label>"
                 "<select name=\"weather_source\">");
    const char* selected_weather = weather_token(cfg.weather_source);
    (void)append_option(cursor, remaining, "home_assistant", "Home Assistant (MQTT)",
                        selected_weather);
    (void)append_option(cursor, remaining, "open_meteo", "Open-Meteo", selected_weather);
    (void)append(cursor, remaining,
                 "</select><p class=\"hint\">Home Assistant publishes the weather for every "
                 "CCU over MQTT, so it needs MQTT Discovery set up on this page and the MerlinCCU "
                 "integration's weather block in HA (docs/home-assistant-setup.md). "
                 "Open-Meteo is fetched by this CCU itself for the Location below.</p>"
                 "</section>");

    // Location (#87): a place search run by the browser, which has internet
    // access the form needs anyway, fills the coordinates; they can also be
    // typed in any common form. Shown as degrees and decimal minutes.
    (void)append(
        cursor, remaining,
        "<section class=\"card\"><h2>Location</h2><label>Find a place</label><div "
        "class=\"row\"><input id=\"geo_q\" placeholder=\"Town, city or UK postcode\">"
        "<button type=\"button\" id=\"geo_find\">Find</button></div><div id=\"geo_results\" "
        "class=\"tools\" style=\"margin-top:10px\"></div><label>Coordinates</label><input "
        "name=\"weather_coordinates\" id=\"geo_coords\" maxlength=\"63\" value=\"%s\" "
        "placeholder=\"N50&#176;13.80' W002&#176;23.40'\"><p class=\"hint\">Pick a place above, "
        "or type the position: N50 13.80 W002 23.40, N50.23 W2.39 and 50.23, -2.39 all work. "
        "Town-level accuracy is enough for the weather. Place search runs in this browser, "
        "using Open-Meteo for names and postcodes.io for UK postcodes.</p></section>",
        weather_coordinates);

    // Room sensor calibration (#157); see docs/environment-sensor-calibration.md.
    // The user enters what a trusted thermometer reads and the unit works out
    // its own offset on save; the height is looked up from the Location by
    // the browser, like the place search above.
    char offset_text[12] = {};
    environment_calibration::format_temperature_offset(
        cfg.environment_temperature_offset_deci_celsius, offset_text, sizeof(offset_text));
    const environment_sensor_manager::EnvironmentSensorStatus& sensor =
        environment_sensor_manager::status();
    char sensor_now_text[64] = {};
    if (sensor.enabled && sensor.bme_reading_valid)
    {
        const int32_t centi = sensor.bme_raw_temperature_centi_celsius;
        const int32_t magnitude = centi < 0 ? -centi : centi;
        std::snprintf(sensor_now_text, sizeof(sensor_now_text),
                      "The sensor reads %s%ld.%02ld&#176;C now.", centi < 0 ? "-" : "",
                      static_cast<long>(magnitude / 100), static_cast<long>(magnitude % 100));
    }
    else
    {
        std::snprintf(sensor_now_text, sizeof(sensor_now_text),
                      "The sensor has no reading yet.");
    }
    char location_lat[16] = {};
    char location_lon[16] = {};
    if (const auto point = geo_coordinates::parse(cfg.weather_coordinates.data()))
    {
        std::snprintf(location_lat, sizeof(location_lat), "%.5f", point->latitude);
        std::snprintf(location_lon, sizeof(location_lon), "%.5f", point->longitude);
    }
    (void)append(
        cursor, remaining,
        "<section class=\"card\"><h2>Room Sensor</h2><div class=\"row\"><div><label>Thermometer "
        "reads (&#176;C)</label><input name=\"env_reference\" inputmode=\"decimal\" "
        "maxlength=\"6\" placeholder=\"e.g. 19.5\"></div><div><label>Temperature offset "
        "(&#176;C)</label><input name=\"env_temp_offset\" inputmode=\"decimal\" maxlength=\"6\" "
        "value=\"%s\"></div></div><p class=\"hint\">Put a thermometer you trust beside the "
        "unit, let both settle for an hour, then enter what the thermometer reads: the unit "
        "works out its own offset when you save. %s Humidity is corrected with it.</p>"
        "<label>Height above sea level (m)</label><div class=\"row\"><input id=\"env_height\" "
        "name=\"env_height\" type=\"number\" min=\"%d\" max=\"%d\" inputmode=\"numeric\" "
        "value=\"%d\" data-lat=\"%s\" data-lon=\"%s\"><button type=\"button\" "
        "id=\"env_height_find\">Find from location</button></div><p class=\"hint\" "
        "id=\"env_height_note\">Turns pressure into the sea-level figure forecasts use; 0 "
        "leaves it as measured. Picking a place above fills it in.</p></section>",
        offset_text, sensor_now_text, static_cast<int>(environment_calibration::kMinHeightMetres),
        static_cast<int>(environment_calibration::kMaxHeightMetres),
        static_cast<int>(cfg.environment_height_m), location_lat, location_lon);

    (void)append(cursor, remaining,
                 "<section class=\"card\"><h2>Display & Time</h2><label>Time zone</label><select "
                 "name=\"time_zone\">");
    const char* selected_zone = time_zone_token(cfg.time_zone);
    (void)append_option(cursor, remaining, "atlantic", "Atlantic Standard Time", selected_zone);
    (void)append_option(cursor, remaining, "argentina", "Argentina Time", selected_zone);
    (void)append_option(cursor, remaining, "south_georgia", "South Georgia Time", selected_zone);
    (void)append_option(cursor, remaining, "azores", "Azores Time", selected_zone);
    (void)append_option(cursor, remaining, "london", "Europe/London", selected_zone);
    (void)append_option(cursor, remaining, "central_european", "Central European Time",
                        selected_zone);
    (void)append_option(cursor, remaining, "eastern_european", "Eastern European Time",
                        selected_zone);
    (void)append_option(cursor, remaining, "arabia", "Arabia Standard Time", selected_zone);
    (void)append_option(cursor, remaining, "gulf", "Gulf Standard Time", selected_zone);
    (void)append(cursor, remaining,
                 "</select></section><section class=\"card\"><h2>Screen Saver</h2><label>Screen "
                 "saver</label><select name=\"screen_saver\">");
    const char* selected_saver = saver_token(cfg.screen_saver);
    (void)append_option(cursor, remaining, "life", "Life", selected_saver);
    (void)append_option(cursor, remaining, "clock", "Clock", selected_saver);
    (void)append_option(cursor, remaining, "starfield", "Starfield", selected_saver);
    (void)append_option(cursor, remaining, "matrix", "Matrix", selected_saver);
    (void)append_option(cursor, remaining, "radar", "Radar", selected_saver);
    (void)append_option(cursor, remaining, "rain", "Rain", selected_saver);
    (void)append_option(cursor, remaining, "worms", "Worms", selected_saver);
    (void)append_option(cursor, remaining, "random", "Random", selected_saver);
    (void)append(
        cursor, remaining,
        "</select><label>Screen-saver timeout minutes</label><input name=\"screen_timeout\" "
        "type=\"number\" min=\"0\" max=\"120\" inputmode=\"numeric\" value=\"%u\">"
        "<p class=\"hint\">0 disables timeout. Valid range: 0-120.</p>",
        static_cast<unsigned>(cfg.screen_saver_timeout_minutes));
    // A tap on the unit wakes the screen saver (#223): the jolt it needs, in g.
    char tap_text[8] = {};
    tap_to_wake::format_form_value(cfg.tap_threshold_milli_g, tap_text, sizeof(tap_text));
    (void)append(cursor, remaining,
                 "<label>Tap to wake threshold (g)</label><input name=\"tap_threshold\" "
                 "type=\"number\" min=\"0\" max=\"1\" step=\"0.01\" inputmode=\"decimal\" "
                 "value=\"%s\"><p class=\"hint\">How hard a tap on the unit must be to wake the "
                 "screen: lower wakes on a lighter tap. 0 turns it off. Status &gt; Sensors &gt; "
                 "Tap Test on the panel shows taps against it.</p></section>",
                 tap_text);

    // Fonts (#123): the same choices as the panel's Settings > Fonts page, so
    // a set can be tried while watching /preview. Value 0 keeps the default.
    (void)append(cursor, remaining,
                 "<section class=\"card\"><h2>Fonts</h2><p class=\"hint\">Font for each kind "
                 "of text. Save, then watch the preview; Settings &gt; Fonts on the panel "
                 "offers the same.</p>");
    for (size_t style = 0U; style < kFontChoiceCount; ++style)
    {
        const auto text_style = static_cast<text_styles::TextStyle>(style);
        char selected[4] = {};
        std::snprintf(selected, sizeof(selected), "%u",
                      static_cast<unsigned>(cfg.font_choices[style]));
        char default_label[24] = {};
        std::snprintf(default_label, sizeof(default_label), "Default (%s)",
                      text_styles::font_name(text_styles::default_font(text_style)));
        (void)append(cursor, remaining, "<label>%s</label><select name=\"font_%u\">",
                     text_styles::style_caption(text_style), static_cast<unsigned>(style));
        (void)append_option(cursor, remaining, "0", default_label, selected);
        for (uint8_t face = 0U; face < text_styles::kFontFaceCount; ++face)
        {
            const char value[2] = {static_cast<char>('1' + face), '\0'};
            (void)append_option(cursor, remaining, value,
                                text_styles::font_name(static_cast<fonts::FontFace>(face)),
                                selected);
        }
        (void)append(cursor, remaining, "%s", "</select>");
    }
    (void)append(
        cursor, remaining,
        "</section></div><div class=\"actions\"><span class=\"hint\">Configuration is saved "
        "locally on this CCU.</span>"
        "<button type=\"submit\">Save Configuration</button></div></form>"
        "<script>"
        "function byId(id){return document.getElementById(id)}"
        "function setDisabled(fs,off){if(!fs)return;var els=fs.querySelectorAll('input,select');"
        "fs.className=off?'disabled':'';for(var i=0;i<els.length;i++){els[i].disabled=off}}"
        "function syncCheck(box){setDisabled(byId(box.getAttribute('data-controls')),!box.checked)}"
        "var toggles=document.querySelectorAll('input[data-controls]');"
        "for(var i=0;i<toggles.length;i++){(function(box){box.onchange=function(){syncCheck(box)};"
        "syncCheck(box)})(toggles[i])}"
        "function dm(v,pos,neg,w){var t=Math.round(Math.abs(v)*6000);"
        "return (v<0?neg:pos)+String(Math.floor(t/6000)).padStart(w,'0')+'\\u00b0'+"
        "((t%%6000)/100).toFixed(2).padStart(5,'0')+\"'\"}"
        "var geoQ=byId('geo_q'),geoResults=byId('geo_results'),geoCoords=byId('geo_coords');"
        "function getJson(u){return fetch(u).then(function(r){return r.json()})}"
        "function place(label,lat,lon){return {label:label,lat:lat,lon:lon}}"
        "function showPlaces(list){list=list.filter(function(p){return p.lat!=null&&p.lon!=null});"
        "geoResults.textContent=list.length?'':'No matches.';"
        "list.forEach(function(p){var b=document.createElement('button');b.type='button';"
        "b.className='ghost';b.textContent=p.label;b.onclick=function(){"
        "geoCoords.value=dm(p.lat,'N','S',2)+' '+dm(p.lon,'E','W',3);"
        "geoResults.textContent='Using '+p.label+'. Save to keep it.';"
        "hgt.setAttribute('data-lat',p.lat);hgt.setAttribute('data-lon',p.lon);"
        "findHeight(p.lat,p.lon)};"
        "geoResults.appendChild(b)})}"
        // Open-Meteo only knows place names, so a UK postcode or postcode
        // district goes to postcodes.io instead.
        "function findPostcode(pc,full){return getJson('https://api.postcodes.io/'+"
        "(full?'postcodes/':'outcodes/')+pc).then(function(j){var p=j.result;if(!p){return []}"
        "var area=[].concat(p.admin_district||[])[0];"
        "return [place([full?p.postcode:p.outcode,area,'UK'].filter(Boolean).join(', '),"
        "p.latitude,p.longitude)]})}"
        "function findName(q){return getJson('https://geocoding-api.open-meteo.com/v1/search?"
        "count=8&language=en&format=json&name='+encodeURIComponent(q)).then(function(j){"
        "return (j.results||[]).map(function(p){return place([p.name,p.admin1,p.country]"
        ".filter(Boolean).join(', '),p.latitude,p.longitude)})})}"
        "function findPlace(){var q=geoQ.value.trim();if(!q){return;}"
        "geoResults.textContent='Searching...';var pc=q.toUpperCase().replace(/\\s+/g,'');"
        "var full=/^[A-Z]{1,2}\\d[A-Z\\d]?\\d[A-Z]{2}$/.test(pc),"
        "district=/^[A-Z]{1,2}\\d[A-Z\\d]?$/.test(pc);"
        "(full||district?findPostcode(pc,full):findName(q)).then(showPlaces).catch(function(){"
        "geoResults.textContent='Place search failed: this browser needs internet access.'})}"
        "if(geoQ){byId('geo_find').onclick=findPlace;geoQ.onkeydown=function(e){"
        "if(e.key==='Enter'){e.preventDefault();findPlace()}}}"
        // Room sensor height (#157): Open-Meteo's elevation model, looked up
        // by the browser for the Location, so the unit needs no internet.
        "var hgt=byId('env_height'),hgtNote=byId('env_height_note');"
        "function findHeight(lat,lon){if(!hgt){return;}hgtNote.textContent='Looking up height...';"
        "getJson('https://api.open-meteo.com/v1/elevation?latitude='+lat+'&longitude='+lon)"
        ".then(function(j){var e=(j.elevation||[])[0];if(e==null){throw 0}"
        "hgt.value=Math.round(e);hgtNote.textContent='About '+Math.round(e)+"
        "' m above sea level there. Save to keep it.'}).catch(function(){"
        "hgtNote.textContent='Height lookup failed: this browser needs internet access.'})}"
        "if(hgt){byId('env_height_find').onclick=function(){var lat=hgt.getAttribute('data-lat');"
        "if(!lat){hgtNote.textContent='Set the Location above first.';return;}"
        "findHeight(lat,hgt.getAttribute('data-lon'))}}"
        "var preview=document.querySelector('nav.tools a[href=\"/preview\"]');"
        "if(preview){preview.addEventListener('click',function(event){"
        "if(event.ctrlKey||event.metaKey||event.shiftKey||event.altKey){return;}"
        "event.preventDefault();"
        "var popup=window.open('/preview?popup=1','merlin_preview_window',"
        "'popup=yes,width=900,height=1550,resizable=yes,scrollbars=yes');"
        "if(!popup){window.location.href='/preview';}"
        "});}"
        "</script></main></body></html>");
}

enum class PinterTimelineStage : uint8_t
{
    Brew,
    Crash,
    Condition,
    Ready,
};

/// @brief Returns a web-facing lifecycle label for one manually tracked Pinter.
const char* pinter_state_text(PinterState state)
{
    switch (state)
    {
    case PinterState::Idle:
        return "Idle";
    case PinterState::Brewing:
        return "Brewing";
    case PinterState::ColdCrash:
        return "Cold crash";
    case PinterState::Conditioning:
        return "Conditioning";
    case PinterState::Ready:
        return "Ready";
    case PinterState::Consumed:
        return "Consumed";
    }

    return "Unknown";
}

/// @brief Chooses the visual state for a planned Pinter timeline segment.
const char* pinter_stage_tone(PinterState state, PinterTimelineStage stage)
{
    switch (state)
    {
    case PinterState::Idle:
        return "future";
    case PinterState::Brewing:
        return stage == PinterTimelineStage::Brew ? "current" : "future";
    case PinterState::ColdCrash:
        if (stage == PinterTimelineStage::Brew)
        {
            return "done";
        }
        return stage == PinterTimelineStage::Crash ? "current" : "future";
    case PinterState::Conditioning:
        if (stage == PinterTimelineStage::Brew || stage == PinterTimelineStage::Crash)
        {
            return "done";
        }
        return stage == PinterTimelineStage::Condition ? "current" : "future";
    case PinterState::Ready:
        return stage == PinterTimelineStage::Ready ? "current" : "done";
    case PinterState::Consumed:
        return "done";
    }

    return "future";
}

/// @brief Formats an epoch day for compact timeline axis labels.
void format_epoch_day_label(uint32_t epoch_day, char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0)
    {
        return;
    }

    if (epoch_day == 0U)
    {
        std::snprintf(out, out_size, "-");
        return;
    }

    const date_time_math::DateTimeParts parts = date_time_math::civil_from_epoch_day(epoch_day);
    const char* month = (parts.month >= 1 && parts.month <= 12)
                            ? date_time_math::kMonthAbbreviations[static_cast<size_t>(parts.month - 1)]
                            : "---";
    std::snprintf(out, out_size, "%02d %s", parts.day, month);
}

/// @brief Returns the active start day, or zero when a Pinter has no dated activity.
uint32_t pinter_activity_start_day(const PinterStatus& pinter, uint32_t today)
{
    if (pinter.brew_start_day != 0U)
    {
        return pinter.brew_start_day;
    }

    if (pinter.state == PinterState::Idle)
    {
        return 0U;
    }

    return today != 0U ? today : 1U;
}

/// @brief Appends one proportional bar segment to a Pinter timeline row.
bool append_pinter_stage(char*& cursor, size_t& remaining, const char* stage_class,
                         const char* tone_class, const char* label, uint32_t start_day,
                         uint32_t duration_days, uint32_t window_start_day,
                         unsigned timeline_days)
{
    if (duration_days == 0U || timeline_days == 0U)
    {
        return true;
    }

    const uint32_t window_end_day = window_start_day + timeline_days;
    const uint32_t stage_start_day = start_day;
    const uint32_t stage_end_day = stage_start_day + duration_days;
    if (stage_end_day <= window_start_day || stage_start_day >= window_end_day)
    {
        return true;
    }

    const uint32_t visible_start_day = std::max(stage_start_day, window_start_day);
    const uint32_t visible_end_day = std::min(stage_end_day, window_end_day);
    const double left_percent = (static_cast<double>(visible_start_day - window_start_day) * 100.0) /
                                static_cast<double>(timeline_days);
    const double width_percent = (static_cast<double>(visible_end_day - visible_start_day) * 100.0) /
                                 static_cast<double>(timeline_days);
    return append(cursor, remaining,
                  "<div class=\"stage %s %s\" style=\"left:%.2f%%;width:%.2f%%\"><span>%s</span>"
                  "</div>",
                  stage_class, tone_class, left_percent, width_percent, label);
}

/// @brief Appends one Pinter activity row using real event dates where available.
bool append_pinter_activity_row(char*& cursor, size_t& remaining, const PinterStatus& pinter,
                                uint32_t window_start_day, unsigned timeline_days,
                                uint32_t today_day)
{
    constexpr unsigned kReadyHoldDisplayDays = 2U;
    char label[24] = {};
    char brew_name[96] = {};
    char brew_label[24] = {};
    char crash_label[16] = {};
    char condition_label[24] = {};
    char ready_label[16] = {};
    char timing_text[24] = {};
    char start_text[48] = {};
    char start_date[16] = {};

    const console_controller::PinterBrewTiming& timing =
        console_controller::pinter_brew_timing(pinter.brew_index);
    const unsigned brew_days = pinter.planned_brewing_days != 0U
                                   ? pinter.planned_brewing_days
                                   : timing.recommended_brewing_days;
    const unsigned crash_days = pinter.planned_cold_crash_days;
    const unsigned conditioning_days = pinter.planned_conditioning_days != 0U
                                           ? pinter.planned_conditioning_days
                                           : timing.recommended_conditioning_days;
    html_escape(pinter.label.data(), label, sizeof(label));
    html_escape(timing.name, brew_name, sizeof(brew_name));
    std::snprintf(brew_label, sizeof(brew_label), "Brew %ud", brew_days);
    std::snprintf(crash_label, sizeof(crash_label), "Crash %ud", crash_days);
    std::snprintf(condition_label, sizeof(condition_label), "Condition %ud", conditioning_days);
    std::snprintf(ready_label, sizeof(ready_label), "Ready");
    std::snprintf(timing_text, sizeof(timing_text), "Plan %ud",
                  static_cast<unsigned>(brew_days + crash_days + conditioning_days));
    const uint32_t activity_start_day = pinter_activity_start_day(pinter, today_day);
    if (activity_start_day != 0U)
    {
        if (today_day != 0U || pinter.brew_start_day != 0U)
        {
            format_epoch_day_label(activity_start_day, start_date, sizeof(start_date));
            std::snprintf(start_text, sizeof(start_text), "Start %s, %s", start_date, timing_text);
        }
        else
        {
            std::snprintf(start_text, sizeof(start_text), "Undated, %s", timing_text);
        }
    }
    else
    {
        std::snprintf(start_text, sizeof(start_text), "%s", timing_text);
    }

    bool ok = append(cursor, remaining,
                     "<section class=\"pinter-row\"><div class=\"pinter-name\"><strong>%s</strong>"
                     "<span>%s</span></div><div class=\"track\">",
                     label, brew_name);
    if (!ok)
    {
        return false;
    }

    const bool today_visible =
        today_day != 0U && today_day >= window_start_day &&
        today_day <= window_start_day + static_cast<uint32_t>(timeline_days);
    if (today_visible)
    {
        const double today_percent =
            (static_cast<double>(today_day - window_start_day) * 100.0) /
            static_cast<double>(timeline_days);
        ok = append(cursor, remaining,
                    "<div class=\"today-line\" style=\"left:%.2f%%\" aria-hidden=\"true\"></div>",
                    today_percent);
    }

    if (pinter.state == PinterState::Idle || activity_start_day == 0U)
    {
        ok = ok && append(cursor, remaining,
                          "<div class=\"empty-track\">No active brew on this Pinter</div>");
    }
    else
    {
        uint32_t start_day = activity_start_day;
        ok = append_pinter_stage(cursor, remaining, "brew",
                                 pinter_stage_tone(pinter.state, PinterTimelineStage::Brew),
                                 brew_label, start_day, brew_days, window_start_day,
                                 timeline_days);
        start_day += brew_days;

        if (crash_days > 0U)
        {
            if (pinter.cold_crash_start_day != 0U)
            {
                start_day = pinter.cold_crash_start_day;
            }
            ok = ok && append_pinter_stage(cursor, remaining, "crash",
                                           pinter_stage_tone(pinter.state,
                                                             PinterTimelineStage::Crash),
                                           crash_label, start_day, crash_days,
                                           window_start_day, timeline_days);
            start_day += crash_days;
        }

        if (pinter.conditioning_start_day != 0U)
        {
            start_day = pinter.conditioning_start_day;
        }
        ok = ok && append_pinter_stage(cursor, remaining, "condition",
                                       pinter_stage_tone(pinter.state,
                                                         PinterTimelineStage::Condition),
                                       condition_label, start_day, conditioning_days,
                                       window_start_day,
                                       timeline_days);
        start_day += conditioning_days;

        if (pinter.ready_day != 0U)
        {
            start_day = pinter.ready_day;
        }
        ok = ok && append_pinter_stage(cursor, remaining, "ready",
                                       pinter_stage_tone(pinter.state,
                                                         PinterTimelineStage::Ready),
                                       ready_label, start_day, kReadyHoldDisplayDays,
                                       window_start_day,
                                       timeline_days);
    }

    ok = ok && append(cursor, remaining,
                      "</div><div class=\"pinter-status\"><strong>%s</strong><span>%s</span>"
                      "</div></section>",
                      pinter_state_text(pinter.state), start_text);
    return ok;
}

/// @brief Builds the Pinter activity timeline page.
bool build_pinter_activity_page()
{
    constexpr unsigned kTimelineDays = 28U;
    constexpr unsigned kDefaultPastContextDays = 7U;
    const ConsoleState& state = console_controller::state();
    char* cursor = g_response;
    size_t remaining = sizeof(g_response);
    const uint32_t today_day =
        state.time_status.synced ? state.time_status.local_epoch_day : 0U;
    uint32_t earliest_start_day = 0U;
    bool real_start_seen = false;

    unsigned brewing = 0U;
    unsigned conditioning = 0U;
    unsigned ready = 0U;
    for (const PinterStatus& pinter : state.pinters)
    {
        const uint32_t start_day = pinter_activity_start_day(pinter, today_day);
        if (start_day != 0U && (earliest_start_day == 0U || start_day < earliest_start_day))
        {
            earliest_start_day = start_day;
        }
        real_start_seen = real_start_seen || pinter.brew_start_day != 0U;

        switch (pinter.state)
        {
        case PinterState::Brewing:
        case PinterState::ColdCrash:
            ++brewing;
            break;
        case PinterState::Conditioning:
            ++conditioning;
            break;
        case PinterState::Ready:
            ++ready;
            break;
        case PinterState::Idle:
        case PinterState::Consumed:
            break;
        }
    }

    uint32_t window_start_day = today_day != 0U ? today_day : earliest_start_day;
    if (earliest_start_day != 0U)
    {
        window_start_day =
            today_day != 0U ? std::min(earliest_start_day, today_day) : earliest_start_day;
    }
    if (today_day != 0U && window_start_day + kTimelineDays < today_day)
    {
        window_start_day = today_day > kDefaultPastContextDays ? today_day - kDefaultPastContextDays
                                                               : today_day;
    }
    if (window_start_day == 0U)
    {
        window_start_day = 1U;
    }

    char axis_0[16] = {};
    char axis_7[16] = {};
    char axis_14[16] = {};
    char axis_21[16] = {};
    char axis_28[16] = {};
    char today_label[32] = {};
    const bool has_real_dates = today_day != 0U || real_start_seen;
    if (has_real_dates)
    {
        format_epoch_day_label(window_start_day, axis_0, sizeof(axis_0));
        format_epoch_day_label(window_start_day + 7U, axis_7, sizeof(axis_7));
        format_epoch_day_label(window_start_day + 14U, axis_14, sizeof(axis_14));
        format_epoch_day_label(window_start_day + 21U, axis_21, sizeof(axis_21));
        format_epoch_day_label(window_start_day + 28U, axis_28, sizeof(axis_28));
    }
    else
    {
        std::snprintf(axis_0, sizeof(axis_0), "0d");
        std::snprintf(axis_7, sizeof(axis_7), "7d");
        std::snprintf(axis_14, sizeof(axis_14), "14d");
        std::snprintf(axis_21, sizeof(axis_21), "21d");
        std::snprintf(axis_28, sizeof(axis_28), "28d");
    }
    if (today_day != 0U)
    {
        char today_date[16] = {};
        format_epoch_day_label(today_day, today_date, sizeof(today_date));
        std::snprintf(today_label, sizeof(today_label), "Today %s", today_date);
    }
    else
    {
        std::snprintf(today_label, sizeof(today_label), "Waiting for network time");
    }

    const bool today_visible =
        today_day != 0U && today_day >= window_start_day &&
        today_day <= window_start_day + static_cast<uint32_t>(kTimelineDays);
    const double today_percent =
        today_visible ? (static_cast<double>(today_day - window_start_day) * 100.0) /
                            static_cast<double>(kTimelineDays)
                      : 0.0;

    bool ok = append(
        cursor, remaining,
        "%s"
        "<!doctype html><html><head><meta name=\"viewport\" content=\"width=device-width,"
        "initial-scale=1\"><link rel=\"icon\" href=\"data:,\"><title>Merlin CCU Pinter"
        " Activity</title><style>"
        ":root{color-scheme:dark;--bg:#07100d;--panel:#111e1a;--line:#2d493f;"
        "--text:#eefbf3;--muted:#92b8aa;--accent:#b7ff57;--warn:#ffcf5a;"
        "--blue:#77b7ff;--ice:#96e8ff;--amber:#ffd05a;--green:#77e8a3}"
        "*{box-sizing:border-box}body{margin:0;background:linear-gradient(180deg,#10241d,#07100d "
        "54%%,#040706);font:14px/1.45 'Segoe UI',Tahoma,sans-serif;color:var(--text)}"
        ".wrap{max-width:1120px;margin:0 auto;padding:28px 18px 44px}.top{display:flex;"
        "justify-content:space-between;gap:16px;align-items:flex-end;margin-bottom:18px}"
        "h1{margin:0;font-size:30px;letter-spacing:.03em}.sub{color:var(--muted);max-width:680px}"
        ".tools{display:flex;gap:10px;flex-wrap:wrap}.ghost{border:1px solid var(--line);"
        "border-radius:999px;padding:9px 13px;color:var(--text);text-decoration:none;"
        "background:#0b1512;font-weight:700;font-size:12px;text-transform:uppercase;"
        "letter-spacing:.05em}"
        ".summary{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));"
        "gap:10px;margin:0 0 16px}.tile{border:1px solid var(--line);border-radius:8px;"
        "background:#0d1815;padding:12px}.tile strong{display:block;font-size:22px;color:"
        "var(--accent)}.tile span{color:var(--muted);text-transform:uppercase;font-size:11px;"
        "letter-spacing:.1em}.timeline{border:1px solid var(--line);border-radius:10px;"
        "background:linear-gradient(180deg,var(--panel),#0a1310);overflow:hidden}.axis,"
        ".pinter-row{display:grid;grid-template-columns:150px minmax(520px,1fr) 120px;gap:14px;"
        "align-items:center}.axis{padding:14px 16px 6px;color:var(--muted);font-size:12px}"
        ".scale{position:relative;height:30px;border-bottom:1px solid #355b4e}.scale span{"
        "position:absolute;bottom:4px;transform:translateX(-50%%);white-space:nowrap}"
        ".scale .today-label{top:0;bottom:auto;color:var(--accent);font-weight:800}.pinter-row{"
        "padding:14px 16px;"
        "border-top:1px solid #20392f}.pinter-name strong,.pinter-status strong{display:block;"
        "font-size:15px}.pinter-name span,.pinter-status span{display:block;color:var(--muted);"
        "font-size:12px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.track{"
        "position:relative;height:58px;border:1px solid #29473d;border-radius:8px;background:"
        "repeating-linear-gradient(90deg,#13231e 0,#13231e 1px,transparent 1px,transparent "
        "25%%),linear-gradient(180deg,#08120f,#0d1915)}.empty-track{position:absolute;inset:0;"
        "display:flex;align-items:center;padding:0 14px;color:#6f8f83}.stage{position:absolute;"
        "top:10px;height:36px;border-radius:6px;display:flex;align-items:center;min-width:34px;"
        "z-index:1;"
        "box-shadow:inset 0 1px 0 #ffffff40}.stage span{padding:0 8px;white-space:nowrap;"
        "overflow:hidden;text-overflow:ellipsis;font-size:12px;font-weight:800;color:#07100d}"
        ".today-line{position:absolute;top:0;bottom:0;width:2px;background:var(--accent);"
        "box-shadow:0 0 12px #b7ff57aa;z-index:3}"
        ".brew{background:var(--blue)}.crash{background:var(--ice)}.condition{background:"
        "var(--amber)}.ready{background:var(--green)}.future{opacity:.32}.done{opacity:.72}"
        ".current{opacity:1;outline:2px solid #eefbf380;box-shadow:0 0 18px #b7ff5740,"
        "inset 0 1px 0 #ffffff55}.legend{display:flex;gap:10px;flex-wrap:wrap;color:"
        "var(--muted);font-size:12px;margin-top:12px}.swatch{display:inline-block;width:12px;"
        "height:12px;border-radius:3px;margin-right:5px;vertical-align:-2px}.note{margin-top:14px;"
        "color:var(--muted);font-size:12px}@media(max-width:760px){.top{display:block}.summary{"
        "grid-template-columns:repeat(2,minmax(0,1fr))}.timeline{overflow-x:auto}.axis,"
        ".pinter-row{grid-template-columns:130px 620px 100px}}</style></head><body><main "
        "class=\"wrap\"><div class=\"top\"><div><h1>Pinter Activity</h1><p class=\"sub\">"
        "Each Pinter has its own row. Time runs left to right using real dates; today's date is "
        "shown by the vertical green indicator.</p></div>",
        kHttpOkHeader);
    ok = ok && append_page_nav(cursor, remaining, ConfigWebPage::PinterActivity);
    ok = ok && append(
                   cursor, remaining,
                   "</div><section class=\"summary\"><div class=\"tile\"><strong>%u</strong><span>"
                   "Brewing</span></div><div "
                   "class=\"tile\"><strong>%u</strong><span>Conditioning</span></div><div class=\"tile\">"
                   "<strong>%u</strong><span>Ready</span></div></section><section class=\"timeline\">"
                   "<div class=\"axis\"><div></div><div class=\"scale\"><span style=\"left:0%%\">%s</span>"
                   "<span style=\"left:25%%\">%s</span><span style=\"left:50%%\">%s</span><span "
                   "style=\"left:75%%\">%s</span><span style=\"left:100%%\">%s</span>",
                   brewing, conditioning,
                   ready, axis_0, axis_7, axis_14, axis_21, axis_28);

    if (ok && today_visible)
    {
        ok = append(cursor, remaining,
                    "<span class=\"today-label\" style=\"left:%.2f%%\">%s</span>"
                    "<div class=\"today-line\" style=\"left:%.2f%%\" aria-hidden=\"true\"></div>",
                    today_percent, today_label, today_percent);
    }
    ok = ok && append(cursor, remaining, "</div><div>%s</div></div>", today_label);

    for (const PinterStatus& pinter : state.pinters)
    {
        ok = ok && append_pinter_activity_row(cursor, remaining, pinter, window_start_day,
                                              kTimelineDays, today_day);
    }

    ok = ok && append(
                   cursor, remaining,
                   "</section><div class=\"legend\"><span><i class=\"swatch brew\"></i>Brew</span>"
                   "<span><i class=\"swatch crash\"></i>Cold crash</span><span><i class=\"swatch "
                   "condition\"></i>Condition</span><span><i class=\"swatch ready\"></i>Ready</span>"
                   "</div><p class=\"note\">Start, fridge, and ready dates are stamped from the "
                   "CCU clock when those Pinter actions are pressed. Rows without a start date use "
                   "today until the next real event is recorded.</p></main></body></html>");

    if (!ok)
    {
        std::snprintf(g_response, sizeof(g_response),
                      "HTTP/1.1 500 Internal Server Error\r\n"
                      "Content-Type: text/plain; charset=utf-8\r\nConnection: close\r\n\r\n"
                      "Pinter activity page exceeded response buffer.\n");
        return false;
    }

    return true;
}

/// @brief Builds the live display preview page rendered in-browser from raw framebuffer data.
/// @returns True when the page fits in the response buffer.
bool build_preview_page()
{
    char* cursor = g_response;
    size_t remaining = sizeof(g_response);

    bool ok = append(
        cursor, remaining,
        "%s"
        "<!doctype html><html><head><meta name=\"viewport\" content=\"width=device-width,"
        "initial-scale=1\"><title>Merlin CCU Display Preview</title><style>"
        ":root{color-scheme:dark;--bg:#070b0a;--panel:#11211c;--line:#315348;--text:#eaf8ef;"
        "--muted:#8eb5a7;--accent:#b7ff57;--key-line:#5d6972;--key-face:#12181d;--key-top:#202831;"
        "--live:#ffe184;--rect-key-w:59px;--rect-key-h:42px;--font-small:9px;--font-large:14px}*{"
        "box-sizing:border-box}"
        "body{margin:0;background:radial-gradient(circle at 20%% -10%%,#27342f 0%%,#090e0d "
        "48%%,#050707 100%%);"
        "font:15px/1.45 'Trebuchet MS','Gill Sans MT','Segoe UI',sans-serif;color:var(--text)}"
        ".wrap{max-width:920px;margin:0 auto;padding:18px 14px 24px}"
        "h1{margin:0 0 6px;font-size:28px;letter-spacing:.03em;text-transform:uppercase}"
        "p{margin:0 0 12px;color:var(--muted)}"
        ".card{background:linear-gradient(180deg,var(--panel),#0b1613);border:1px solid "
        "var(--line);"
        "border-radius:14px;padding:12px;box-shadow:0 18px 42px #0007;overflow-x:auto}"
        ".meta{display:flex;gap:8px;align-items:center;flex-wrap:wrap;margin-bottom:10px}"
        ".badge{border:1px solid var(--line);border-radius:999px;padding:7px "
        "11px;color:var(--accent);"
        "font-size:12px;letter-spacing:.06em;text-transform:uppercase}"
        "button,a{border:1px solid "
        "var(--line);background:#0a1411;color:var(--text);border-radius:10px;"
        "padding:8px 11px;text-decoration:none;cursor:pointer}"
        ".intro{display:flex;justify-content:space-between;gap:16px;align-items:flex-end;"
        "flex-wrap:wrap;margin-bottom:14px}"
        ".tools{display:flex;gap:10px;flex-wrap:wrap}"
        ".ghost{border:1px solid var(--line);border-radius:999px;padding:9px 13px;color:"
        "var(--text);text-decoration:none;background:#0a1411;font-weight:700;font-size:12px;"
        "text-transform:uppercase;letter-spacing:.05em}"
        ".state{font-size:12px;color:var(--muted);display:inline-flex;align-items:center;min-width:"
        "88px;white-space:nowrap}"
        // 472px keeps the same ~18px slack around the widest row
        // (.display-shell, 426px) that the original 560px/514px pairing had,
        // now that the keypad/display shrank for issue #79's pixel-accuracy
        // fix -- see the comment above .display-shell.
        ".ccu-fixed{width:472px;min-width:472px;max-width:472px;margin:0 auto}"
        ".ccu{position:relative;width:472px;padding:14px;border:1px solid "
        "#2f3336;border-radius:26px;"
        "background:linear-gradient(160deg,#2d3134 0%%,#121417 44%%,#0b0d0e 100%%);"
        "box-shadow:inset 0 1px 0 #59606766,0 14px 36px #0009}"
        ".ccu:before{content:'';position:absolute;inset:8px;border-radius:20px;border:1px solid "
        "#454d55;pointer-events:none;opacity:.75}"
        ".ccu:after{content:'';position:absolute;inset:0;border-radius:26px;pointer-events:none;"
        "box-shadow:inset 0 18px 26px #ffffff08,inset 0 -14px 22px #000a}"
        ".row{display:grid}"
        ".top-row{grid-template-columns:repeat(6,var(--rect-key-w));gap:8px;justify-content:center}"
        ".top-gap{border:1px solid #2e3438;border-radius:12px;background:#151b1f;opacity:.85}"
        ".top-gap.led-mask{position:relative;overflow:hidden;border-color:#394047;background:"
        "linear-gradient(180deg,#1a2025,#0f1418)}"
        ".top-gap.led-mask:before{content:'';position:absolute;inset:3px;border-radius:9px;"
        "background:#0a0f12;"
        "box-shadow:inset 0 0 0 1px #2d3338,inset 0 8px 10px #0009}"
        ".top-gap.led-mask:after{content:'';position:absolute;inset:6px;border-radius:7px;"
        "background:#161206;opacity:.28;"
        "box-shadow:inset 0 0 12px #000c}"
        ".led-label{position:absolute;inset:0;display:flex;align-items:center;justify-content:"
        "center;z-index:2;"
        "font-size:15px;font-weight:800;letter-spacing:.08em;color:#31342e;text-shadow:0 1px 0 "
        "#000}"
        ".top-gap.led-mask.on .led-label{color:#f2cd41;text-shadow:0 0 7px #e5b416cc,0 0 2px "
        "#fff2a0cc}"
        ".top-gap.led-mask.flash-slow .led-label{animation:labelBlinkSlow 1.4s steps(1,end) "
        "infinite}"
        ".top-gap.led-mask.flash-fast .led-label{animation:labelBlinkFast .55s steps(1,end) "
        "infinite}"
        "@keyframes labelBlinkSlow{0%%,45%%{color:#f2cd41;text-shadow:0 0 7px #e5b416cc,0 0 2px "
        "#fff2a0cc}"
        "46%%,100%%{color:#31342e;text-shadow:0 1px 0 #000}}"
        "@keyframes labelBlinkFast{0%%,40%%{color:#f2cd41;text-shadow:0 0 7px #e5b416cc,0 0 2px "
        "#fff2a0cc}"
        "41%%,100%%{color:#31342e;text-shadow:0 1px 0 #000}}"
        // width:fit-content so this bordered bay hugs .display-shell's own
        // (now narrower) width instead of stretching to fill .ccu's full
        // content column and leaving a visible empty margin around the
        // softkey arrows.
        ".display-bay{width:fit-content;margin:10px auto 0;padding:8px 7px "
        "6px;border-radius:22px;background:linear-gradient(170deg,#1e2429,#0c1013);"
        "box-shadow:inset 0 1px 0 #6c758042,inset 0 -1px 0 #050709}"
        // Canvas is sized 1:1 with the native kUiWidth x kUiHeight bitmap
        // (substituted in below) -- no CSS scaling, so glyphs render
        // pixel-for-pixel instead of through a mismatched fractional stretch
        // (issue #79). The surrounding bezel/softkey-row geometry is scaled
        // down proportionally from its previous 340x432 tuning to match --
        // --rect-key-w/--rect-key-h/--font-small/--font-large (top-row and
        // keypad matrix buttons) need the same ~0.75 scale applied, or they
        // read as oversized next to the now-smaller display. justify-content
        // centers this narrower grid within .display-bay, which otherwise
        // left-aligns it while the (justify-content:center) top-row/keypad
        // above and below stay centered -- the two together are what made
        // the whole preview look mis-proportioned and shifted left.
        ".display-shell{display:grid;grid-template-columns:68px 270px "
        "68px;gap:10px;align-items:start;justify-content:center}"
        ".screen-wrap{width:270px;height:338px;border:2px solid "
        "#5a6268;border-radius:20px;overflow:hidden;background:linear-gradient(180deg,#1a2126,#"
        "0a0e11);"
        "padding:7px;position:relative;box-shadow:inset 0 2px 3px #ffffff1f,inset 0 -2px 4px "
        "#000a,0 1px 0 #000}"
        ".screen-wrap "
        "canvas{display:block;width:%dpx;height:%dpx;image-rendering:pixelated;image-rendering:"
        "crisp-edges;background:#070d0a}"
        ".soft-column{position:relative;height:338px}"
        ".soft-cell{position:absolute;left:0;right:0;display:grid;align-items:center}"
        ".soft-cell.r0{top:33px}.soft-cell.r1{top:90px}.soft-cell.r2{top:148px}.soft-cell.r3{top:"
        "206px}.soft-cell.r4{top:264px}"
        ".left-soft .soft-cell{grid-template-columns:auto 14px;column-gap:4px}"
        ".right-soft .soft-cell{grid-template-columns:14px auto;column-gap:4px}"
        ".soft-cell .tick{height:2px;background:#d9ddd7;border-radius:2px;opacity:.9;box-shadow:0 "
        "0 3px #ffffff80}"
        ".soft-cell .key{width:52px;height:52px;padding:6px 2px;border-radius:13px}"
        ".keybed{width:fit-content;margin:10px auto 0;padding:8px;border-radius:18px;background:"
        "linear-gradient(170deg,#"
        "1d2328,#0c1013);"
        "box-shadow:inset 0 1px 0 #6d778244,inset 0 -1px 0 #06090b}"
        ".nav-row{grid-template-columns:repeat(6,var(--rect-key-w));gap:8px;justify-content:center;"
        "margin-top:0}"
        ".keypad{display:grid;grid-template-columns:repeat(6,var(--rect-key-w));gap:8px;justify-"
        "content:center;margin-top:8px}"
        ".key{border:1px solid var(--key-line);border-radius:12px;padding:8px 6px;"
        "background:linear-gradient(180deg,var(--key-top),var(--key-face));color:#edf1dc;width:var("
        "--rect-key-w);height:var(--rect-key-h);"
        "font-weight:700;letter-spacing:.03em;text-transform:uppercase;display:flex;flex-direction:"
        "column;"
        "align-items:center;justify-content:center;text-align:center;gap:1px;box-shadow:inset 0 "
        "1px 0 #ffffff22,0 2px 0 #020304;"
        "transition:transform .08s ease,box-shadow .08s ease,border-color .08s ease}"
        ".key>span:first-child{font-size:var(--font-small);line-height:1.05;letter-spacing:.04em}"
        ".key .sub{font-size:var(--font-small);opacity:1;letter-spacing:.04em;line-height:1.05}"
        ".key .sub.small{font-size:var(--font-small);letter-spacing:.04em}"
        ".key-alpha{align-items:flex-start;justify-content:flex-start;text-align:left;padding:5px "
        "7px 6px}"
        ".key-bottom-centre{align-items:center;justify-content:flex-end;text-align:center;padding:"
        "6px 6px 7px}"
        ".key-alpha>span:first-child,.key-emphasis>span:first-child{font-size:var(--font-large);"
        "line-height:1;letter-spacing:.02em}"
        ".key-alpha .sub{margin-top:auto;align-self:center}"
        ".key[data-button-id]{cursor:pointer;color:var(--live)}"
        ".key[data-button-id] .sub{color:var(--live)}"
        ".key[data-button-id]:hover{border-color:#8db29f}"
        ".key.down{transform:translateY(1px);box-shadow:inset 0 1px 0 #0008,0 1px 0 "
        "#020304;border-color:#97c7af}"
        ".key.ghost{color:#a8aeb4;border-style:dashed;opacity:.78}"
        ".hint-line{margin:9px 2px 0;font-size:12px;color:var(--muted)}"
        ".keystate{margin-top:10px;padding:8px 10px;border:1px solid "
        "var(--line);border-radius:8px;font-size:12px;color:var(--accent);background:#07110d;min-"
        "height:38px}"
        "body.popup-mode .wrap{max-width:790px;padding:10px 8px 12px}"
        "body.popup-mode .intro{display:none}"
        "body.popup-mode .card{padding:10px}"
        "@media (max-width:760px){"
        ".wrap{padding:12px 8px 18px}.ccu:before{inset:8px}.top-row,.nav-row,.keypad{gap:8px}}"
        "</style></head><body><main class=\"wrap\"><header class=\"intro\"><h1>Display Preview</h1>"
        "<p>Live framebuffer mirror plus a browser keypad so the CCU can be driven from your "
        "laptop.</p>",
        kHttpOkHeader, kUiWidth, kUiHeight);
    ok = ok && append_page_nav(cursor, remaining, ConfigWebPage::Preview);
    ok = ok && append(
        cursor, remaining,
        "</header>"
        "<section class=\"card\"><div class=\"meta\"><span class=\"badge\">%d x %d</span>"
        "<button id=\"toggle\" type=\"button\">Pause</button><button id=\"open_popup\" "
        "type=\"button\">Pop-out</button>"
        "<span id=\"state\" class=\"state\">Starting...</span></div>"
        "<div class=\"ccu-fixed\"><div class=\"ccu\" aria-label=\"Virtual CCU keypad\">"
        "<div class=\"row top-row\">"
        "<button class=\"key\" type=\"button\" data-button-id=\"Alert\" title=\"Open alert "
        "list\"><span>Alert</span></button>"
        "<div id=\"alert_led\" class=\"top-gap led-mask\" aria-hidden=\"true\"><span "
        "class=\"led-label\">ALRT</span></div><div id=\"test_led\" class=\"top-gap led-mask\" "
        "aria-hidden=\"true\"><span class=\"led-label\">TEST</span></div>"
        "<button class=\"key\" type=\"button\" data-button-id=\"Test\" title=\"Cycle TEST "
        "lamp\"><span>Test</span></button>"
        "<button class=\"key\" type=\"button\" data-button-id=\"Brt\"><span>Brt</span></button>"
        "<button class=\"key\" type=\"button\" data-button-id=\"Dim\"><span>Dim</span></button></div>"
        "<div class=\"display-bay\"><div class=\"display-shell\">"
        "<div class=\"soft-column left-soft\">"
        "<div class=\"soft-cell r0\"><button class=\"key\" type=\"button\" "
        "data-button-id=\"LeftTop\"><span>&#8594;</span></button><span class=\"tick\" "
        "aria-hidden=\"true\"></span></div>"
        "<div class=\"soft-cell r1\"><button class=\"key\" type=\"button\" "
        "data-button-id=\"LeftUpper\"><span>&#8594;</span></button><span class=\"tick\" "
        "aria-hidden=\"true\"></span></div>"
        "<div class=\"soft-cell r2\"><button class=\"key\" type=\"button\" "
        "data-button-id=\"LeftMiddle\"><span>&#8594;</span></button><span class=\"tick\" "
        "aria-hidden=\"true\"></span></div>"
        "<div class=\"soft-cell r3\"><button class=\"key\" type=\"button\" "
        "data-button-id=\"LeftLower\"><span>&#8594;</span></button><span class=\"tick\" "
        "aria-hidden=\"true\"></span></div>"
        "<div class=\"soft-cell r4\"><button class=\"key\" type=\"button\" "
        "data-button-id=\"LeftBottom\"><span>&#8594;</span></button><span class=\"tick\" "
        "aria-hidden=\"true\"></span></div>"
        "</div>"
        "<div class=\"screen-wrap\"><canvas id=\"fb\" width=\"%d\" height=\"%d\"></canvas></div>"
        "<div class=\"soft-column right-soft\">"
        "<div class=\"soft-cell r0\"><span class=\"tick\" aria-hidden=\"true\"></span><button "
        "class=\"key\" type=\"button\" "
        "data-button-id=\"RightTop\"><span>&#8592;</span></button></div>"
        "<div class=\"soft-cell r1\"><span class=\"tick\" aria-hidden=\"true\"></span><button "
        "class=\"key\" type=\"button\" "
        "data-button-id=\"RightUpper\"><span>&#8592;</span></button></div>"
        "<div class=\"soft-cell r2\"><span class=\"tick\" aria-hidden=\"true\"></span><button "
        "class=\"key\" type=\"button\" "
        "data-button-id=\"RightMiddle\"><span>&#8592;</span></button></div>"
        "<div class=\"soft-cell r3\"><span class=\"tick\" aria-hidden=\"true\"></span><button "
        "class=\"key\" type=\"button\" "
        "data-button-id=\"RightLower\"><span>&#8592;</span></button></div>"
        "<div class=\"soft-cell r4\"><span class=\"tick\" aria-hidden=\"true\"></span><button "
        "class=\"key\" type=\"button\" "
        "data-button-id=\"RightBottom\"><span>&#8592;</span></button></div>"
        "</div></div></div>"
        "<div class=\"keybed\"><div class=\"row nav-row\">"
        "<button class=\"key key-emphasis\" type=\"button\" "
        "data-button-id=\"Ltrs\"><span>Ltrs</span></button>"
        "<button class=\"key\" type=\"button\" data-button-id=\"BackStep\"><span>Back</span><span "
        "class=\"sub\">Step</span></button>"
        "<button class=\"key\" type=\"button\" "
        "data-button-id=\"CursorLeft\"><span>&#8592;</span></button>"
        "<button class=\"key\" type=\"button\" "
        "data-button-id=\"CursorRight\"><span>&#8594;</span></button>"
        "<button class=\"key\" type=\"button\" data-button-id=\"Slash\"><span>/</span></button>"
        "<button class=\"key key-emphasis\" type=\"button\" "
        "data-button-id=\"Clr\"><span>Clr</span></button></div>"
        "<div class=\"keypad\">"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaA\"><span>A</span><span class=\"sub\">Comm</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaB\"><span>B</span><span class=\"sub\">R Nav</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaC\"><span>C</span><span class=\"sub\">Perf</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaD\"><span>D</span><span class=\"sub\">Ams</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaE\"><span>E</span><span class=\"sub\">Maint</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaF\"><span>F</span><span class=\"sub\">Iff</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaG\"><span>G</span><span class=\"sub\">Totes</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaH\"><span>H</span><span class=\"sub\">Dsply</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaI\"><span>I</span><span class=\"sub\">D Link</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaJ\"><span>J</span><span class=\"sub\">1</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaK\"><span>K</span><span class=\"sub\">2</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaL\"><span>L</span><span class=\"sub\">3</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaM\"><span>M</span><span class=\"sub\">Sonics</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaN\"><span>N</span><span class=\"sub\">Radar</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaO\"><span>O</span><span class=\"sub\">Esm</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaP\"><span>P</span><span class=\"sub\">4</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaQ\"><span>Q</span><span class=\"sub\">5</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaR\"><span>R</span><span class=\"sub\">6</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaS\"><span>S</span><span class=\"sub\">Stores</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaT\"><span>T</span><span class=\"sub\">Ads</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaU\"><span>U</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaV\"><span>V</span><span class=\"sub\">7</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaW\"><span>W</span><span class=\"sub\">8</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaX\"><span>X</span><span class=\"sub\">9</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaY\"><span>Y</span><span class=\"sub\">T Nav</span></button>"
        "<button class=\"key key-alpha\" type=\"button\" "
        "data-button-id=\"AlphaZ\"><span>Z</span><span class=\"sub\">T Data</span></button>"
        "<button class=\"key key-bottom-centre\" type=\"button\" "
        "data-button-id=\"TFunc\"><span>T Func</span></button>"
        "<button class=\"key\" type=\"button\" data-button-id=\"Dot\"><span>.</span></button>"
        "<button class=\"key\" type=\"button\" "
        "data-button-id=\"Zero\"><span>&oslash;</span></button>"
        "<button class=\"key\" type=\"button\" data-button-id=\"Spc\"><span>Spc</span><span "
        "class=\"sub small\">:</span></button>"
        "</div><p class=\"hint-line\">All confirmed matrix keys are mapped. LTRS cycles ABC, "
        "123, and abc input modes.</p></div></div></div>"
        "<div class=\"keystate\" id=\"keys_state\">Ready. Press any keypad key to send an "
        "event.</div></section>"
        "<script>"
        "(function(){"
        "const w=%d,h=%d,s=%d;"
        "const canvas=document.getElementById('fb');"
        "const ctx=canvas.getContext('2d');"
        "const image=ctx.createImageData(w,h);"
        "const pixels=image.data;"
        "const state=document.getElementById('state');"
        "const toggle=document.getElementById('toggle');"
        "const popupButton=document.getElementById('open_popup');"
        "const alertLed=document.getElementById('alert_led');"
        "const testLed=document.getElementById('test_led');"
        "const keysState=document.getElementById('keys_state');"
        "const mappedKeys=document.querySelectorAll('.key[data-button-id]');"
        "const isPopupMode=window.location.search.indexOf('popup=1')>=0;"
        "if(isPopupMode){document.body.classList.add('popup-mode');}"
        "let running=true;"
        "let timer=null;"
        "let frameFetchInFlight=false;"
        "let frameAbortController=null;"
        "let panelFetchInFlight=false;"
        "let panelAbortController=null;"
        "let keyPostInFlight=false;"
        "const keyQueue=[];"
        "let consecutiveFrameFailures=0;"
        "function setKeyState(text){if(keysState){keysState.textContent=text;}}"
        "function openPopup(){"
        "if(isPopupMode){return;}"
        "const popup=window.open('/preview?popup=1','merlin_preview_window',"
        "'popup=yes,width=900,height=1550,resizable=yes,scrollbars=yes');"
        "if(popup){popup.focus();}"
        "}"
        "function "
        "flashKey(key){key.classList.add('down');setTimeout(function(){key.classList.remove('down')"
        ";},120);}"
        "function delay(ms){return new Promise(function(resolve){setTimeout(resolve,ms);});}"
        "function newAbortController(){return typeof AbortController==='function'?new "
        "AbortController():null;}"
        "function abortLowPriorityFetches(){"
        "if(frameAbortController){frameAbortController.abort();frameAbortController=null;}"
        "if(panelAbortController){panelAbortController.abort();panelAbortController=null;}"
        "}"
        "async function sendVirtualKeyNow(id,type){"
        "for(let attempt=1;attempt<=12;attempt++){"
        "const controller=newAbortController();"
        "const timeoutId=controller?setTimeout(function(){controller.abort();},1500):null;"
        "try{"
        "const response=await fetch('/api/button',{method:'POST',cache:'no-store',"
        "headers:{'Content-Type':'application/x-www-form-urlencoded'},"
        "body:'id='+encodeURIComponent(id)+'&type='+encodeURIComponent(type),"
        "signal:controller?controller.signal:undefined});"
        "if(timeoutId){clearTimeout(timeoutId);}"
        "const message=(await response.text()).trim();"
        "if(!response.ok){throw new Error(message||('HTTP '+response.status));}"
        "setKeyState(message);"
        "return true;"
        "}catch(error){"
        "if(timeoutId){clearTimeout(timeoutId);}"
        "const text=String(error&&error.message?error.message:error);"
        "const timedOut=error&&error.name==='AbortError';"
        "const networkError=error instanceof TypeError;"
        "const busy=timedOut||networkError||/busy|503|retry/i.test(text);"
        "if(attempt<12&&busy){await delay(Math.min(250,30*attempt));continue;}"
        "setKeyState('Key send failed: '+(timedOut?'timed out':text));"
        "return false;"
        "}"
        "}"
        "return false;"
        "}"
        "async function flushVirtualKeys(){"
        "if(keyPostInFlight){return;}"
        "keyPostInFlight=true;"
        "try{"
        "while(keyQueue.length>0){"
        "const next=keyQueue.shift();"
        "await sendVirtualKeyNow(next.id,next.type);"
        "}"
        "}finally{keyPostInFlight=false;if(running){void refreshPanelState();void refresh();}}"
        "}"
        "function queueVirtualKey(id,type){"
        "abortLowPriorityFetches();"
        "keyQueue.push({id:id,type:type});"
        "if(keyPostInFlight){return;}"
        "void flushVirtualKeys();"
        "}"
        "function triggerMappedKey(key){"
        "const id=key.getAttribute('data-button-id');"
        "if(!id){return;}"
        "flashKey(key);"
        "queueVirtualKey(id,'pressed');"
        "}"
        "function bindVirtualKeys(){"
        "for(let "
        "i=0;i<mappedKeys.length;i++){mappedKeys[i].addEventListener('click',function(){"
        "triggerMappedKey(this);});}"
        "const keyboardMap={"
        "'1':'AlphaJ','2':'AlphaK','3':'AlphaL','4':'AlphaP','5':'AlphaQ','6':'AlphaR',"
        "'7':'AlphaV','8':'AlphaW','9':'AlphaX','0':'Zero',"
        "'a':'AlphaA','b':'AlphaB','c':'AlphaC','d':'AlphaD','e':'AlphaE','f':'AlphaF',"
        "'g':'AlphaG','h':'AlphaH','i':'AlphaI','j':'AlphaJ','k':'AlphaK','l':'AlphaL',"
        "'m':'AlphaM','n':'AlphaN','o':'AlphaO','p':'AlphaP','q':'AlphaQ','r':'AlphaR',"
        "'s':'AlphaS','t':'AlphaT','u':'AlphaU','v':'AlphaV','w':'AlphaW','x':'AlphaX',"
        "'y':'AlphaY','z':'AlphaZ','.':'Dot','/':'Slash',' ':'Spc',"
        "'ArrowLeft':'CursorLeft','ArrowRight':'CursorRight','Backspace':'BackStep','Delete':'Clr',"
        "'Escape':'Clr','Tab':'Ltrs','F11':'Alert','F12':'Test',"
        "'F1':'LeftTop','F2':'LeftUpper','F3':'LeftMiddle','F4':'LeftLower','F5':'LeftBottom',"
        "'F6':'RightTop','F7':'RightUpper','F8':'RightMiddle','F9':'RightLower','F10':'RightBottom'"
        "};"
        "document.addEventListener('keydown',function(event){"
        "if(event.repeat){return;}"
        "const keyName=event.key.length===1?event.key.toLowerCase():event.key;"
        "const mapped=keyboardMap[keyName];"
        "if(!mapped){return;}"
        "event.preventDefault();"
        "const key=document.querySelector('[data-button-id=\"'+mapped+'\"]');"
        "if(key){triggerMappedKey(key);}"
        "});"
        "}"
        "function draw(bytes){"
        "let src=0;"
        "for(let y=0;y<h;y++){"
        "for(let xb=0;xb<s;xb++){"
        "const value=bytes[src++];"
        "for(let bit=0;bit<8;bit++){"
        "const x=(xb<<3)+bit;"
        "if(x>=w){continue;}"
        "const on=(value&(0x80>>bit))!==0;"
        "const p=((y*w)+x)*4;"
        "if(on){pixels[p]=255;pixels[p+1]=214;pixels[p+2]=64;pixels[p+3]=255;}"
        "else{pixels[p]=8;pixels[p+1]=16;pixels[p+2]=14;pixels[p+3]=255;}"
        "}"
        "}"
        "}"
        "ctx.putImageData(image,0,0);"
        "}"
        "function decodeRle(encoded){"
        "const decoded=new Uint8Array(h*s);"
        "let src=0;let dst=0;"
        "while(src+1<encoded.length&&dst<decoded.length){"
        "const count=encoded[src++];const value=encoded[src++];"
        "decoded.fill(value,dst,Math.min(decoded.length,dst+count));"
        "dst+=count;"
        "}"
        "if(dst!==decoded.length){throw new Error('Frame decode '+dst);}"
        "return decoded;"
        "}"
        "async function refresh(){"
        "if(!running||frameFetchInFlight||keyPostInFlight||keyQueue.length>0){return;}"
        "const controller=newAbortController();"
        "const options={cache:'no-store'};"
        "if(controller){options.signal=controller.signal;}"
        "frameAbortController=controller;"
        "frameFetchInFlight=true;"
        "try{"
        "const response=await fetch('/api/framebuffer.rle?t='+Date.now(),options);"
        "if(!response.ok){throw new Error('HTTP '+response.status);}"
        "const bytes=decodeRle(new Uint8Array(await response.arrayBuffer()));"
        "if(bytes.length!==(h*s)){throw new Error('Frame size '+bytes.length);}"
        "draw(bytes);"
        "consecutiveFrameFailures=0;"
        "state.textContent='Live';"
        "}catch(error){"
        "if(error&&error.name==='AbortError'){return;}"
        "consecutiveFrameFailures++;"
        "if(consecutiveFrameFailures>=3){state.textContent='Signal lost';}"
        "}finally{"
        "frameFetchInFlight=false;"
        "if(frameAbortController===controller){frameAbortController=null;}"
        "}"
        "}"
        "function schedule(){"
        "if(timer!==null){clearInterval(timer);timer=null;}"
        "if(running){timer=setInterval(refresh,350);}"
        "}"
        "toggle.addEventListener('click',function(){"
        "running=!running;"
        "toggle.textContent=running?'Pause':'Resume';"
        "state.textContent=running?'Live':'Paused';"
        "schedule();"
        "if(running){refresh();}"
        "});"
        "if(popupButton){popupButton.addEventListener('click',function(){openPopup();});}"
        "if(isPopupMode&&popupButton){popupButton.style.display='none';}"
        "function setLedMode(node,mode){"
        "if(!node){return;}"
        "node.classList.remove('on','flash-slow','flash-fast');"
        "if(mode==='on'){node.classList.add('on');return;}"
        "if(mode==='flash_slow'){node.classList.add('flash-slow');return;}"
        "if(mode==='flash_fast'){node.classList.add('flash-fast');return;}"
        "}"
        "async function refreshPanelState(){"
        "if(panelFetchInFlight||keyPostInFlight||keyQueue.length>0||frameFetchInFlight){return;}"
        "const controller=newAbortController();"
        "const options={cache:'no-store'};"
        "if(controller){options.signal=controller.signal;}"
        "panelAbortController=controller;"
        "panelFetchInFlight=true;"
        "try{"
        "const response=await fetch('/api/panel-state?t='+Date.now(),options);"
        "if(!response.ok){return;}"
        "const text=(await response.text()).trim();"
        "const lines=text.split(/\\r?\\n/);"
        "for(let i=0;i<lines.length;i++){"
        "const parts=lines[i].split('=');"
        "if(parts.length!==2){continue;}"
        "if(parts[0]==='alert'){setLedMode(alertLed,parts[1]);continue;}"
        "if(parts[0]==='test'){setLedMode(testLed,parts[1]);continue;}"
        "}"
        "}catch(error){"
        "if(!(error&&error.name==='AbortError')){return;}"
        "}finally{"
        "panelFetchInFlight=false;"
        "if(panelAbortController===controller){panelAbortController=null;}"
        "}"
        "}"
        "bindVirtualKeys();"
        "setInterval(refreshPanelState,600);"
        "refreshPanelState();"
        "schedule();"
        "refresh();"
        "})();"
        "</script></main></body></html>",
        kUiWidth, kUiHeight, kUiWidth, kUiHeight, kUiWidth, kUiHeight, kUiStride);
    if (!ok)
    {
        std::snprintf(g_response, sizeof(g_response),
                      "HTTP/1.1 500 Internal Server Error\r\n"
                      "Content-Type: text/plain; charset=utf-8\r\nConnection: close\r\n\r\n"
                      "Display preview page exceeded response buffer.\n");
        return false;
    }

    return true;
}

/// @brief Builds one raw framebuffer response for browser-side preview rendering.
size_t build_framebuffer_response()
{
    const int header_len = std::snprintf(g_response, sizeof(g_response), "%s", kHttpBinaryHeader);
    if (header_len <= 0 || static_cast<size_t>(header_len) >= sizeof(g_response))
    {
        return 0;
    }

    if (static_cast<size_t>(header_len) + kUiFbSize > sizeof(g_response))
    {
        return 0;
    }

    const uint8_t* source = framebuffer::front();
    if (source == nullptr)
    {
        return 0;
    }

    std::memcpy(g_response + header_len, source, kUiFbSize);
    return static_cast<size_t>(header_len) + kUiFbSize;
}

/// @brief Builds a run-length encoded framebuffer response for browser preview.
/// @details Status and menu pages contain long spans of identical bytes. Sending
/// `(count, value)` pairs keeps the local preview responsive on a constrained
/// single-session HTTP server without changing the actual display framebuffer.
size_t build_framebuffer_rle_response()
{
    const int header_len = std::snprintf(g_response, sizeof(g_response), "%s", kHttpBinaryHeader);
    if (header_len <= 0 || static_cast<size_t>(header_len) >= sizeof(g_response))
    {
        return 0;
    }

    const uint8_t* source = framebuffer::front();
    if (source == nullptr)
    {
        return 0;
    }

    size_t write_index = static_cast<size_t>(header_len);
    size_t read_index = 0U;
    while (read_index < static_cast<size_t>(kUiFbSize))
    {
        const uint8_t value = source[read_index];
        uint8_t run_length = 1U;
        while (read_index + run_length < static_cast<size_t>(kUiFbSize) && run_length < 255U &&
               source[read_index + run_length] == value)
        {
            ++run_length;
        }

        if (write_index + 2U > sizeof(g_response))
        {
            return 0;
        }

        g_response[write_index++] = static_cast<char>(run_length);
        g_response[write_index++] = static_cast<char>(value);
        read_index += run_length;
    }

    return write_index;
}

/// @brief Builds a PBM (P4) snapshot response for regression capture and diffing.
/// @details The payload is a valid binary PBM image using the current UI
/// framebuffer bit packing, so host tooling can save and compare snapshots.
size_t build_framebuffer_pbm_response()
{
    const int http_header_len = std::snprintf(g_response, sizeof(g_response), "%s", kHttpPbmHeader);
    if (http_header_len <= 0 || static_cast<size_t>(http_header_len) >= sizeof(g_response))
    {
        return 0;
    }

    const int pbm_header_len = std::snprintf(
        g_response + http_header_len, sizeof(g_response) - static_cast<size_t>(http_header_len),
        "P4\n%d %d\n", kUiWidth, kUiHeight);
    if (pbm_header_len <= 0)
    {
        return 0;
    }

    const size_t header_total =
        static_cast<size_t>(http_header_len) + static_cast<size_t>(pbm_header_len);
    if (header_total >= sizeof(g_response) || header_total + kUiFbSize > sizeof(g_response))
    {
        return 0;
    }

    const uint8_t* source = framebuffer::front();
    if (source == nullptr)
    {
        return 0;
    }

    std::memcpy(g_response + header_total, source, kUiFbSize);
    return header_total + kUiFbSize;
}

/// @brief Builds a PNG of the panel for Home Assistant picture cards and
/// browsers (#159).
/// @details Typical pages are 0.5 to 2 KB, so a poll every few seconds costs
/// the single-session server little; it is sent low priority, so a key press
/// still pre-empts it.
size_t build_framebuffer_png_response()
{
    const size_t header_len = sizeof(kHttpPngHeader) - 1U;
    std::memcpy(g_response, kHttpPngHeader, header_len);
    const uint8_t* source = framebuffer::front();
    if (source == nullptr)
    {
        return 0;
    }
    const size_t png_len = png_encoder::encode_1bpp(
        source, kUiWidth, kUiHeight, kUiStride, png_encoder::kPanelPaper, png_encoder::kPanelInk,
        reinterpret_cast<uint8_t*>(g_response + header_len), sizeof(g_response) - header_len);
    return png_len == 0U ? 0U : header_len + png_len;
}

/// @brief Returns true when the first request line matches the provided path.
/// @details Accepts plain path, optional trailing slash, and optional query.
bool matches_get_path(const char* request, const char* path)
{
    if (request == nullptr || path == nullptr)
    {
        return false;
    }

    const char* prefix = "GET ";
    const size_t prefix_len = std::strlen(prefix);
    const size_t path_len = std::strlen(path);
    if (std::strncmp(request, prefix, prefix_len) != 0)
    {
        return false;
    }

    const char* uri = request + prefix_len;
    if (std::strncmp(uri, path, path_len) != 0)
    {
        return false;
    }

    const char terminator = uri[path_len];
    return terminator == ' ' || terminator == '/' || terminator == '?';
}

/// @brief Returns true when the first request line matches the provided POST path.
/// @details Accepts plain path, optional trailing slash, and optional query.
bool matches_post_path(const char* request, const char* path)
{
    if (request == nullptr || path == nullptr)
    {
        return false;
    }

    const char* prefix = "POST ";
    const size_t prefix_len = std::strlen(prefix);
    const size_t path_len = std::strlen(path);
    if (std::strncmp(request, prefix, prefix_len) != 0)
    {
        return false;
    }

    const char* uri = request + prefix_len;
    if (std::strncmp(uri, path, path_len) != 0)
    {
        return false;
    }

    const char terminator = uri[path_len];
    return terminator == ' ' || terminator == '/' || terminator == '?';
}

/// @brief Resolves one posted web button id into the firmware button enum.
bool parse_web_button_id(const char* web_id, ButtonId* out_button_id)
{
    if (web_id == nullptr || out_button_id == nullptr)
    {
        return false;
    }

    const WebButtonBinding* const binding =
        std::find_if(kWebButtonBindings.begin(), kWebButtonBindings.end(),
                     [web_id](const WebButtonBinding& candidate)
                     { return std::strcmp(candidate.web_id, web_id) == 0; });
    if (binding == kWebButtonBindings.end())
    {
        return false;
    }

    *out_button_id = binding->button_id;
    return true;
}

/// @brief Parses one posted button edge string into the firmware event enum.
bool parse_button_event_type(const char* text, ButtonEventType* out_type)
{
    if (text == nullptr || out_type == nullptr)
    {
        return false;
    }

    if (std::strcmp(text, "pressed") == 0)
    {
        *out_type = ButtonEventType::Pressed;
        return true;
    }

    if (std::strcmp(text, "released") == 0)
    {
        *out_type = ButtonEventType::Released;
        return true;
    }

    return false;
}

/// @brief Returns one stable text token for a logical lamp mode.
const char* lamp_mode_text_token(LampMode mode)
{
    switch (mode)
    {
    case LampMode::Off:
        return "off";
    case LampMode::On:
        return "on";
    case LampMode::FlashSlow:
        return "flash_slow";
    case LampMode::FlashFast:
        return "flash_fast";
    }

    return "off";
}

/// @brief Finds one field in a URL-encoded form body and decodes its value.
/// @details Decodes straight from the body rather than from a copy: this runs
/// in the lwIP callback on top of the main loop's stack, and a copy of the
/// whole body (kRequestCapacity) was larger than the 4 KB core-0 stack (#164).
/// A value longer than `output_size - 1` is cut there; callers size `output`
/// one past the field so an over-long value still fails validation.
bool get_form_value(const char* body, const char* key, char* output, size_t output_size)
{
    if (body == nullptr || key == nullptr || output == nullptr || output_size == 0U)
    {
        return false;
    }

    output[0] = '\0';
    const char* field = body;
    while (*field != '\0')
    {
        const char* field_end = std::strchr(field, '&');
        if (field_end == nullptr)
        {
            field_end = field + std::strlen(field);
        }

        const auto* equals = static_cast<const char*>(
            std::memchr(field, '=', static_cast<size_t>(field_end - field)));
        if (equals != nullptr && form_name_matches(field, equals, key))
        {
            size_t length = 0U;
            const char* in = equals + 1;
            while (in < field_end && length + 1U < output_size)
            {
                output[length++] = next_form_char(in, field_end);
            }
            output[length] = '\0';
            return true;
        }

        if (*field_end == '\0')
        {
            break;
        }
        field = field_end + 1;
    }

    return false;
}

bool form_has_key(const char* body, const char* key)
{
    char value[8] = {};
    return get_form_value(body, key, value, sizeof(value));
}

/// @brief Parses a required TCP/HTTP port and rejects malformed form input.
/// @details Configuration should fail loudly when a browser submits invalid
/// numeric text; silently keeping the old port makes it look as though a save
/// succeeded when part of the form was ignored.
bool parse_port_field(const char* text, uint16_t* out_port)
{
    if (text == nullptr || text[0] == '\0' || out_port == nullptr)
    {
        return false;
    }

    char* end = nullptr;
    const unsigned long value = std::strtoul(text, &end, 10);
    if (end == text || *end != '\0' || value == 0 || value > 65535UL)
    {
        return false;
    }

    *out_port = static_cast<uint16_t>(value);
    return true;
}

/// @brief Parses a bounded unsigned integer and rejects malformed text.
bool parse_u16_field(const char* text, uint16_t min_value, uint16_t max_value, uint16_t* out_value)
{
    if (text == nullptr || text[0] == '\0' || out_value == nullptr)
    {
        return false;
    }

    char* end = nullptr;
    const unsigned long value = std::strtoul(text, &end, 10);
    if (end == text || *end != '\0' || value < min_value || value > max_value)
    {
        return false;
    }

    *out_value = static_cast<uint16_t>(value);
    return true;
}

WeatherSource parse_weather_source(const char* text, WeatherSource fallback)
{
    if (std::strcmp(text, "open_meteo") == 0)
    {
        return WeatherSource::OpenMeteo;
    }
    if (std::strcmp(text, "met_norway") == 0)
    {
        return WeatherSource::OpenMeteo;
    }
    if (std::strcmp(text, "home_assistant") == 0)
    {
        return WeatherSource::HomeAssistant;
    }
    return fallback;
}

TimeZoneSelection parse_time_zone(const char* text, TimeZoneSelection fallback)
{
    if (std::strcmp(text, "atlantic") == 0)
    {
        return TimeZoneSelection::AtlanticStandard;
    }
    if (std::strcmp(text, "argentina") == 0)
    {
        return TimeZoneSelection::ArgentinaStandard;
    }
    if (std::strcmp(text, "south_georgia") == 0)
    {
        return TimeZoneSelection::SouthGeorgia;
    }
    if (std::strcmp(text, "azores") == 0)
    {
        return TimeZoneSelection::Azores;
    }
    if (std::strcmp(text, "central_european") == 0)
    {
        return TimeZoneSelection::CentralEuropean;
    }
    if (std::strcmp(text, "eastern_european") == 0)
    {
        return TimeZoneSelection::EasternEuropean;
    }
    if (std::strcmp(text, "arabia") == 0)
    {
        return TimeZoneSelection::ArabiaStandard;
    }
    if (std::strcmp(text, "gulf") == 0)
    {
        return TimeZoneSelection::GulfStandard;
    }
    if (std::strcmp(text, "london") == 0)
    {
        return TimeZoneSelection::EuropeLondon;
    }
    return fallback;
}

ScreenSaverSelection parse_screen_saver(const char* text, ScreenSaverSelection fallback)
{
    if (std::strcmp(text, "clock") == 0)
    {
        return ScreenSaverSelection::Clock;
    }
    if (std::strcmp(text, "starfield") == 0)
    {
        return ScreenSaverSelection::Starfield;
    }
    if (std::strcmp(text, "matrix") == 0)
    {
        return ScreenSaverSelection::Matrix;
    }
    if (std::strcmp(text, "radar") == 0)
    {
        return ScreenSaverSelection::Radar;
    }
    if (std::strcmp(text, "rain") == 0)
    {
        return ScreenSaverSelection::Rain;
    }
    if (std::strcmp(text, "worms") == 0)
    {
        return ScreenSaverSelection::Worms;
    }
    if (std::strcmp(text, "random") == 0)
    {
        return ScreenSaverSelection::Random;
    }
    if (std::strcmp(text, "life") == 0)
    {
        return ScreenSaverSelection::Life;
    }
    return fallback;
}

/// @brief Updates settings from a POST body and returns a user-facing message.
// The form fields are intentionally processed in page order so validation
// errors map directly back to the UI a user just submitted.
/// @brief Milliseconds since boot, for sessions and the login lockout.
uint64_t now_ms()
{
    return time_us_64() / 1000U;
}

/// @brief SHA-256 of the salt followed by the PIN.
/// @details A salted hash keeps the PIN itself out of flash. It is no defence
/// against guessing a short PIN offline from a flash dump; the login lockout
/// covers guessing over the network, and the flash is only reachable by
/// opening the unit.
void hash_pin(const std::array<uint8_t, kWebPinSaltBytes>& salt, std::string_view pin,
              std::array<uint8_t, kWebPinHashBytes>& out)
{
    std::array<uint8_t, kWebPinSaltBytes + web_auth::kMaxPinLength> input = {};
    std::memcpy(input.data(), salt.data(), salt.size());
    std::memcpy(input.data() + salt.size(), pin.data(), pin.size());
    (void)mbedtls_sha256(input.data(), salt.size() + pin.size(), out.data(), 0);
    input.fill(0U);
}

/// @brief True when the PIN matches the stored hash.
bool pin_matches(const RuntimeConfig& cfg, std::string_view pin)
{
    if (!cfg.web_pin_set || pin.size() > web_auth::kMaxPinLength)
    {
        return false;
    }
    std::array<uint8_t, kWebPinHashBytes> hash = {};
    hash_pin(cfg.web_pin_salt, pin, hash);
    return web_auth::constant_time_equal(hash.data(), cfg.web_pin_hash.data(), hash.size());
}

/// @brief Fills a buffer from the RP2350's random number generator.
template <size_t N> void fill_random(std::array<uint8_t, N>& out)
{
    for (size_t i = 0U; i < N; i += sizeof(uint64_t))
    {
        const uint64_t word = get_rand_64();
        std::memcpy(out.data() + i, &word, std::min(sizeof(word), N - i));
    }
}

/// @brief Applies the config form's PIN fields to `cfg` (#158).
/// @return an error message, or nullptr when there is nothing to do or the
/// change is accepted.
/// @details Setting, changing or removing a PIN that is already set needs the
/// current PIN as well as the session, so a browser left logged in cannot
/// lock its owner out. A changed PIN ends every session.
const char* apply_pin_change(const char* body, RuntimeConfig& cfg)
{
    static char new_pin[web_auth::kMaxPinLength + 2U] = {};
    static char current_pin[web_auth::kMaxPinLength + 2U] = {};
    new_pin[0] = '\0';
    current_pin[0] = '\0';
    (void)get_form_value(body, "web_pin_new", new_pin, sizeof(new_pin));
    (void)get_form_value(body, "web_pin_current", current_pin, sizeof(current_pin));
    const bool remove = form_has_key(body, "web_pin_remove");
    if (new_pin[0] == '\0' && !remove)
    {
        return nullptr;
    }

    if (cfg.web_pin_set)
    {
        if (g_login_lockout.locked(now_ms()))
        {
            return "Configuration not saved: too many wrong PINs; wait a minute.";
        }
        if (!pin_matches(cfg, current_pin))
        {
            g_login_lockout.record_failure(now_ms());
            return "Configuration not saved: the current PIN is wrong.";
        }
        g_login_lockout.record_success();
    }

    if (remove)
    {
        cfg.web_pin_set = false;
        cfg.web_pin_salt.fill(0U);
        cfg.web_pin_hash.fill(0U);
    }
    else
    {
        if (!web_auth::pin_is_acceptable(new_pin))
        {
            return "Configuration not saved: the PIN must be 4-32 characters.";
        }
        fill_random(cfg.web_pin_salt);
        hash_pin(cfg.web_pin_salt, new_pin, cfg.web_pin_hash);
        cfg.web_pin_set = true;
    }
    g_sessions.clear();
    std::memset(new_pin, 0, sizeof(new_pin));
    std::memset(current_pin, 0, sizeof(current_pin));
    return nullptr;
}

/// @brief Checks one posted text field and stores it in `saved`.
/// @details A value that matches what is already saved is kept without
/// checking it: settings from older firmware can be longer than today's
/// limit (a 31-character device name against NetBIOS's 15), and the form
/// posts every field, so checking it would refuse every save until that
/// field was edited.
/// @return nullptr once stored, otherwise the reason it was refused.
template <size_t N>
const char* take_text_field(config_fields::Field field, const char* posted,
                            std::array<char, N>& saved, char* error, size_t error_size)
{
    if (std::strncmp(posted, saved.data(), N) != 0 &&
        !config_fields::validate(field, posted, error, error_size))
    {
        std::printf("Web config save rejected: %s\n", error);
        return error;
    }
    copy_text(saved, posted);
    return nullptr;
}

const char* handle_config_post(const char* body)
{
    std::printf("Web config POST received: %u bytes\n", body != nullptr ? std::strlen(body) : 0U);

    if (!form_has_key(body, "config_form_marker") || !form_has_key(body, "ha_enabled_present") ||
        !form_has_key(body, "mqtt_enabled_present") ||
        !form_has_key(body, "shares_feed_enabled_present"))
    {
        std::printf("Web config save rejected: incomplete form payload; reload required\n");
        return "Configuration not saved: configuration page was incomplete. Reload and try again.";
    }

    // These are static because the core-0 stack has no room for them (#164)
    // and the web server handles one request at a time.
    static RuntimeConfig cfg = {};
    cfg = config_manager::settings();
    // Sized one past the widest field (the HA token) so an over-long value is
    // still long enough after truncation to fail config_fields::validate rather
    // than being silently cut.
    static char value[kHomeAssistantTokenCapacity + 1U] = {};
    value[0] = '\0';
    static char validation_error[160] = {};
    validation_error[0] = '\0';

    if (get_form_value(body, "device_name", value, sizeof(value)))
    {
        if (const char* error =
                take_text_field(config_fields::Field::DeviceName, value, cfg.device_name,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "device_label", value, sizeof(value)))
    {
        if (const char* error =
                take_text_field(config_fields::Field::DeviceLabel, value, cfg.device_label,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "location", value, sizeof(value)))
    {
        if (const char* error = take_text_field(config_fields::Field::Location, value, cfg.location,
                                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "room", value, sizeof(value)))
    {
        if (const char* error = take_text_field(config_fields::Field::Room, value, cfg.room,
                                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }

    if (get_form_value(body, "wifi_ssid", value, sizeof(value)))
    {
        if (const char* error =
                take_text_field(config_fields::Field::WifiSsid, value, cfg.wifi_ssid,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "wifi_password", value, sizeof(value)) && value[0] != '\0')
    {
        if (const char* error =
                take_text_field(config_fields::Field::WifiPassword, value, cfg.wifi_password,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }

    cfg.home_assistant_enabled = form_has_key(body, "ha_enabled");
    if (get_form_value(body, "ha_host", value, sizeof(value)))
    {
        if (const char* error = take_text_field(config_fields::Field::HomeAssistantHost, value,
                                                cfg.home_assistant_host, validation_error,
                                                sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "ha_port", value, sizeof(value)))
    {
        uint16_t port = 0;
        if (!parse_port_field(value, &port))
        {
            std::printf("Web config save rejected: invalid Home Assistant port '%s'\n", value);
            return "Configuration not saved: Home Assistant port must be 1-65535.";
        }
        cfg.home_assistant_port = port;
    }
    if (get_form_value(body, "ha_token", value, sizeof(value)) && value[0] != '\0')
    {
        if (const char* error = take_text_field(config_fields::Field::HomeAssistantToken, value,
                                                cfg.home_assistant_token, validation_error,
                                                sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "ha_entity", value, sizeof(value)))
    {
        if (const char* error = take_text_field(config_fields::Field::TrackedEntity, value,
                                                cfg.home_assistant_entity_id, validation_error,
                                                sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "ha_self", value, sizeof(value)))
    {
        if (const char* error = take_text_field(config_fields::Field::SelfEntity, value,
                                                cfg.home_assistant_self_entity_id, validation_error,
                                                sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "ha_cert_pin", value, sizeof(value)))
    {
        // Blank removes the pin (and with it https:// to HA); anything else
        // must be a whole SHA-256 fingerprint (#17).
        if (value[0] == '\0')
        {
            cfg.home_assistant_cert_pinned = false;
            cfg.home_assistant_cert_sha256 = {};
        }
        else if (const std::optional<cert_pin::Fingerprint> pin = cert_pin::parse(value))
        {
            cfg.home_assistant_cert_pinned = true;
            cfg.home_assistant_cert_sha256 = *pin;
        }
        else
        {
            std::printf("Web config save rejected: HA certificate fingerprint not understood\n");
            return "Configuration not saved: the HA certificate SHA-256 must be 64 hex digits, "
                   "with or without colons.";
        }
    }
    if (get_form_value(body, "weather_coordinates", value, sizeof(value)))
    {
        // Any common form is accepted, but stored one way so every reader
        // agrees (#87). Blank clears the location.
        const std::optional<geo_coordinates::GeoPoint> point = geo_coordinates::parse(value);
        if (value[0] != '\0' && !point)
        {
            std::snprintf(validation_error, sizeof(validation_error),
                          "Configuration not saved: Location coordinates were not understood. "
                          "Use a form such as N50 13.80 W002 23.40 or 50.23, -2.39.");
            std::printf("Web config save rejected: %s\n", validation_error);
            return validation_error;
        }
        if (!point)
        {
            copy_text(cfg.weather_coordinates, "");
        }
        else
        {
            char stored[sizeof(cfg.weather_coordinates)] = {};
            (void)geo_coordinates::format_decimal(*point, stored, sizeof(stored));
            copy_text(cfg.weather_coordinates, stored);
        }
    }
    if (get_form_value(body, "weather_source", value, sizeof(value)))
    {
        cfg.weather_source = parse_weather_source(value, cfg.weather_source);
    }

    cfg.mqtt_enabled = form_has_key(body, "mqtt_enabled");
    if (get_form_value(body, "mqtt_host", value, sizeof(value)))
    {
        if (const char* error =
                take_text_field(config_fields::Field::MqttHost, value, cfg.mqtt_host,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "mqtt_port", value, sizeof(value)))
    {
        uint16_t port = 0;
        if (!parse_port_field(value, &port))
        {
            std::printf("Web config save rejected: invalid MQTT port '%s'\n", value);
            return "Configuration not saved: MQTT port must be 1-65535.";
        }
        cfg.mqtt_port = port;
    }
    if (get_form_value(body, "mqtt_username", value, sizeof(value)))
    {
        if (const char* error =
                take_text_field(config_fields::Field::MqttUsername, value, cfg.mqtt_username,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "mqtt_password", value, sizeof(value)) && value[0] != '\0')
    {
        if (const char* error =
                take_text_field(config_fields::Field::MqttPassword, value, cfg.mqtt_password,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "mqtt_prefix", value, sizeof(value)))
    {
        if (const char* error = take_text_field(config_fields::Field::MqttDiscoveryPrefix, value,
                                                cfg.mqtt_discovery_prefix, validation_error,
                                                sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "mqtt_topic", value, sizeof(value)))
    {
        if (const char* error =
                take_text_field(config_fields::Field::MqttBaseTopic, value, cfg.mqtt_base_topic,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }
    if (get_form_value(body, "ha_keys", value, sizeof(value)))
    {
        std::string_view bad_item;
        const std::optional<uint64_t> mask =
            ha_keys::parse_list(value, input::button_name, &bad_item);
        if (!mask.has_value())
        {
            std::snprintf(validation_error, sizeof(validation_error),
                          "Configuration not saved: '%.*s' is not a key legend.",
                          static_cast<int>(std::min<size_t>(bad_item.size(), 40U)),
                          bad_item.data());
            std::printf("Web config save rejected: %s\n", validation_error);
            return validation_error;
        }
        cfg.ha_key_mask = *mask;
    }

    for (size_t i = 0; i < kMaxWatchedShares; ++i)
    {
        char field_name[24] = {};
        std::snprintf(field_name, sizeof(field_name), "share%u_symbol",
                     static_cast<unsigned>(i + 1));
        if (get_form_value(body, field_name, value, sizeof(value)))
        {
            if (const char* error = take_text_field(config_fields::Field::ShareSymbol, value,
                                                    cfg.watched_shares[i].symbol, validation_error,
                                                    sizeof(validation_error)))
            {
                return error;
            }
        }

        std::snprintf(field_name, sizeof(field_name), "share%u_name", static_cast<unsigned>(i + 1));
        if (get_form_value(body, field_name, value, sizeof(value)))
        {
            if (const char* error = take_text_field(config_fields::Field::ShareName, value,
                                                    cfg.watched_shares[i].display_name,
                                                    validation_error, sizeof(validation_error)))
            {
                return error;
            }
        }
    }
    cfg.watched_share_count = static_cast<uint8_t>(kMaxWatchedShares);

    cfg.shares_feed_enabled = form_has_key(body, "shares_feed_enabled");
    if (get_form_value(body, "shares_feed_token", value, sizeof(value)) && value[0] != '\0')
    {
        if (const char* error =
                take_text_field(config_fields::Field::SharesFeedToken, value, cfg.shares_feed_token,
                                validation_error, sizeof(validation_error)))
        {
            return error;
        }
    }

    // A thermometer reading, when given, sets the offset from the sensor's
    // current reading and wins over a typed offset.
    if (get_form_value(body, "env_reference", value, sizeof(value)) && value[0] != '\0')
    {
        int16_t reference = 0;
        if (!environment_calibration::parse_reference_temperature(value, &reference))
        {
            std::printf("Web config save rejected: invalid thermometer reading '%s'\n", value);
            return "Configuration not saved: thermometer reading must be -30.0 to 50.0 degrees, "
                   "with at most one decimal place.";
        }
        const environment_sensor_manager::EnvironmentSensorStatus& sensor =
            environment_sensor_manager::status();
        if (!sensor.enabled || !sensor.bme_reading_valid)
        {
            return "Configuration not saved: the sensor has no reading to compare the "
                   "thermometer with yet.";
        }
        const std::optional<int16_t> offset = environment_calibration::offset_from_reference(
            reference, sensor.bme_raw_temperature_centi_celsius);
        if (!offset)
        {
            return "Configuration not saved: the thermometer and sensor differ by more than "
                   "10 degrees; check the reading.";
        }
        cfg.environment_temperature_offset_deci_celsius = *offset;
    }
    else if (get_form_value(body, "env_temp_offset", value, sizeof(value)))
    {
        if (!environment_calibration::parse_temperature_offset(
                value, &cfg.environment_temperature_offset_deci_celsius))
        {
            std::printf("Web config save rejected: invalid temperature offset '%s'\n", value);
            return "Configuration not saved: temperature offset must be -10.0 to 10.0 degrees, "
                   "with at most one decimal place.";
        }
    }
    if (get_form_value(body, "env_height", value, sizeof(value)))
    {
        if (!environment_calibration::parse_height(value, &cfg.environment_height_m))
        {
            std::printf("Web config save rejected: invalid height '%s'\n", value);
            return "Configuration not saved: height must be -100 to 3000 metres.";
        }
    }
    if (get_form_value(body, "time_zone", value, sizeof(value)))
    {
        cfg.time_zone = parse_time_zone(value, cfg.time_zone);
    }
    if (get_form_value(body, "screen_saver", value, sizeof(value)))
    {
        cfg.screen_saver = parse_screen_saver(value, cfg.screen_saver);
    }
    if (get_form_value(body, "screen_timeout", value, sizeof(value)))
    {
        uint16_t timeout_minutes = 0;
        if (!parse_u16_field(value, 0, 120, &timeout_minutes))
        {
            std::printf("Web config save rejected: invalid screen timeout '%s'\n", value);
            return "Configuration not saved: screen-saver timeout must be 0-120 minutes.";
        }
        cfg.screen_saver_timeout_minutes = timeout_minutes;
    }
    if (get_form_value(body, "tap_threshold", value, sizeof(value)) &&
        !tap_to_wake::parse(value, &cfg.tap_threshold_milli_g))
    {
        std::printf("Web config save rejected: invalid tap threshold '%s'\n", value);
        return "Configuration not saved: tap to wake threshold must be 0 (off) or 0.02 to 1.00 g, "
               "with at most two decimal places.";
    }
    // Fonts (#123): 0 keeps a style's default, 1-4 pick a face. Anything
    // else leaves the saved choice alone.
    for (size_t style = 0U; style < kFontChoiceCount; ++style)
    {
        char field[12] = {};
        std::snprintf(field, sizeof(field), "font_%u", static_cast<unsigned>(style));
        uint16_t choice = 0U;
        if (get_form_value(body, field, value, sizeof(value)) &&
            parse_u16_field(value, 0, kMaxFontChoice, &choice))
        {
            cfg.font_choices[style] = static_cast<uint8_t>(choice);
        }
    }

    const char* pin_error = apply_pin_change(body, cfg);
    if (pin_error != nullptr)
    {
        std::printf("Web config save rejected: %s\n", pin_error);
        return pin_error;
    }

    if (!config_manager::save(cfg, config_manager::ChangeSource::Web, g_peer_address))
    {
        std::printf("Web config save failed: flash write failed\n");
        return "Configuration not saved: flash write failed.";
    }

    console_controller::apply_runtime_config(config_manager::settings());
    console_controller::request_redraw();
    std::printf("Web config save complete: device='%s' label='%s'\n",
                config_manager::settings().device_name.data(),
                config_manager::settings().device_label.data());
    return "Configuration saved. Display settings and local web-access policy apply now; Wi-Fi and "
           "integration transport changes take effect after reboot.";
}

/// @brief Handles one posted virtual keypad event from the preview harness.
bool handle_button_post(const char* body, char* message, size_t message_size)
{
    if (message == nullptr || message_size == 0)
    {
        return false;
    }

    message[0] = '\0';
    char id_text[24] = {};
    if (!get_form_value(body, "id", id_text, sizeof(id_text)))
    {
        std::snprintf(message, message_size, "Missing button id.");
        return false;
    }

    ButtonId id = ButtonId::LeftTop;
    if (!parse_web_button_id(id_text, &id))
    {
        std::snprintf(message, message_size, "Unknown button id '%s'.", id_text);
        return false;
    }

    ButtonEventType type = ButtonEventType::Pressed;
    char type_text[24] = {};
    if (get_form_value(body, "type", type_text, sizeof(type_text)) &&
        !parse_button_event_type(type_text, &type))
    {
        std::snprintf(message, message_size, "Unknown button type '%s'.", type_text);
        return false;
    }

    // The preview runs on this page's own server, so turning REMOTE CONFIG off
    // from it would cut the preview off mid-click with no way back from the
    // browser. That key works only on the panel itself; HA's Web config
    // control can also turn the page on again.
    const auto key_index = static_cast<size_t>(id);
    if (type == ButtonEventType::Pressed && key_index < static_cast<size_t>(SoftKeyId::Count) &&
        console_controller::state().softkeys[key_index].route == SoftKeyRoute::ToggleRemoteConfig &&
        config_manager::settings().remote_config_enabled)
    {
        std::snprintf(message, message_size,
                      "REMOTE CONFIG can only be turned off on the panel itself.");
        return true;
    }

    const ButtonEvent event = {id, type};
    input::handle_button_event(event);
    if (type == ButtonEventType::Pressed)
    {
        console_controller::request_user_activity();
    }

    const bool changed = console_controller::handle_button_event(event);
    if (changed)
    {
        console_controller::request_redraw();
    }

    std::snprintf(message, message_size, "%s %s (%s).", changed ? "Accepted" : "Ignored",
                  input::button_name(id),
                  type == ButtonEventType::Pressed ? "pressed" : "released");
    return true;
}

/// @brief Handles one preview-only lamp control action posted from the web harness.
bool handle_panel_action_post(const char* body, char* message, size_t message_size)
{
    if (message == nullptr || message_size == 0)
    {
        return false;
    }

    message[0] = '\0';
    char action_text[32] = {};
    if (!get_form_value(body, "action", action_text, sizeof(action_text)))
    {
        std::snprintf(message, message_size, "Missing panel action.");
        return false;
    }

    if (std::strcmp(action_text, "open_alerts") == 0)
    {
        console_controller::request_user_activity();
        const bool changed = console_controller::open_alert_page();
        if (changed)
        {
            console_controller::request_redraw();
        }
        std::snprintf(message, message_size, "Opened alert page.");
        return true;
    }

    if (std::strcmp(action_text, "cycle_test") == 0)
    {
        console_controller::request_user_activity();
        (void)console_controller::cycle_test_lamp_preview();
        console_controller::request_redraw();
        std::snprintf(message, message_size, "Preview TEST lamp cycled.");
        return true;
    }

    std::snprintf(message, message_size, "Unknown panel action '%s'.", action_text);
    return false;
}

/// @brief Returns a short, stable page-name token for automated test scripts.
/// @details Deliberately separate from screens.cpp's human-facing page
/// titles -- this only needs to distinguish the handful of pages a test
/// script might assert against, not read well on the physical display.
const char* debug_active_page_token(MenuPage page)
{
    switch (page)
    {
    case MenuPage::Pinter:
        return "Pinter";
    case MenuPage::PinterSelectBrew:
        return "PinterSelectBrew";
    case MenuPage::PinterStartTiming:
        return "PinterStartTiming";
    case MenuPage::PinterStage:
        return "PinterStage";
    default:
        return "Other";
    }
}

/// @brief Writes one plain-text panel state snapshot for web preview polling.
/// @details Also carries a few Pinter pending-timing fields purely so
/// automated click/latency test scripts can assert the resulting state
/// matches the number of clicks sent, rather than only measuring response
/// time -- see tools/button_stress_test.py.
void build_panel_state_text(char* message, size_t message_size)
{
    if (message == nullptr || message_size == 0)
    {
        return;
    }

    const ConsoleState& state = console_controller::state();
    const LampMode alert_mode = state.lamps[kAlertLampIndex];
    const LampMode test_mode = state.lamps[kTestLampIndex];
    std::snprintf(message, message_size,
                  "alert=%s\ntest=%s\npage=%s\nbrew_days=%u\ncond_days=%u\ncrash_days=%u\n",
                  lamp_mode_text_token(alert_mode), lamp_mode_text_token(test_mode),
                  debug_active_page_token(state.active_page),
                  static_cast<unsigned>(state.pinter_pending_brewing_days),
                  static_cast<unsigned>(state.pinter_pending_conditioning_days),
                  static_cast<unsigned>(state.pinter_pending_cold_crash_days));
}

/// @brief Starts sending prepared response bytes for this session.
void send_response_with_length(WebSession* session, tcp_pcb* pcb, const char* response,
                               size_t response_len, bool low_priority_response)
{
    if (session == nullptr || pcb == nullptr || response == nullptr)
    {
        return;
    }

    // Issue #104: g_response (kResponseCapacity, 24KB) has no documented
    // sizing rationale and serves several different response shapes (HTML
    // pages, PBM/raw framebuffer dumps). Unlike the fetch buffers in
    // home_assistant_manager/share_price_manager, this
    // content is entirely locally generated, so a real high-water mark here
    // is a much more direct answer to "is 24KB enough" than guessing.
    g_response_peak_len = std::max(g_response_peak_len, response_len);
    PERIODIC_LOG("web_config_server: response sent, len=%u peak=%u of %uB\n",
                 static_cast<unsigned>(response_len), static_cast<unsigned>(g_response_peak_len),
                 static_cast<unsigned>(sizeof(g_response)));

    session->response_len = response_len;
    session->response_sent = 0;
    session->close_pending = false;
    session->low_priority_response = low_priority_response;
    tcp_sent(pcb, on_sent);
    (void)send_pending_response(session, pcb);
}

/// @brief Starts sending prepared high-priority response bytes for this session.
void send_response_with_length(WebSession* session, tcp_pcb* pcb, const char* response,
                               size_t response_len)
{
    send_response_with_length(session, pcb, response, response_len, false);
}

/// @brief Starts sending a null-terminated text response.
void send_response(WebSession* session, tcp_pcb* pcb, const char* response)
{
    send_response_with_length(session, pcb, response, std::strlen(response));
}

/// @brief The request line and headers, without the body.
std::string_view request_headers(const char* request)
{
    const char* end = std::strstr(request, "\r\n\r\n");
    return end != nullptr ? std::string_view(request, static_cast<size_t>(end - request))
                          : std::string_view(request);
}

/// @brief Builds the PIN login page, with an optional message.
void build_login_page(const char* message)
{
    static char escaped[160] = {};
    html_escape(message, escaped, sizeof(escaped));
    std::snprintf(
        g_response, sizeof(g_response),
        "%s<!doctype html><html><head><meta name=\"viewport\" content=\"width=device-width,"
        "initial-scale=1\"><title>Merlin CCU Login</title><style>:root{color-scheme:dark}"
        "body{margin:0;background:#08110f;font:15px/1.45 'Segoe UI',Tahoma,sans-serif;color:"
        "#eefbf3}.wrap{max-width:360px;margin:12vh auto;padding:0 16px}h1{font-size:24px;"
        "letter-spacing:.04em}label{display:block;color:#8eb5a7;font-size:12px;text-transform:"
        "uppercase;letter-spacing:.08em;margin:11px 0 5px}input{width:100%%;box-sizing:"
        "border-box;border:1px solid #315348;background:#0a1411;color:#eefbf3;border-radius:"
        "10px;padding:10px 11px;font:inherit}button{margin-top:14px;border:0;border-radius:999px;"
        "background:#b7ff57;color:#09110d;font-weight:800;padding:12px 20px}.msg{color:#ff6b6b;"
        "font-weight:700}</style></head><body><main class=\"wrap\"><h1>%s</h1>"
        "<p class=\"msg\">%s</p><form method=\"post\" action=\"/login\"><label>Web PIN</label>"
        "<input name=\"pin\" type=\"password\" autocomplete=\"current-password\" autofocus "
        "maxlength=\"%u\"><button>Log in</button></form></main></body></html>",
        kHttpOkHeader, config_manager::device_name(), escaped,
        static_cast<unsigned>(web_auth::kMaxPinLength));
}

/// @brief Sends a 303 redirect, optionally setting the session cookie.
void send_redirect(WebSession* session, tcp_pcb* pcb, const char* location,
                   const char* cookie_header)
{
    std::snprintf(g_response, sizeof(g_response),
                  "HTTP/1.1 303 See Other\r\nLocation: %s\r\n%sCache-Control: no-store\r\n"
                  "Content-Length: 0\r\nConnection: close\r\n\r\n",
                  location, cookie_header != nullptr ? cookie_header : "");
    send_response(session, pcb, g_response);
}

/// @brief Applies the web PIN (#158): serves /login and /logout, and turns
/// away requests without a live session while a PIN is set.
/// @return true when this replied to the request.
bool handle_login_routes(WebSession* session, tcp_pcb* pcb, const char* request)
{
    const RuntimeConfig& cfg = config_manager::settings();
    const std::string_view headers = request_headers(request);
    const std::string_view cookie = web_auth::find_cookie(headers, web_auth::kSessionCookie);
    const bool is_login = matches_get_path(request, "/login") ||
                          matches_post_path(request, "/login");
    const bool is_logout = matches_get_path(request, "/logout") ||
                           matches_post_path(request, "/logout");

    if (!cfg.web_pin_set)
    {
        if (is_login || is_logout)
        {
            send_redirect(session, pcb, "/", nullptr);
            return true;
        }
        return false;
    }

    if (is_logout)
    {
        g_sessions.remove(cookie);
        send_redirect(session, pcb, "/login",
                      "Set-Cookie: merlin_session=; Path=/; Max-Age=0; HttpOnly; "
                      "SameSite=Strict\r\n");
        return true;
    }

    if (matches_post_path(request, "/login"))
    {
        const uint64_t now = now_ms();
        if (g_login_lockout.locked(now))
        {
            char text[80] = {};
            std::snprintf(text, sizeof(text), "Too many wrong PINs. Try again in %lu s.",
                          static_cast<unsigned long>(g_login_lockout.seconds_left(now)));
            build_login_page(text);
            send_response(session, pcb, g_response);
            return true;
        }
        static char pin[web_auth::kMaxPinLength + 2U] = {};
        pin[0] = '\0';
        const char* body = std::strstr(request, "\r\n\r\n");
        (void)get_form_value(body != nullptr ? body + 4 : "", "pin", pin, sizeof(pin));
        const bool ok = pin_matches(cfg, pin);
        std::memset(pin, 0, sizeof(pin));
        if (!ok)
        {
            g_login_lockout.record_failure(now);
            std::printf("Web login refused from %s\n", g_peer_address);
            build_login_page("Wrong PIN.");
            send_response(session, pcb, g_response);
            return true;
        }

        g_login_lockout.record_success();
        std::array<uint8_t, web_auth::kTokenBytes> bytes = {};
        fill_random(bytes);
        const web_auth::Token token = web_auth::token_from_bytes(bytes);
        g_sessions.add(token, now);
        char cookie_header[160] = {};
        std::snprintf(cookie_header, sizeof(cookie_header),
                      "Set-Cookie: %.*s=%.*s; Path=/; Max-Age=%lu; HttpOnly; SameSite=Strict\r\n",
                      static_cast<int>(web_auth::kSessionCookie.size()),
                      web_auth::kSessionCookie.data(), static_cast<int>(token.size()),
                      token.data(),
                      static_cast<unsigned long>(web_auth::kSessionLifetimeMs / 1000U));
        std::printf("Web login from %s\n", g_peer_address);
        send_redirect(session, pcb, "/", cookie_header);
        return true;
    }

    if (is_login)
    {
        build_login_page("");
        send_response(session, pcb, g_response);
        return true;
    }

    if (web_auth::is_public_request(request) || g_sessions.valid(cookie, now_ms()))
    {
        return false;
    }

    // Pages send the browser to the login form; API calls get a plain 401 so
    // scripts and the preview's fetches fail clearly.
    if (std::strncmp(request, "GET /api/", 9) == 0 || std::strncmp(request, "POST ", 5) == 0)
    {
        std::snprintf(g_response, sizeof(g_response),
                      "HTTP/1.1 401 Unauthorized\r\nContent-Type: text/plain; charset=utf-8\r\n"
                      "Connection: close\r\n\r\nLog in at /login first.\n");
        send_response(session, pcb, g_response);
        return true;
    }
    send_redirect(session, pcb, "/login", nullptr);
    return true;
}

/// @brief Handles a complete HTTP request from the local config page.
void handle_request(WebSession* session, tcp_pcb* pcb, const char* request)
{
    std::snprintf(g_peer_address, sizeof(g_peer_address), "%s", ipaddr_ntoa(&pcb->remote_ip));
    if (handle_login_routes(session, pcb, request))
    {
        return;
    }

    const char* message = "";
    if (matches_post_path(request, "/api/button"))
    {
        const char* body = std::strstr(request, "\r\n\r\n");
        char button_message[96] = {};
        const bool ok = handle_button_post(body != nullptr ? body + 4 : "", button_message,
                                           sizeof(button_message));
        std::snprintf(g_response, sizeof(g_response), "%s%s\n",
                      ok ? kHttpTextHeader : kHttpBadRequestHeader, button_message);
        send_response(session, pcb, g_response);
        return;
    }
    if (matches_post_path(request, "/api/panel-state"))
    {
        const char* body = std::strstr(request, "\r\n\r\n");
        char panel_message[96] = {};
        const bool ok = handle_panel_action_post(body != nullptr ? body + 4 : "", panel_message,
                                                 sizeof(panel_message));
        std::snprintf(g_response, sizeof(g_response), "%s%s\n",
                      ok ? kHttpTextHeader : kHttpBadRequestHeader, panel_message);
        send_response(session, pcb, g_response);
        return;
    }
    if (std::strncmp(request, "POST /config ", 13) == 0)
    {
        const char* body = std::strstr(request, "\r\n\r\n");
        message = handle_config_post(body != nullptr ? body + 4 : "");
    }
    else if (std::strncmp(request, "GET /ping ", 10) == 0)
    {
        std::snprintf(g_response, sizeof(g_response),
                      "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n"
                      "Connection: close\r\n\r\nMerlinCCU OK\n");
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/api/panel-state"))
    {
        char panel_state[128] = {};
        build_panel_state_text(panel_state, sizeof(panel_state));
        std::snprintf(g_response, sizeof(g_response), "%s%s", kHttpTextHeader, panel_state);
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/preview"))
    {
        (void)build_preview_page();
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/pinter"))
    {
        (void)build_pinter_activity_page();
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/api/firmware"))
    {
        // Plain key=value lines for tools/ota_update.py, tools/soak_monitor.py
        // and other scripts. The health lines (#155) are numbers and slugs
        // so a soak log can be charted without parsing display text.
        const FirmwareStatus firmware = ota_manager::status();
        const ConsoleState& console = console_controller::state();
        // The unit's MQTT name (its MAC), which HA's Controls setup (#152)
        // lists each unit's entities under; "-" until MQTT has started.
        constexpr std::string_view kDevicePrefix = "merlinccu_";
        const std::string_view device_id(console.mqtt_status.device_id.data());
        const char* mqtt_unit = device_id.substr(0, kDevicePrefix.size()) == kDevicePrefix
                                    ? console.mqtt_status.device_id.data() + kDevicePrefix.size()
                                    : "-";
        // The other units this one sees, online of known (#210).
        unsigned units_online = 0U;
        for (size_t i = 0U; i < console.unit_fleet.count; ++i)
        {
            units_online += console.unit_fleet.peers[i].online ? 1U : 0U;
        }
        // board= lets tools/ota_update.py pick the matching image (#210);
        // unit= and mac= identify the panel for the house network's records.
        std::snprintf(
            g_response, sizeof(g_response),
            "%sunit=%s\nmac=%s\nversion=%s\nboard=%s\nslot=%s\nstate=%s\nreset=%s\nuptime_min=%lu\n"
            "wifi_connected=%d\nmqtt_connected=%d\nha_connected=%d\nstack_free=%lu\n"
            "heap_arena=%lu\nalerts=%u\nmqtt_unit=%s\nunits=%u/%u\n"
            // Why MQTT is down: the state, the last lwIP err_t or MQTT
            // connection status, and failed sessions in a row.
            "mqtt_state=%s\nmqtt_error=%d\nmqtt_failures=%lu\n"
            // Peaks since boot, for sizing lwIP's pools (lwipopts.h) and the
            // response buffers: peak/size in bytes, or in pool entries.
            "lwip_mem_peak=%u/%u\npbuf_pool_peak=%u/%u\ntcp_seg_peak=%u/%u\n"
            "ha_response_peak=%u\nshare_response_peak=%u\nweb_response_peak=%u\n",
            kHttpTextHeader, unit_name(console),
            console.wifi_status.mac_address[0] != '\0' ? console.wifi_status.mac_address.data()
                                                       : "-",
            firmware.version.data(), kFirmwareBoard, slot_name(firmware.slot),
            ota_manager::state_name(), reset_reason::slug(console.boot_status.reset_reason),
            static_cast<unsigned long>(console.boot_status.uptime_minutes),
            console.wifi_status.state == WifiConnectionState::Connected ? 1 : 0,
            console.mqtt_status.state == MqttConnectionState::Connected ? 1 : 0,
            console.home_assistant_status.state == HomeAssistantConnectionState::Connected ? 1 : 0,
            static_cast<unsigned long>(console.stack_status.free_bytes),
            static_cast<unsigned long>(console.heap_status.arena_bytes),
            static_cast<unsigned>(console.alert_count), mqtt_unit, units_online,
            static_cast<unsigned>(console.unit_fleet.count),
            mqtt_manager::state_slug(console.mqtt_status.state), console.mqtt_status.last_error,
            static_cast<unsigned long>(mqtt_manager::reconnect_failures()),
            static_cast<unsigned>(lwip_stats.mem.max), static_cast<unsigned>(lwip_stats.mem.avail),
            static_cast<unsigned>(lwip_stats.memp[MEMP_PBUF_POOL]->max),
            static_cast<unsigned>(lwip_stats.memp[MEMP_PBUF_POOL]->avail),
            static_cast<unsigned>(lwip_stats.memp[MEMP_TCP_SEG]->max),
            static_cast<unsigned>(lwip_stats.memp[MEMP_TCP_SEG]->avail),
            static_cast<unsigned>(home_assistant_manager::response_peak_bytes()),
            static_cast<unsigned>(share_price_manager::response_peak_bytes()),
            static_cast<unsigned>(g_response_peak_len));
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/api/status.json"))
    {
        build_status_json();
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/firmware"))
    {
        (void)build_firmware_page();
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/api/alerts"))
    {
        build_alerts_api();
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/alerts"))
    {
        (void)build_alerts_page();
        send_response(session, pcb, g_response);
        return;
    }
    else if (matches_get_path(request, "/api/framebuffer.pbm"))
    {
        const size_t response_len = build_framebuffer_pbm_response();
        if (response_len == 0)
        {
            std::snprintf(g_response, sizeof(g_response),
                          "%sFramebuffer PBM response buffer exhausted\n", kHttpBadRequestHeader);
            send_response(session, pcb, g_response);
            return;
        }

        send_response_with_length(session, pcb, g_response, response_len, true);
        return;
    }
    else if (matches_get_path(request, "/api/framebuffer.png"))
    {
        const size_t response_len = build_framebuffer_png_response();
        if (response_len == 0)
        {
            std::snprintf(g_response, sizeof(g_response),
                          "%sFramebuffer PNG response buffer exhausted\n", kHttpBadRequestHeader);
            send_response(session, pcb, g_response);
            return;
        }

        send_response_with_length(session, pcb, g_response, response_len, true);
        return;
    }
    else if (matches_get_path(request, "/api/framebuffer.rle"))
    {
        const size_t response_len = build_framebuffer_rle_response();
        if (response_len == 0)
        {
            std::snprintf(g_response, sizeof(g_response),
                          "%sFramebuffer RLE preview response buffer exhausted\n",
                          kHttpBadRequestHeader);
            send_response(session, pcb, g_response);
            return;
        }

        send_response_with_length(session, pcb, g_response, response_len, true);
        return;
    }
    else if (matches_get_path(request, "/api/framebuffer"))
    {
        const size_t response_len = build_framebuffer_response();
        if (response_len == 0)
        {
            std::snprintf(g_response, sizeof(g_response),
                          "%sFramebuffer preview response buffer exhausted\n",
                          kHttpBadRequestHeader);
            send_response(session, pcb, g_response);
            return;
        }

        send_response_with_length(session, pcb, g_response, response_len, true);
        return;
    }
    else if (std::strncmp(request, "GET / ", 6) != 0 &&
             std::strncmp(request, "GET /config ", 12) != 0)
    {
        std::snprintf(g_response, sizeof(g_response), "%sUnknown MerlinCCU configuration path\n",
                      kHttpBadRequestHeader);
        send_response(session, pcb, g_response);
        return;
    }

    build_config_page(message);
    send_response(session, pcb, g_response);
}

/// @brief Returns whether the accumulated request has all bytes needed.
bool request_is_complete(const char* request, size_t request_len)
{
    const char* body = std::strstr(request, "\r\n\r\n");
    if (body == nullptr)
    {
        return false;
    }

    if (std::strncmp(request, "POST ", 5) != 0)
    {
        return true;
    }

    const char* length_header = std::strstr(request, "Content-Length:");
    if (length_header == nullptr || length_header > body)
    {
        return true;
    }

    length_header += std::strlen("Content-Length:");
    while (*length_header == ' ')
    {
        ++length_header;
    }

    const unsigned long content_length = std::strtoul(length_header, nullptr, 10);
    const auto header_bytes = static_cast<size_t>((body + 4) - request);
    return request_len >= header_bytes + content_length;
}

/// @brief True for a `POST /api/ota` request line.
bool is_ota_request(const char* request)
{
    return matches_post_path(request, "/api/ota");
}

/// @brief Sends a plain-text reply on an upload session.
void send_upload_reply(WebSession* session, tcp_pcb* pcb, bool ok, std::string_view text)
{
    std::snprintf(g_response, sizeof(g_response), "%s%.*s\n",
                  ok ? kHttpTextHeader : kHttpBadRequestHeader, static_cast<int>(text.size()),
                  text.data());
    send_response(session, pcb, g_response);
}

/// @brief Checks an upload's headers and switches the session to streaming.
/// @param truncated the request buffer overflowed before the headers were
/// parsed, so some body bytes were lost.
/// @details Body bytes that arrived with the headers move to the start of
/// the request buffer, which from here on holds one flash sector at a time.
void start_upload(WebSession* session, tcp_pcb* pcb, bool truncated)
{
    const char* body = std::strstr(session->request, "\r\n\r\n");
    const auto header_bytes = static_cast<size_t>(body - session->request);
    const ota_upload::UploadRequest request = ota_upload::parse_request(
        std::string_view(session->request, header_bytes), ota_manager::upload_token(),
        ota_manager::spare_slot_bytes() != 0U ? ota_manager::spare_slot_bytes() : UINT32_MAX);
    if (request.error != ota_upload::RequestError::None)
    {
        std::printf("OTA: %.*s\n", static_cast<int>(ota_upload::error_text(request.error).size()),
                    ota_upload::error_text(request.error).data());
        send_upload_reply(session, pcb, false, ota_upload::error_text(request.error));
        return;
    }

    const size_t leftover = session->request_len - (header_bytes + 4U);
    std::string_view error;
    if (truncated || leftover > request.content_length)
    {
        send_upload_reply(session, pcb, false, "Firmware upload refused: malformed request.");
        return;
    }
    if (!ota_manager::begin(request.content_length, error))
    {
        send_upload_reply(session, pcb, false, error);
        return;
    }

    std::memmove(session->request, body + 4, leftover);
    session->ota_upload = true;
    session->ota_fill = leftover;
    session->ota_remaining = request.content_length - static_cast<uint32_t>(leftover);
    session->request_len = 0U;
}

/// @brief Moves held upload bytes into the sector buffer and writes at most
/// one sector to flash.
/// @details Called from update() with the lwIP lock held. One sector per main
/// loop pass keeps interrupts-off time to a single erase and program (tens of
/// milliseconds), the same as a settings save. Bytes are acknowledged only
/// as they are copied out, so the sender never runs more than a TCP window
/// ahead of the flash.
void pump_upload(WebSession* session, tcp_pcb* pcb)
{
    while (session->ota_held != nullptr && session->ota_remaining > 0U &&
           session->ota_fill < sizeof(session->request))
    {
        const size_t room = sizeof(session->request) - session->ota_fill;
        const size_t count = std::min({static_cast<size_t>(session->ota_held->tot_len), room,
                                       static_cast<size_t>(session->ota_remaining)});
        pbuf_copy_partial(session->ota_held, session->request + session->ota_fill,
                          static_cast<u16_t>(count), 0U);
        session->ota_held = pbuf_free_header(session->ota_held, static_cast<u16_t>(count));
        tcp_recved(pcb, static_cast<u16_t>(count));
        session->ota_fill += count;
        session->ota_remaining -= static_cast<uint32_t>(count);
        session->last_activity = get_absolute_time();
    }

    const bool sector_full = session->ota_fill == sizeof(session->request);
    const bool last_sector = session->ota_remaining == 0U && session->ota_fill > 0U;
    if (!sector_full && !last_sector)
    {
        return;
    }

    std::string_view error;
    if (!ota_manager::write_sector(reinterpret_cast<uint8_t*>(session->request),
                                   session->ota_fill, error))
    {
        session->ota_upload = false;
        send_upload_reply(session, pcb, false, error);
        return;
    }
    session->ota_fill = 0U;
    session->last_activity = get_absolute_time();

    if (session->ota_remaining == 0U)
    {
        // Anything past Content-Length is not part of the image.
        if (session->ota_held != nullptr)
        {
            pbuf_free(session->ota_held);
            session->ota_held = nullptr;
        }
        session->ota_upload = false;
        if (ota_manager::finish(error))
        {
            send_upload_reply(session, pcb, true,
                              "Firmware written. Restarting into it now; it confirms itself "
                              "once Wi-Fi is up, or the CCU goes back to the old firmware.");
        }
        else
        {
            send_upload_reply(session, pcb, false, error);
        }
    }
}

err_t on_recv(void* arg, tcp_pcb* pcb, pbuf* p, err_t err)
{
    auto* session = static_cast<WebSession*>(arg);
    if (err != ERR_OK || p == nullptr || session == nullptr)
    {
        bool aborted = false;
        if (p != nullptr)
        {
            pbuf_free(p);
        }
        if (pcb != nullptr)
        {
            tcp_arg(pcb, nullptr);
            tcp_recv(pcb, nullptr);
            tcp_sent(pcb, nullptr);
            tcp_err(pcb, nullptr);
            const err_t close_rc = tcp_close(pcb);
            if (close_rc != ERR_OK)
            {
                tcp_abort(pcb);
                aborted = true;
            }
        }
        if (g_session.pcb == pcb)
        {
            // A browser refresh or dropped Wi-Fi packet can close the request
            // before headers are complete. Release the singleton session so
            // the next page load is not rejected as permanently busy.
            reset_session();
        }
        return aborted ? ERR_ABRT : ERR_OK;
    }

    session->last_activity = get_absolute_time();

    if (session->ota_upload)
    {
        // Held, not acknowledged: update() writes it to flash and only then
        // opens the TCP window again.
        if (session->ota_held == nullptr)
        {
            session->ota_held = p;
        }
        else
        {
            pbuf_cat(session->ota_held, p);
        }
        return ERR_OK;
    }

    if (session->response_len > 0U)
    {
        // A reply is already on its way (for example an upload refused while
        // its body was still arriving): the rest of the request is dropped.
        tcp_recved(pcb, p->tot_len);
        pbuf_free(p);
        return ERR_OK;
    }

    const size_t p_len = p->tot_len;
    const size_t copy_len = (session->request_len + p->tot_len < sizeof(session->request) - 1)
                                ? p->tot_len
                                : (sizeof(session->request) - 1 - session->request_len);
    if (copy_len > 0)
    {
        pbuf_copy_partial(p, session->request + session->request_len, copy_len, 0);
        session->request_len += copy_len;
        session->request[session->request_len] = '\0';
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);

    if (is_ota_request(session->request) && std::strstr(session->request, "\r\n\r\n") != nullptr)
    {
        start_upload(session, pcb, copy_len < p_len);
        return ERR_OK;
    }

    if (request_is_complete(session->request, session->request_len))
    {
        handle_request(session, pcb, session->request);
    }
    return ERR_OK;
}

void on_error(void* arg, err_t err)
{
    (void)arg;
    (void)err;
    reset_session();
}

/// @brief Aborts a session that has made no recv/send progress for too long.
/// @details lwIP's own TCP retransmission/error detection can take tens of
/// seconds to notice a silently-vanished peer (a dropped Wi-Fi packet, or a
/// browser abandoning a fetch without a clean FIN/RST reaching us). Without
/// this, a stalled session pins the singleton `g_session` for however long
/// that takes, rejecting every other request in the meantime.
err_t on_poll(void* arg, tcp_pcb* pcb)
{
    auto* session = static_cast<WebSession*>(arg);
    if (session == nullptr || pcb == nullptr)
    {
        return ERR_OK;
    }

    const uint32_t timeout_ms = (session->response_len > 0U || session->ota_upload)
                                    ? kResponseIdleTimeoutMs
                                    : kSessionIdleTimeoutMs;
    const int64_t idle_us = absolute_time_diff_us(session->last_activity, get_absolute_time());
    if (idle_us < static_cast<int64_t>(timeout_ms) * 1000)
    {
        return ERR_OK;
    }

    PERIODIC_LOG("Web config session idle %lldms, aborting to free the singleton slot\n",
                 static_cast<long long>(idle_us / 1000));
    tcp_arg(pcb, nullptr);
    tcp_recv(pcb, nullptr);
    tcp_sent(pcb, nullptr);
    tcp_err(pcb, nullptr);
    tcp_poll(pcb, nullptr, 0);
    tcp_abort(pcb);
    if (g_session.pcb == pcb)
    {
        reset_session();
    }
    return ERR_ABRT;
}

/// @brief Replies with a temporary busy response then closes the connection.
void reject_busy_connection(tcp_pcb* pcb)
{
    if (pcb == nullptr)
    {
        return;
    }

    const size_t response_len = std::strlen(kHttpBusyResponse);
    err_t rc =
        tcp_write(pcb, kHttpBusyResponse, static_cast<u16_t>(response_len), TCP_WRITE_FLAG_COPY);
    if (rc == ERR_OK)
    {
        (void)tcp_output(pcb);
    }

    rc = tcp_close(pcb);
    if (rc != ERR_OK)
    {
        tcp_abort(pcb);
    }
}

err_t on_accept(void* arg, tcp_pcb* new_pcb, err_t err)
{
    (void)arg;
    if (err != ERR_OK || new_pcb == nullptr)
    {
        return ERR_VAL;
    }

    if (g_session.pcb != nullptr)
    {
        if (!g_session.low_priority_response)
        {
            reject_busy_connection(new_pcb);
            return ERR_OK;
        }

        abort_active_session();
    }

    reset_session();
    g_session.pcb = new_pcb;
    g_session.last_activity = get_absolute_time();
    tcp_arg(new_pcb, &g_session);
    tcp_recv(new_pcb, on_recv);
    tcp_sent(new_pcb, on_sent);
    tcp_err(new_pcb, on_error);
    tcp_poll(new_pcb, on_poll, kSessionPollInterval);
    return ERR_OK;
}

/// @brief Starts listening for local HTTP configuration requests.
bool start_server()
{
    if (g_listener != nullptr || !config_manager::settings().remote_config_enabled)
    {
        return g_listener != nullptr;
    }

    cyw43_arch_lwip_begin();
    tcp_pcb* pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (pcb == nullptr)
    {
        cyw43_arch_lwip_end();
        return false;
    }

    err_t rc = tcp_bind(pcb, IP_ANY_TYPE, kHttpPort);
    if (rc == ERR_OK)
    {
        g_listener = tcp_listen(pcb);
        if (g_listener != nullptr)
        {
            tcp_accept(g_listener, on_accept);
        }
        else
        {
            rc = ERR_MEM;
        }
    }

    if (rc != ERR_OK)
    {
        tcp_close(pcb);
        g_listener = nullptr;
    }
    cyw43_arch_lwip_end();

    PERIODIC_LOG("Web config server %s on port %u\n", g_listener ? "started" : "failed",
                 static_cast<unsigned>(kHttpPort));
    return g_listener != nullptr;
}

/// @brief Stops the HTTP listener and any active session.
void stop_server()
{
    cyw43_arch_lwip_begin();
    if (g_session.pcb != nullptr)
    {
        tcp_arg(g_session.pcb, nullptr);
        tcp_recv(g_session.pcb, nullptr);
        tcp_err(g_session.pcb, nullptr);
        (void)tcp_close(g_session.pcb);
        reset_session();
    }
    if (g_listener != nullptr)
    {
        tcp_arg(g_listener, nullptr);
        tcp_accept(g_listener, nullptr);
        (void)tcp_close(g_listener);
        g_listener = nullptr;
    }
    cyw43_arch_lwip_end();
}

} // namespace

void init()
{
    g_listener = nullptr;
    reset_session();
    g_response[0] = '\0';
}

bool update(const WifiStatus& wifi_status)
{
    const bool should_run = config_manager::settings().remote_config_enabled &&
                            wifi_status.state == WifiConnectionState::Connected &&
                            wifi_status.ip_address[0] != '\0';

    // g_session is shared with lwIP callbacks running in the cyw43 background
    // context, so the pending-response check itself must be inside the lock,
    // not just the call that follows it — otherwise the foreground loop can
    // race a background callback (e.g. close_session resetting g_session) on
    // this very check.
    cyw43_arch_lwip_begin();
    if (g_session.pcb != nullptr && g_session.ota_upload)
    {
        pump_upload(&g_session, g_session.pcb);
    }
    if (g_session.pcb != nullptr && g_session.response_len > 0 &&
        g_session.response_sent < g_session.response_len)
    {
        (void)send_pending_response(&g_session, g_session.pcb);
    }
    cyw43_arch_lwip_end();

    if (should_run && g_listener == nullptr)
    {
        return start_server();
    }

    if (!should_run && g_listener != nullptr)
    {
        // Let the current browser request finish cleanly before the listener
        // and session are torn down by a newly disabled local-web policy.
        if (g_session.pcb != nullptr)
        {
            return false;
        }

        stop_server();
        return true;
    }

    return false;
}

} // namespace web_config_server
