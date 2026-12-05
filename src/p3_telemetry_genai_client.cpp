#include "common.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <netinet/in.h>
#include <sys/socket.h>

// P3 waits for Process 2 to signal that a verified reading is ready, then fetches it.
// It combines 10 readings into one JSON batch and sends it over UDP to the Windows
// host at 10.0.2.2:9000 by default. At 50 ms per reading, 10 readings take about 500 ms.

namespace {

struct P3Config {
    iaq::RunMode  mode          = iaq::RunMode::Resolution;
    std::string   host_ip       = iaq::kDefaultHostIp;
    std::uint16_t host_port     = iaq::kDefaultHostPort;
    bool          inject_faults = false;
};

struct DataAccumulator {
    double sum_temp = 0.0;
    double sum_hum  = 0.0;
    double sum_co2  = 0.0;
    double sum_tvoc = 0.0;
    double sum_pm25 = 0.0;
    double sum_pm10 = 0.0;
    std::uint8_t  max_state    = 0U;
    std::uint8_t  fault_seen   = 0U;
    std::uint32_t sample_count = 0U;

    // Add each measurement to its running total as a double so the batch can
    // calculate a separate average for temperature, humidity and each pollutant.
    void add(const iaq::IaqSensorRecord& r) {
        sum_temp += static_cast<double>(r.temp_c);
        sum_hum  += static_cast<double>(r.humidity_pct);
        sum_co2  += static_cast<double>(r.co2_ppm);
        sum_tvoc += static_cast<double>(r.tvoc_mg_m3);
        sum_pm25 += static_cast<double>(r.pm25_ug_m3);
        sum_pm10 += static_cast<double>(r.pm10_ug_m3);
        // States 0, 1 and 2 mean normal, level-1 risk and critical risk. Keep the
        // highest value so a later normal reading cannot hide an earlier risk.
        if (r.sensor_state > max_state) max_state = r.sensor_state;
        // A nonzero sensor_fault means the sensor reported a fault. Set fault_seen
        // to 1 and keep it set until reset so the batch remembers any earlier fault.
        if (r.sensor_fault != 0U)       fault_seen = 1U;
        sample_count++;
    }

    // Calculate each mean as sum / n, where n is usually the 10 samples in the batch.
    // If sample_count is zero, use 1 as the divisor to avoid division by zero.
    iaq::IaqAggregatedBatch aggregate(std::uint32_t batch_id) const {
        const double n = static_cast<double>(sample_count > 0U ? sample_count : 1U);
        iaq::IaqAggregatedBatch b {};
        b.batch_id     = batch_id;
        b.samples      = sample_count;
        b.avg_temp     = sum_temp / n;
        b.avg_hum      = sum_hum  / n;
        b.avg_co2      = sum_co2  / n;
        b.avg_tvoc     = sum_tvoc / n;
        b.avg_pm25     = sum_pm25 / n;
        b.avg_pm10     = sum_pm10 / n;
        // If any reading reported a fault, publish state 2 (critical) for fail-safe
        // handling. Otherwise, publish the highest state seen in this batch.
        b.max_state    = fault_seen ? 2U : max_state;
        b.sensor_fault = fault_seen;
        return b;
    }

    // Clear the sums, count and status flags so the next batch starts fresh.
    void reset_and_clear() {
        sum_temp = sum_hum = sum_co2 = sum_tvoc = sum_pm25 = sum_pm10 = 0.0;
        max_state    = 0U;
        fault_seen   = 0U;
        sample_count = 0U;
    }
};

std::atomic<bool> g_running { true };
int g_pulse_chid = -1;
int g_pulse_coid = -1;

void signal_handler(int /*sig*/) {
    g_running.store(false);
    // Send a shutdown pulse to wake the main loop if it is blocked waiting.
    if (g_pulse_coid >= 0) {
        (void)MsgSendPulse(g_pulse_coid, iaq::kPrioTelemetryClient, iaq::kPulseCodeShutdown, 0);
    }
}

void print_usage() {
    std::printf("Usage: p3_telemetry_genai_client --mode <baseline|resolution> [--host IP] [--port PORT] [--inject-faults]\n");
}

bool parse_args(int argc, char* argv[], P3Config& cfg) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            print_usage();
            return false;
        }
        if (arg == "--mode" && i + 1 < argc) {
            // Read the next argument as the mode when the flag and value are separate.
            if (!iaq::parse_mode_string(argv[++i], cfg.mode)) {
                std::printf("[P3-CLIENT] [ERROR] Invalid --mode value. Expected 'baseline' or 'resolution'.\n");
                print_usage();
                return false;
            }
        } else if (arg.rfind("--mode=", 0) == 0) {
            if (!iaq::parse_mode_string(arg.substr(7), cfg.mode)) {
                std::printf("[P3-CLIENT] [ERROR] Invalid --mode value. Expected 'baseline' or 'resolution'.\n");
                print_usage();
                return false;
            }
        } else if (arg == "--host" && i + 1 < argc) {
            cfg.host_ip = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            const long p = std::strtol(argv[++i], nullptr, 10);
            // Accept a destination port only within the 16-bit port range, excluding 0.
            if (p > 0 && p <= 65535) {
                cfg.host_port = static_cast<std::uint16_t>(p);
            }
        } else if (arg == "--inject-faults") {
            cfg.inject_faults = true;
        } else {
            std::printf("[P3-CLIENT] [ERROR] Unknown argument: %s\n", arg.c_str());
            print_usage();
            return false;
        }
    }
    return true;
}

// ============================================================================
// [DIAGRAM: Host OS / SIL | Fault-Injection Test Harness (P3 Security Probes)]
// Sends Probe 1 (forged P3 Telemetry) and Probe 2 (invalid session token Fetch).
// ============================================================================
void run_p3_security_fault_probes(int broker_coid) {
    std::printf("[P3-FAULT-INJ] Injecting rogue PID & bad-token probes to Process 2...\n");

    // Probe 1: Unauthorized PID attempting MSG_TYPE_TELEMETRY.
    iaq::IaqIpcMessage rogue_tel {};
    rogue_tel.hdr.msg_type      = iaq::IaqMsgType::Telemetry;
    rogue_tel.hdr.session_token = iaq::kValidSessionToken;
    rogue_tel.hdr.seq_num       = 9999U;
    rogue_tel.payload.record.magic   = iaq::kRecordMagicValid;
    rogue_tel.payload.record.seq_num = 9999U;
    rogue_tel.hdr.crc32 = iaq::compute_crc32(&rogue_tel.payload.record,
                                             sizeof(rogue_tel.payload.record));
    errno = 0;
    const long r1 = MsgSend(broker_coid, &rogue_tel, sizeof(rogue_tel), nullptr, 0);
    std::printf("[P3-FAULT-INJ] Probe 1 (Unauthorized PID Telemetry) -> MsgSend returned %ld (expected -1, errno=%d %s)\n",
                r1, errno, std::strerror(errno));

    // Probe 2: Invalid session token on MSG_TYPE_FETCH.
    iaq::IaqIpcMessage bad_tok {};
    bad_tok.hdr.msg_type      = iaq::IaqMsgType::Fetch;
    bad_tok.hdr.session_token = 0x0000DEADU;
    iaq::IaqSensorRecord dummy_reply {};
    errno = 0;
    const long r2 = MsgSend(broker_coid, &bad_tok, sizeof(bad_tok),
                            &dummy_reply, sizeof(dummy_reply));
    std::printf("[P3-FAULT-INJ] Probe 2 (Invalid Session Token Fetch) -> MsgSend returned %ld (expected -1, errno=%d %s)\n",
                r2, errno, std::strerror(errno));
    std::fflush(stdout);
}

} // namespace

int main(int argc, char* argv[]) {
    P3Config cfg;

    // Read the run mode and optional UDP destination from the command line.
    if (!parse_args(argc, argv, cfg)) {
        return 1;
    }

    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    // Request priority 10 with SCHED_RR (round-robin scheduling), which lets
    // ready threads of equal priority take turns on the CPU.
    iaq::set_thread_rt_priority(pthread_self(), SCHED_RR, iaq::kPrioTelemetryClient,
                                "p3_client", "[P3-CLIENT]");

    // Open the broker's named inter-process communication (IPC) channel so P3
    // can send requests to Process 2. A negative connection ID means the open failed.
    const int broker_coid = name_open(iaq::kBrokerChannelName, 0);
    if (broker_coid < 0) {
        std::printf("[P3-CLIENT] [ERROR] name_open(\"%s\") failed: %s (Start p2_ipc_security_broker first!)\n",
                    iaq::kBrokerChannelName, std::strerror(errno));
        return 1;
    }

    // Open an IPv4 UDP socket so P3 can send each JSON batch as one datagram.
    const int udp_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (udp_sock < 0) {
        std::printf("[P3-CLIENT] [ERROR] socket(AF_INET, SOCK_DGRAM) failed: %s\n", std::strerror(errno));
        name_close(broker_coid);
        return 1;
    }

    struct sockaddr_in host_addr {};
    // htons converts the port to network byte order, and inet_pton converts
    // the written IPv4 address to the binary address used by the socket.
    host_addr.sin_family = AF_INET;
    host_addr.sin_port   = htons(cfg.host_port);
    if (inet_pton(AF_INET, cfg.host_ip.c_str(), &host_addr.sin_addr) != 1) {
        std::printf("[P3-CLIENT] [ERROR] Invalid host IP: %s\n", cfg.host_ip.c_str());
        close(udp_sock);
        name_close(broker_coid);
        return 1;
    }

    // Create a local QNX channel and attach a connection to it so new-data and
    // shutdown pulses can wake P3 while it waits.
    g_pulse_chid = ChannelCreate(0);
    g_pulse_coid = ConnectAttach(0, 0, g_pulse_chid, _NTO_SIDE_CHANNEL, 0);

    iaq::IaqIpcMessage sub_msg {};
    sub_msg.hdr.msg_type      = iaq::IaqMsgType::Subscribe;
    sub_msg.hdr.session_token = iaq::kValidSessionToken;
    SIGEV_PULSE_INIT(&sub_msg.payload.subscribe.telemetry_event, g_pulse_coid,
                     iaq::kPrioTelemetryClient, iaq::kPulseCodeNewTelemetry, 0);
    SIGEV_PULSE_INIT(&sub_msg.payload.subscribe.shutdown_event, g_pulse_coid,
                     iaq::kPrioTelemetryClient, iaq::kPulseCodeShutdown, 0);

    // Register both events with the kernel so the broker can deliver the pulses.
    if (MsgRegisterEvent(&sub_msg.payload.subscribe.telemetry_event, broker_coid) != 0 ||
        MsgRegisterEvent(&sub_msg.payload.subscribe.shutdown_event, broker_coid) != 0) {
        std::printf("[P3-CLIENT] [ERROR] MsgRegisterEvent() failed: %s\n", std::strerror(errno));
        ConnectDetach(g_pulse_coid);
        ChannelDestroy(g_pulse_chid);
        close(udp_sock);
        name_close(broker_coid);
        return 1;
    }

    // Send the subscription to Process 2 so it can notify P3 through the registered
    // pulse events. A negative MsgSend result means the request failed.
    if (MsgSend(broker_coid, &sub_msg, sizeof(sub_msg), nullptr, 0) < 0) {
        std::printf("[P3-CLIENT] [ERROR] Subscribe MsgSend() failed: %s\n", std::strerror(errno));
        ConnectDetach(g_pulse_coid);
        ChannelDestroy(g_pulse_chid);
        close(udp_sock);
        name_close(broker_coid);
        return 1;
    }

    std::printf("=================================================================\n");
    std::printf(" Process 3 (telemetry_genai_client) Running | P=%d, SCHED_RR\n",
                iaq::kPrioTelemetryClient);
    std::printf(" Mode: %s | Subscribed to '%s'\n",
                (cfg.mode == iaq::RunMode::Resolution) ? "QNX RESOLUTION" : "BASELINE",
                iaq::kBrokerChannelName);
    std::printf(" UDP Target (VirtualBox NAT): %s:%u\n",
                cfg.host_ip.c_str(), static_cast<unsigned>(cfg.host_port));
    std::printf("=================================================================\n");
    std::fflush(stdout);

    if (cfg.inject_faults) {
        run_p3_security_fault_probes(broker_coid);
    }

    // Keep one accumulator for the current batch and track batch timing across
    // iterations. MsgReceivePulse waits for work without polling for new records.
    DataAccumulator acc;
    std::uint32_t batch_id        = 0U;
    std::uint32_t total_samples   = 0U;
    double        max_agg_wcet_ms = 0.0;
    std::uint64_t last_batch_ns   = iaq::monotonic_now_ns();

    struct _pulse pulse {};
    while (g_running.load()) {
        const int rcvid = MsgReceivePulse(g_pulse_chid, &pulse, sizeof(pulse), nullptr);
        if (rcvid < 0) {
            if (!g_running.load()) break;
            continue;
        }
        if (pulse.code == iaq::kPulseCodeShutdown) {
            std::printf("[P3-CLIENT] Shutdown notification received from Process 2.\n");
            std::fflush(stdout);
            break;
        }
        if (pulse.code != iaq::kPulseCodeNewTelemetry) {
            // Ignore unrelated pulses because they do not signal a new sample.
            continue;
        }

        // The new-data pulse only signals readiness. Send a Fetch request with
        // MsgSend so Process 2 can return the verified reading in newData.
        iaq::IaqIpcMessage fetch_msg {};
        fetch_msg.hdr.msg_type      = iaq::IaqMsgType::Fetch;
        fetch_msg.hdr.session_token = iaq::kValidSessionToken;
        iaq::IaqSensorRecord newData {};

        if (MsgSend(broker_coid, &fetch_msg, sizeof(fetch_msg), &newData, sizeof(newData)) < 0) {
            if (errno == ESRCH || errno == EBADF || errno == ECONNRESET) {
                std::printf("[P3-CLIENT] Process 2 broker closed; shutting down.\n");
                std::fflush(stdout);
                break;
            }
            continue;
        }

        const std::uint64_t t_proc_start = ClockCycles();

        // Add the verified reading to this batch and increment the run-wide sample count.
        acc.add(newData);
        total_samples++;

        // Show the latest reading and its position in the batch (1 through 10).
        std::printf("[P3-CLIENT] Sample %2u/%u fetched (#%03u) | T=%.1fC H=%.1f%% CO2=%.0fppm TVOC=%.3f PM2.5=%.1f PM10=%.1f State=%u Fault=%u\n",
                    acc.sample_count, iaq::kBatchSize, newData.seq_num,
                    newData.temp_c, newData.humidity_pct, newData.co2_ppm,
                    newData.tvoc_mg_m3, newData.pm25_ug_m3, newData.pm10_ug_m3,
                    static_cast<unsigned>(newData.sensor_state),
                    static_cast<unsigned>(newData.sensor_fault));
        std::fflush(stdout);

        // Once sample_count reaches kBatchSize (10), average the readings and encode
        // the batch as JSON for one UDP send.
        if (acc.sample_count == iaq::kBatchSize) {
            batch_id++;
            const iaq::IaqAggregatedBatch batch = acc.aggregate(batch_id);
            const std::string json_str          = iaq::format_batch_json(batch);

            // The JSON now holds the finished batch, so clear the accumulator before
            // collecting the next one.
            acc.reset_and_clear();

            const ssize_t sent_bytes = sendto(
                udp_sock, json_str.data(), json_str.size(), 0,
                reinterpret_cast<const struct sockaddr*>(&host_addr), sizeof(host_addr));

            // Subtract consecutive batch timestamps and divide by 1,000,000 to convert
            // nanoseconds to milliseconds.
            const std::uint64_t now_ns    = iaq::monotonic_now_ns();
            const double interval_ms      = static_cast<double>(now_ns - last_batch_ns) / 1000000.0;
            last_batch_ns                 = now_ns;
            // Convert elapsed CPU clock cycles to milliseconds and keep the largest
            // observed time. The measured section includes the last sample and UDP send.
            const double wcet_ms          = iaq::cycles_to_ms(ClockCycles() - t_proc_start);
            if (wcet_ms > max_agg_wcet_ms) {
                max_agg_wcet_ms = wcet_ms;
            }

            if (sent_bytes < 0) {
                std::printf("[P3-CLIENT] [ERROR] sendto(%s:%u) failed: %s (Check VirtualBox NAT Adapter 1!)\n",
                            cfg.host_ip.c_str(), static_cast<unsigned>(cfg.host_port), std::strerror(errno));
            } else {
                // In baseline mode, warn when a successful send follows a gap above 550 ms,
                // which is 50 ms beyond the nominal 500 ms batch interval.
                if (cfg.mode == iaq::RunMode::Baseline && interval_ms > 550.0) {
                    std::printf("[P3-CLIENT] [WARN] Batch #%u (10/10 aggregated) delayed -> Interval=%.1fms -> UDP %s:%u [SENT]\n",
                                batch_id, interval_ms, cfg.host_ip.c_str(), static_cast<unsigned>(cfg.host_port));
                } else {
                    std::printf("[P3-CLIENT] Batch #%u (10/10 aggregated / 500ms) -> UDP %s:%u [SENT] (C=%.2fms)\n",
                                batch_id, cfg.host_ip.c_str(), static_cast<unsigned>(cfg.host_port), wcet_ms);
                }
                std::printf("            Sent Data: Avg T=%.2fC H=%.1f%% CO2=%.1fppm TVOC=%.3fmg/m3 PM2.5=%.2f PM10=%.2f MaxState=%u Fault=%u\n",
                            batch.avg_temp, batch.avg_hum, batch.avg_co2,
                            batch.avg_tvoc, batch.avg_pm25, batch.avg_pm10,
                            static_cast<unsigned>(batch.max_state),
                            static_cast<unsigned>(batch.sensor_fault));
                std::printf("            Sent JSON: %s\n", json_str.c_str());
            }
            std::fflush(stdout);
        }
    }

    // Print the run totals and highest measured batch-processing time, then
    // release the pulse channel, UDP socket and broker connection.
    std::printf("\n===================== PROCESS 3 CLIENT SUMMARY =====================\n");
    std::printf(" Batches Transmitted    : %u\n", batch_id);
    std::printf(" Samples Aggregated     : %u\n", total_samples);
    std::printf(" Max Aggregation WCET   : %.2f ms (Budget: 40.0 ms)\n", max_agg_wcet_ms);
    std::printf("====================================================================\n");
    std::printf("[P3-CLIENT]   Shutting down -> close(udp_sock) & name_close() complete.\n");
    std::fflush(stdout);

    ConnectDetach(g_pulse_coid);
    ChannelDestroy(g_pulse_chid);
    close(udp_sock);
    name_close(broker_coid);
    return 0;
}
