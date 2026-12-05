#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "common.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>

// The Windows dashboard uses Winsock2 to receive UDP batches from QNX Process 3.
// Each JSON datagram summarizes 10 sensor readings. The default port is 9000.

namespace {

std::atomic<bool> g_running { true };
SOCKET g_listen_sock = INVALID_SOCKET;

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_CLOSE_EVENT ||
        ctrl_type == CTRL_BREAK_EVENT) {
        // On a console shutdown event, clear the run flag and close the socket so
        // a blocked recvfrom can return and the receive loop can stop.
        g_running.store(false);
        if (g_listen_sock != INVALID_SOCKET) {
            closesocket(g_listen_sock);
            g_listen_sock = INVALID_SOCKET;
        }
        return TRUE;
    }
    return FALSE;
}

bool extract_json_number(const std::string& json, const char* key, double& out_val) {
    // Find the quoted key and colon in the sender's compact JSON format, then
    // read the number after it. If strtod consumes no characters, parsing fails.
    const std::string pattern = std::string("\"") + key + "\":";
    const std::size_t pos     = json.find(pattern);
    if (pos == std::string::npos) {
        return false;
    }
    const char* start = json.c_str() + pos + pattern.size();
    char* end_ptr     = nullptr;
    out_val           = std::strtod(start, &end_ptr);
    return (end_ptr != start);
}

bool parse_batch_json(const std::string& json, iaq::IaqAggregatedBatch& b) {
    // Require all fields from P3. Read numeric values as doubles first and
    // convert identifiers, counts and flags to the batch struct's integer types.
    double v = 0.0;
    if (!extract_json_number(json, "batch_id", v))     return false;
    b.batch_id = static_cast<std::uint32_t>(v);
    if (!extract_json_number(json, "samples", v))      return false;
    b.samples = static_cast<std::uint32_t>(v);
    if (!extract_json_number(json, "avg_temp", b.avg_temp))  return false;
    if (!extract_json_number(json, "avg_hum",  b.avg_hum))   return false;
    if (!extract_json_number(json, "avg_co2",  b.avg_co2))   return false;
    if (!extract_json_number(json, "avg_tvoc", b.avg_tvoc))  return false;
    if (!extract_json_number(json, "avg_pm25", b.avg_pm25))  return false;
    if (!extract_json_number(json, "avg_pm10", b.avg_pm10))  return false;
    if (!extract_json_number(json, "max_state", v))    return false;
    b.max_state = static_cast<std::uint8_t>(v);
    if (!extract_json_number(json, "sensor_fault", v)) return false;
    b.sensor_fault = static_cast<std::uint8_t>(v);
    return true;
}

// Choose a fixed ventilation message from the batch status. The UN Sustainable
// Development Goal labels refer to education (4), sustainable cities (11)
// and climate action (13).
void print_genai_sdg_advisory(const iaq::IaqAggregatedBatch& b) {
    // A nonzero fault flag takes priority over the air-quality state because
    // the dashboard should recommend fail-safe ventilation after a sensor fault.
    if (b.sensor_fault != 0U) {
        std::printf("            GenAI -> [FAIL-SAFE - SENSOR FAULT] Watchdog detected frozen sensor stream (SensorNotWorking). Override active: FULL dampers & HIGH exhaust until hardware check.\n");
    } else if (b.max_state == 0U) {
        // State 0 means normal air quality, so the message recommends standby ventilation.
        std::printf("            GenAI -> [OPTIMAL - SDG 13] Indoor air quality nominal. Eco-standby ventilation active to save energy.\n");
    } else if (b.max_state == 1U) {
        // State 1 means moderate risk, so the message recommends partial fresh air.
        std::printf("            GenAI -> [ADVISORY - SDG 4/11] Moderate IAQ elevation (CO2=%.0fppm, Temp=%.1fC). Maintain 50%% fresh-air dampers & LOW exhaust to preserve classroom focus.\n",
                    b.avg_co2, b.avg_temp);
    } else {
        // State 2 (or any other unhandled value) takes the critical advisory path.
        std::printf("            GenAI -> [CRITICAL - SDG 4/11] Severe classroom air degradation (CO2=%.0fppm, TVOC=%.2fmg/m3). Maintain FULL fresh-air dampers & high exhaust until CO2 < 1000ppm.\n",
                    b.avg_co2, b.avg_tvoc);
    }
}

} // namespace

int main(int argc, char* argv[]) {
    // Use port 9000 by default. A command-line port can override it if it fits
    // the valid range of 1 to 65535.
    std::uint16_t port = iaq::kDefaultHostPort;
    if (argc >= 2) {
        const std::string arg(argv[1]);
        if (arg == "--help" || arg == "-h") {
            std::printf("Usage: host_dashboard_genai.exe [port]\n");
            return 0;
        }
        const long p = std::strtol(argv[1], nullptr, 10);
        if (p <= 0 || p > 65535) {
            std::printf("[HOST-DASH] [ERROR] Invalid port '%s'. Expected 1..65535.\n", argv[1]);
            return 1;
        }
        port = static_cast<std::uint16_t>(p);
    }

    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);

    // Initialize Winsock 2.2 before creating the listening socket.
    WSADATA wsa {};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::printf("[HOST-DASH] [ERROR] WSAStartup() failed.\n");
        return 1;
    }

    // Create an IPv4 UDP socket and bind it to 0.0.0.0 so it can receive datagrams
    // on any local network interface at the chosen port.
    g_listen_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_listen_sock == INVALID_SOCKET) {
        std::printf("[HOST-DASH] [ERROR] socket() failed: %d\n", WSAGetLastError());
        WSACleanup();
        return 1;
    }

    struct sockaddr_in bind_addr {};
    bind_addr.sin_family      = AF_INET;
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    bind_addr.sin_port        = htons(port);

    if (bind(g_listen_sock, reinterpret_cast<struct sockaddr*>(&bind_addr), sizeof(bind_addr)) == SOCKET_ERROR) {
        const int err = WSAGetLastError();
        if (err == WSAEADDRINUSE) {
            std::printf("[HOST-DASH] [ERROR] bind(0.0.0.0:%u) failed: WSAEADDRINUSE (10048). Close existing instance or choose another port.\n",
                        static_cast<unsigned>(port));
        } else {
            std::printf("[HOST-DASH] [ERROR] bind(0.0.0.0:%u) failed: error %d\n",
                        static_cast<unsigned>(port), err);
        }
        closesocket(g_listen_sock);
        WSACleanup();
        return 1;
    }

    std::printf("=================================================================\n");
    std::printf(" Windows Host IAQ Dashboard & C++17 GenAI Advisor Listening\n");
    std::printf(" Bind: 0.0.0.0:%u (UDP) | Waiting for QNX Process 3 (10.0.2.2)...\n",
                static_cast<unsigned>(port));
    std::printf("=================================================================\n");
    std::fflush(stdout);

    // Track the previous packet's arrival with a steady clock so system clock
    // adjustments cannot change the measured interval.
    bool has_prev_rx = false;
    auto prev_rx     = std::chrono::steady_clock::now();
    char rx_buf[1024];

    while (g_running.load()) {
        struct sockaddr_in src_addr {};
        int src_len = sizeof(src_addr);
        // Leave one byte free for the string terminator before passing the data to
        // the JSON reader.
        const int n = recvfrom(g_listen_sock, rx_buf, static_cast<int>(sizeof(rx_buf) - 1U), 0,
                               reinterpret_cast<struct sockaddr*>(&src_addr), &src_len);
        if (n <= 0) {
            if (!g_running.load()) break;
            continue;
        }
        rx_buf[n] = '\0';

        const auto now = std::chrono::steady_clock::now();
        // Use the nominal 500 ms interval for the first arrival. After that,
        // measure the elapsed time since the previous datagram in milliseconds.
        double interval_ms = 500.0;
        if (has_prev_rx) {
            interval_ms = std::chrono::duration<double, std::milli>(now - prev_rx).count();
        }
        prev_rx     = now;
        has_prev_rx = true;

        const std::string raw_json(rx_buf);
        iaq::IaqAggregatedBatch batch {};
        if (!parse_batch_json(raw_json, batch)) {
            std::printf("[HOST-DASH] [WARN] Received malformed JSON: %s\n", raw_json.c_str());
            std::fflush(stdout);
            continue;
        }

        // Warn about delays above 550 ms, giving the nominal 500 ms interval
        // a margin of 50 ms.
        if (interval_ms > 550.0) {
            std::printf("[HOST-DASH] [WARN] Batch #%u (Interval: %.1f ms > 500ms budget) | MaxState=%u | Fault=%u\n",
                        batch.batch_id, interval_ms,
                        static_cast<unsigned>(batch.max_state),
                        static_cast<unsigned>(batch.sensor_fault));
        }

        std::printf("[HOST-DASH] Batch #%u (Interval: %.1f ms) | Raw JSON: %s\n",
                    batch.batch_id, interval_ms, raw_json.c_str());
        std::printf("            Avg: T=%.1fC | H=%.0f%% | CO2=%.0fppm | TVOC=%.2f | PM2.5=%.1f | PM10=%.1f | MaxState=%u | Fault=%u\n",
                    batch.avg_temp, batch.avg_hum, batch.avg_co2,
                    batch.avg_tvoc, batch.avg_pm25, batch.avg_pm10,
                    static_cast<unsigned>(batch.max_state),
                    static_cast<unsigned>(batch.sensor_fault));
        print_genai_sdg_advisory(batch);
        std::printf("\n");
        std::fflush(stdout);
    }

    // Close the UDP socket if it is still open and release Winsock resources.
    std::printf("[HOST-DASH]   Shutting down -> closesocket() & WSACleanup() complete.\n");
    std::fflush(stdout);

    if (g_listen_sock != INVALID_SOCKET) {
        closesocket(g_listen_sock);
    }
    WSACleanup();
    return 0;
}
