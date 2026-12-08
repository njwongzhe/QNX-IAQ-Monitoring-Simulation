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

// ============================================================================
// [DIAGRAM: Host OS (10.0.2.2) | Dashboard / Rule-Based GenAI SDG Simulator]
// Windows 10/11 C++17 Winsock2 UDP receiver listening on 0.0.0.0:9000 for
// 10-sample aggregated JSON telemetry from QNX Process 3 via VirtualBox NAT.
// Note: Advisory generation is a deterministic rule-based simulator (no external
// LLM API is called) so host-side evaluation remains offline and reproducible.
// ============================================================================

namespace {

std::atomic<bool> g_running { true };
SOCKET g_listen_sock = INVALID_SOCKET;

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_CLOSE_EVENT ||
        ctrl_type == CTRL_BREAK_EVENT) {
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

// ============================================================================
// [DIAGRAM: Host OS (10.0.2.2) | Dashboard / GenAI Script -> SDG Advisories]
// Deterministic rule-based SDG 4 / SDG 11 / SDG 13 advisory simulator.
// ============================================================================
void print_genai_sdg_advisory(const iaq::IaqAggregatedBatch& b) {
    if (b.sensor_fault != 0U) {
        std::printf("            GenAI -> [FAIL-SAFE - SENSOR FAULT] Watchdog detected frozen sensor stream (SensorNotWorking). Override active: FULL dampers & HIGH exhaust until hardware check.\n");
    } else if (b.max_state == 0U) {
        std::printf("            GenAI -> [OPTIMAL - SDG 13] Indoor air quality nominal. Eco-standby ventilation active to save energy.\n");
    } else if (b.max_state == 1U) {
        std::printf("            GenAI -> [ADVISORY - SDG 4/11] Moderate IAQ elevation (CO2=%.0fppm, Temp=%.1fC). Maintain 50%% fresh-air dampers & LOW exhaust to preserve classroom focus.\n",
                    b.avg_co2, b.avg_temp);
    } else {
        std::printf("            GenAI -> [CRITICAL - SDG 4/11] Severe classroom air degradation (CO2=%.0fppm, TVOC=%.2fmg/m3). Maintain FULL fresh-air dampers & high exhaust until CO2 < 1000ppm.\n",
                    b.avg_co2, b.avg_tvoc);
    }
}

} // namespace

// ============================================================================
// [DIAGRAM: Host OS (10.0.2.2) | main() Winsock2 UDP Listener]
// ============================================================================
int main(int argc, char* argv[]) {
    // [MAIN STEP 1 | DIAGRAM: Host OS Initialization] Parse optional UDP port (default 9000).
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

    // [MAIN STEP 2 | DIAGRAM: Host OS | Winsock2 WSAStartup]
    WSADATA wsa {};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::printf("[HOST-DASH] [ERROR] WSAStartup() failed.\n");
        return 1;
    }

    // [MAIN STEP 3 | DIAGRAM: Host OS | Bind UDP 0.0.0.0:9000]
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
    std::printf(" Windows Host IAQ Dashboard & Rule-Based GenAI SDG Simulator\n");
    std::printf(" Bind: 0.0.0.0:%u (UDP) | Waiting for QNX Process 3 (10.0.2.2)...\n",
                static_cast<unsigned>(port));
    std::printf("=================================================================\n");
    std::fflush(stdout);

    // [MAIN STEP 4 | DIAGRAM: Host OS | Dashboard / GenAI Script Receive Loop]
    bool has_prev_rx = false;
    auto prev_rx     = std::chrono::steady_clock::now();
    char rx_buf[1024];

    while (g_running.load()) {
        struct sockaddr_in src_addr {};
        int src_len = sizeof(src_addr);
        const int n = recvfrom(g_listen_sock, rx_buf, static_cast<int>(sizeof(rx_buf) - 1U), 0,
                               reinterpret_cast<struct sockaddr*>(&src_addr), &src_len);
        if (n <= 0) {
            if (!g_running.load()) {
                break;
            }
            continue;
        }
        rx_buf[n] = '\0';

        const auto now = std::chrono::steady_clock::now();
        double interval_ms = 0.0;
        const bool have_interval = has_prev_rx;
        if (have_interval) {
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

        if (have_interval && interval_ms > 550.0) {
            std::printf("[HOST-DASH] [WARN] Batch #%u (Interval: %.1f ms > 500ms budget) | MaxState=%u | Fault=%u\n",
                        batch.batch_id, interval_ms,
                        static_cast<unsigned>(batch.max_state),
                        static_cast<unsigned>(batch.sensor_fault));
        }

        if (have_interval) {
            std::printf("[HOST-DASH] Batch #%u (Interval: %.1f ms) | Raw JSON: %s\n",
                        batch.batch_id, interval_ms, raw_json.c_str());
        } else {
            std::printf("[HOST-DASH] Batch #%u (Interval: N/A - first batch) | Raw JSON: %s\n",
                        batch.batch_id, raw_json.c_str());
        }
        std::printf("            Avg: T=%.1fC | H=%.0f%% | CO2=%.0fppm | TVOC=%.2f | PM2.5=%.1f | PM10=%.1f | MaxState=%u | Fault=%u\n",
                    batch.avg_temp, batch.avg_hum, batch.avg_co2,
                    batch.avg_tvoc, batch.avg_pm25, batch.avg_pm10,
                    static_cast<unsigned>(batch.max_state),
                    static_cast<unsigned>(batch.sensor_fault));
        print_genai_sdg_advisory(batch);
        std::printf("\n");
        std::fflush(stdout);
    }

    // [MAIN STEP 5 | DIAGRAM: Host OS Shutdown -> closesocket() & WSACleanup()]
    std::printf("[HOST-DASH]   Shutting down -> closesocket() & WSACleanup() complete.\n");
    std::fflush(stdout);

    if (g_listen_sock != INVALID_SOCKET) {
        closesocket(g_listen_sock);
    }
    WSACleanup();
    return 0;
}
