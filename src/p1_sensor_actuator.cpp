#include "common.hpp"

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <sys/stat.h>

// ============================================================================
// [DIAGRAM: Process 1 | Edge Sensing & Safety Control (Modules 1 & 2)]
// Single-process, multi-threaded QNX RTOS implementation containing:
//   - sensor_node   (P=30, SCHED_FIFO, 50 ms CLOCK_MONOTONIC timer)
//   - Ring-Buffer   (Shared) with PTHREAD_PRIO_INHERIT (Resolution) / NONE (Baseline)
//   - actuator_ctrl (P=40, SCHED_FIFO, MsgReceivePulse + pthread_cond_wait)
//   - Watchdog      (P=40, SCHED_FIFO, 150 ms CLOCK_MONOTONIC timer)
//   - cpu_stress    (P=35, SCHED_FIFO, CPU 0 priority-inversion stress thread)
// ============================================================================

namespace {

constexpr std::size_t kRingCapacity = 16U;

struct P1Config {
    iaq::RunMode  mode          = iaq::RunMode::Resolution;
    std::uint32_t max_cycles    = 120U;
    bool          inject_faults = false;
    std::string   csv_path;
};

struct SharedState {
    // [DIAGRAM: Ring-Buffer (Shared)]
    pthread_mutex_t ring_mutex {};
    iaq::IaqSensorRecord ring_buffer[kRingCapacity] {};
    std::size_t ring_head = 0U;
    bool ring_has_data    = false;

    // [DIAGRAM: Protected Alert State]
    pthread_mutex_t alert_mutex {};
    pthread_cond_t  alert_cond {};
    std::uint8_t sensor_state    = 0U;
    std::uint8_t effective_state = 0U;
    bool         sensor_fault    = false;
    bool         pending_action  = false;
    std::uint64_t trigger_cycles = 0ULL;

    // Lock-free mirror of Watchdog's sensor_fault decision so sensor_node can
    // attach genuine Watchdog-detected fault status to IPC telemetry without
    // acquiring alert_mutex (preserving strict acyclic lock ordering).
    std::atomic<bool> watchdog_fault_flag { false };

    // [DIAGRAM: WCET Logging & CSV Export]
    pthread_mutex_t stats_mutex {};
    FILE* csv_file = nullptr;
    double max_sensor_exec_ms   = 0.0;
    double max_sensor_resp_ms   = 0.0;
    double max_actuator_exec_ms = 0.0;
    double max_actuator_resp_ms = 0.0;
    double max_watchdog_resp_ms = 0.0;
    std::uint32_t actuator_triggers = 0U;
    std::uint32_t hard_misses       = 0U;
    std::uint32_t torn_reads        = 0U;
    std::uint32_t deadlock_events   = 0U;

    // IPC channels and lifecycle coordination.
    int broker_coid        = -1;
    int actuator_chid      = -1;
    int actuator_self_coid = -1;
    std::uint64_t t0_ns           = 0ULL;
    std::uint64_t timer_origin_ns = 0ULL;

    std::atomic<bool> running { true };
    std::atomic<bool> sensor_done { false };
    std::atomic<bool> stress_active { false };
    std::atomic<std::uint32_t> current_cycle { 0U };

    // Deadlock observation flags for Baseline Stage 3 (CP2a).
    std::atomic<bool> act_holding_alert { false };
    std::atomic<bool> wd_attempting_deadlock { false };
    std::atomic<bool> act_attempting_deadlock { false };
    std::atomic<bool> deadlock_confirmed { false };
};

P1Config g_cfg;
SharedState g_state;

void signal_handler(int /*sig*/) {
    g_state.running.store(false);
}

void print_usage() {
    std::printf("Usage: p1_sensor_actuator --mode <baseline|resolution> [--cycles N] [--inject-faults] [--csv PATH]\n");
}

bool parse_args(int argc, char* argv[], P1Config& cfg) {
    bool mode_set = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            print_usage();
            return false;
        }
        if (arg == "--mode" && i + 1 < argc) {
            if (!iaq::parse_mode_string(argv[++i], cfg.mode)) {
                std::printf("[P1-SENSOR] [ERROR] Invalid --mode value. Expected 'baseline' or 'resolution'.\n");
                print_usage();
                return false;
            }
            mode_set = true;
        } else if (arg.rfind("--mode=", 0) == 0) {
            if (!iaq::parse_mode_string(arg.substr(7), cfg.mode)) {
                std::printf("[P1-SENSOR] [ERROR] Invalid --mode value. Expected 'baseline' or 'resolution'.\n");
                print_usage();
                return false;
            }
            mode_set = true;
        } else if (arg == "--cycles" && i + 1 < argc) {
            const long v = std::strtol(argv[++i], nullptr, 10);
            if (v > 0) {
                cfg.max_cycles = static_cast<std::uint32_t>(v);
            }
        } else if (arg == "--inject-faults") {
            cfg.inject_faults = true;
        } else if (arg == "--csv" && i + 1 < argc) {
            cfg.csv_path = argv[++i];
        } else {
            std::printf("[P1-SENSOR] [ERROR] Unknown argument: %s\n", arg.c_str());
            print_usage();
            return false;
        }
    }
    if (!mode_set) {
        cfg.mode = iaq::RunMode::Resolution;
    }
    if (cfg.csv_path.empty()) {
        cfg.csv_path = (cfg.mode == iaq::RunMode::Resolution)
            ? "traces/wcet_resolution.csv"
            : "traces/wcet_baseline.csv";
    }
    return true;
}

double elapsed_ms() {
    return static_cast<double>(iaq::monotonic_now_ns() - g_state.t0_ns) / 1000000.0;
}

// ============================================================================
// [DIAGRAM: Process 1 | WCET Logging]
// Thread-safe CSV logging and summary metric aggregation (C vs. R).
// ============================================================================
void record_wcet_metric(const char* thread_name, std::uint32_t cycle,
                        double resp_ms, double deadline_ms,
                        bool is_hard_rt, bool torn,
                        std::uint8_t state, bool fault,
                        double exec_ms = -1.0) {
    const bool missed = is_hard_rt && (resp_ms > deadline_ms);
    pthread_mutex_lock(&g_state.stats_mutex);

    if (std::strcmp(thread_name, "sensor_node") == 0) {
        if (resp_ms > g_state.max_sensor_resp_ms) {
            g_state.max_sensor_resp_ms = resp_ms;
        }
        if (exec_ms >= 0.0 && exec_ms > g_state.max_sensor_exec_ms) {
            g_state.max_sensor_exec_ms = exec_ms;
        }
    } else if (std::strcmp(thread_name, "actuator_ctrl") == 0) {
        if (resp_ms > g_state.max_actuator_resp_ms) {
            g_state.max_actuator_resp_ms = resp_ms;
        }
        if (exec_ms >= 0.0 && exec_ms > g_state.max_actuator_exec_ms) {
            g_state.max_actuator_exec_ms = exec_ms;
        }
        g_state.actuator_triggers++;
    } else if (std::strcmp(thread_name, "watchdog") == 0) {
        if (resp_ms > g_state.max_watchdog_resp_ms) {
            g_state.max_watchdog_resp_ms = resp_ms;
        }
    }

    if (missed) {
        g_state.hard_misses++;
    }
    if (torn) {
        g_state.torn_reads++;
    }

    if (g_state.csv_file != nullptr) {
        std::fprintf(g_state.csv_file,
                     "%u,%llu,%s,%s,%.3f,%.3f,%d,%d,%u,%d\n",
                     cycle,
                     static_cast<unsigned long long>(iaq::monotonic_now_ns() - g_state.t0_ns),
                     iaq::mode_to_string(g_cfg.mode),
                     thread_name,
                     resp_ms,
                     deadline_ms,
                     missed ? 1 : 0,
                     torn ? 1 : 0,
                     static_cast<unsigned>(state),
                     fault ? 1 : 0);
    }

    pthread_mutex_unlock(&g_state.stats_mutex);
}

// ============================================================================
// [DIAGRAM: Process 1 - sensor_node | Simulated Sensors (SHT31, SCD41, SGP30, SPS30)]
// Generates deterministic 6-axis classroom IAQ profiles across cycles.
// ============================================================================
iaq::IaqSensorRecord generate_simulated_sample(std::uint32_t cycle) {
    iaq::IaqSensorRecord rec {};
    rec.magic        = iaq::kRecordMagicValid;
    rec.seq_num      = cycle;
    rec.timestamp_ns = iaq::monotonic_now_ns();

    const float jitter = static_cast<float>(cycle % 5U) * 0.1F;

    if (g_cfg.mode == iaq::RunMode::Resolution) {
        if (cycle <= 20U) {
            // State 0 (NORMAL): all 6 parameters within safe bounds.
            rec.temp_c       = 24.1F + jitter * 0.2F;
            rec.humidity_pct = 50.0F + jitter * 0.2F;
            rec.co2_ppm      = 755.0F + static_cast<float>(cycle % 10U) * 4.0F;
            rec.tvoc_mg_m3   = 0.17F + jitter * 0.01F;
            rec.pm25_ug_m3   = 10.5F - jitter * 0.1F;
            rec.pm10_ug_m3   = 25.5F + jitter * 0.2F;
        } else if (cycle <= 40U) {
            // State 1 (LEVEL-1 RISK): moderate CO2, temperature, and TVOC elevation.
            rec.temp_c       = 27.8F + jitter * 0.1F;
            rec.humidity_pct = 54.0F + jitter * 0.1F;
            rec.co2_ppm      = 1180.0F + jitter * 5.0F;
            rec.tvoc_mg_m3   = 0.45F + jitter * 0.01F;
            rec.pm25_ug_m3   = 11.2F + jitter * 0.1F;
            rec.pm10_ug_m3   = 28.0F + jitter * 0.2F;
        } else if (cycle <= 70U) {
            // State 2 (CRITICAL RISK): severe classroom air degradation.
            rec.temp_c       = 31.4F + jitter * 0.1F;
            rec.humidity_pct = 64.0F + jitter * 0.1F;
            rec.co2_ppm      = 2185.0F + jitter * 8.0F;
            rec.tvoc_mg_m3   = 1.38F + jitter * 0.02F;
            rec.pm25_ug_m3   = 27.8F + jitter * 0.1F;
            rec.pm10_ug_m3   = 60.8F + jitter * 0.2F;
        } else if (cycle <= 86U) {
            // Frozen sensor stream (constant readings) to test Watchdog SensorNotWorking rule.
            rec.temp_c       = 25.0F;
            rec.humidity_pct = 50.0F;
            rec.co2_ppm      = 800.0F;
            rec.tvoc_mg_m3   = 0.20F;
            rec.pm25_ug_m3   = 10.0F;
            rec.pm10_ug_m3   = 25.0F;
        } else {
            // Recovery back to State 0 (NORMAL).
            rec.temp_c       = 24.4F + jitter * 0.1F;
            rec.humidity_pct = 50.2F + jitter * 0.1F;
            rec.co2_ppm      = 780.0F + static_cast<float>(cycle % 6U) * 3.0F;
            rec.tvoc_mg_m3   = 0.18F + jitter * 0.01F;
            rec.pm25_ug_m3   = 10.1F + jitter * 0.1F;
            rec.pm10_ug_m3   = 24.8F + jitter * 0.2F;
        }
    } else {
        // Baseline mode: State 0 (1..40), State 2 (41..90), natural State 1 flip (91..120).
        // Realistic jitter is preserved across all stages so Watchdog does not false-trigger
        // SensorNotWorking on constant readings during Stage 2.
        if (cycle <= 40U) {
            rec.temp_c       = 24.2F + jitter * 0.2F;
            rec.humidity_pct = 50.0F + jitter * 0.2F;
            rec.co2_ppm      = 770.0F + static_cast<float>(cycle % 8U) * 4.0F;
            rec.tvoc_mg_m3   = 0.18F + jitter * 0.01F;
            rec.pm25_ug_m3   = 10.4F + jitter * 0.1F;
            rec.pm10_ug_m3   = 25.6F + jitter * 0.2F;
        } else if (cycle <= 90U) {
            rec.temp_c       = 31.4F + jitter * 0.1F;
            rec.humidity_pct = 64.0F + jitter * 0.1F;
            rec.co2_ppm      = 2185.0F + jitter * 8.0F;
            rec.tvoc_mg_m3   = 1.38F + jitter * 0.02F;
            rec.pm25_ug_m3   = 27.8F + jitter * 0.1F;
            rec.pm10_ug_m3   = 60.8F + jitter * 0.2F;
        } else {
            rec.temp_c       = 28.0F + jitter * 0.1F;
            rec.humidity_pct = 55.0F + jitter * 0.1F;
            rec.co2_ppm      = 1250.0F + jitter * 5.0F;
            rec.tvoc_mg_m3   = 0.50F + jitter * 0.01F;
            rec.pm25_ug_m3   = 12.0F + jitter * 0.1F;
            rec.pm10_ug_m3   = 30.0F + jitter * 0.2F;
        }
    }

    return rec;
}

// ============================================================================
// [DIAGRAM: Process 1 - sensor_node | Noise / Context Aware Filtering]
// Always applies the 3-sample moving-average filter without special-case bypasses.
// ============================================================================
class ContextFilter {
public:
    iaq::IaqSensorRecord apply(const iaq::IaqSensorRecord& raw) {
        history_[idx_] = raw;
        idx_ = (idx_ + 1U) % 3U;
        if (count_ < 3U) {
            count_++;
        }
        iaq::IaqSensorRecord out = raw;
        float t = 0.0F, h = 0.0F, c = 0.0F, v = 0.0F, p25 = 0.0F, p10 = 0.0F;
        for (std::size_t i = 0; i < count_; ++i) {
            t   += history_[i].temp_c;
            h   += history_[i].humidity_pct;
            c   += history_[i].co2_ppm;
            v   += history_[i].tvoc_mg_m3;
            p25 += history_[i].pm25_ug_m3;
            p10 += history_[i].pm10_ug_m3;
        }
        const float denom = static_cast<float>(count_);
        out.temp_c       = t / denom;
        out.humidity_pct = h / denom;
        out.co2_ppm      = c / denom;
        out.tvoc_mg_m3   = v / denom;
        out.pm25_ug_m3   = p25 / denom;
        out.pm10_ug_m3   = p10 / denom;
        return out;
    }

private:
    iaq::IaqSensorRecord history_[3] {};
    std::size_t idx_   = 0U;
    std::size_t count_ = 0U;
};

// ============================================================================
// [DIAGRAM: SIL Fault-Injection Harness (P1 Security Probes)]
// Sends Probe 3 (replay seq_num <= last_seq) and Probe 4 (tampered CRC-32).
// ============================================================================
void run_p1_security_fault_probes(std::uint32_t valid_seq_so_far) {
    if (g_state.broker_coid < 0) {
        return;
    }
    std::printf("[P1-FAULT-INJ] Injecting replay & tampered CRC-32 probes to Process 2...\n");

    iaq::IaqSensorRecord sample = generate_simulated_sample(valid_seq_so_far);
    sample.sensor_state = iaq::evaluate_iaq_cep_state(sample);

    // Probe 3: Replay attack (seq_num <= last_seq).
    iaq::IaqIpcMessage replay_msg {};
    replay_msg.hdr.msg_type      = iaq::IaqMsgType::Telemetry;
    replay_msg.hdr.session_token = iaq::kValidSessionToken;
    replay_msg.hdr.seq_num       = (valid_seq_so_far > 5U) ? 5U : 1U;
    sample.seq_num               = replay_msg.hdr.seq_num;
    replay_msg.payload.record    = sample;
    replay_msg.hdr.crc32         = iaq::compute_crc32(&replay_msg.payload.record,
                                                      sizeof(replay_msg.payload.record));
    errno = 0;
    const long r3 = MsgSend(g_state.broker_coid, &replay_msg, sizeof(replay_msg), nullptr, 0);
    std::printf("[P1-FAULT-INJ] Probe 3 (Replay seq_num <= last_seq) -> MsgSend returned %ld (expected -1, errno=%d %s)\n",
                r3, errno, std::strerror(errno));

    // Probe 4: Tampered CRC-32 payload.
    iaq::IaqIpcMessage bad_crc_msg {};
    bad_crc_msg.hdr.msg_type      = iaq::IaqMsgType::Telemetry;
    bad_crc_msg.hdr.session_token = iaq::kValidSessionToken;
    bad_crc_msg.hdr.seq_num       = valid_seq_so_far + 100U;
    sample.seq_num                = bad_crc_msg.hdr.seq_num;
    bad_crc_msg.payload.record    = sample;
    bad_crc_msg.hdr.crc32         = 0xBAD0C0DEU;
    errno = 0;
    const long r4 = MsgSend(g_state.broker_coid, &bad_crc_msg, sizeof(bad_crc_msg), nullptr, 0);
    std::printf("[P1-FAULT-INJ] Probe 4 (Tampered CRC-32 Payload) -> MsgSend returned %ld (expected -1, errno=%d %s)\n",
                r4, errno, std::strerror(errno));
    std::fflush(stdout);
}

// ============================================================================
// [DIAGRAM: Process 1 - sensor_node (P=30, SCHED_FIFO) | 50ms Trigger]
// Samples simulated sensors, filters, updates Ring-Buffer, evaluates CEP rules,
// sends MsgSendPulse() on state flip, and sends MsgSend() telemetry to P2.
// ============================================================================
void* sensor_node_thread(void* /*arg*/) {
    iaq::pin_thread_to_cpu0();
    iaq::set_thread_rt_priority(pthread_self(), SCHED_FIFO, iaq::kPrioSensorNode,
                                "p1_sensor", "[P1-SENSOR]");

    const int chid = ChannelCreate(0);
    const int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);

    struct sigevent sev {};
    SIGEV_PULSE_INIT(&sev, coid, iaq::kPrioSensorNode, iaq::kPulseCodeTimerTick, 0);

    timer_t timer_id {};
    timer_create(CLOCK_MONOTONIC, &sev, &timer_id);

    clockid_t cpu_clk {};
    const bool has_cpu_clk = (pthread_getcpuclockid(pthread_self(), &cpu_clk) == 0);

    struct itimerspec its {};
    its.it_value            = iaq::ns_to_timespec(g_state.timer_origin_ns + 50000000ULL);
    its.it_interval.tv_sec  = 0;
    its.it_interval.tv_nsec = 50000000L;
    timer_settime(timer_id, TIMER_ABSTIME, &its, nullptr);

    ContextFilter filter;
    std::uint8_t last_sent_state = 0U;
    bool stage1_banner   = false;
    bool stage2a_banner  = false;
    bool stage2b_banner  = false;
    bool stage3_banner   = false;
    bool freeze_banner   = false;
    bool faults_injected = false;

    struct _pulse pulse {};
    for (std::uint32_t cyc = 1U; cyc <= g_cfg.max_cycles && g_state.running.load(); ++cyc) {
        const int rcvid = MsgReceivePulse(chid, &pulse, sizeof(pulse), nullptr);
        if (rcvid < 0 || pulse.code != iaq::kPulseCodeTimerTick) {
            --cyc;
            continue;
        }

        const std::uint64_t t_start   = ClockCycles();
        const double cpu_start_ms     = has_cpu_clk ? iaq::thread_cpu_ms(cpu_clk) : 0.0;
        g_state.current_cycle.store(cyc);

        // Print Baseline stage transitions and activate Stage 2a/2b stress dynamically.
        if (g_cfg.mode == iaq::RunMode::Baseline) {
            if (cyc == 1U && !stage1_banner) {
                std::printf("--- [STAGE 1: Cycles 1-40] CP1a Unsynchronized Ring-Buffer Data Race ---\n");
                stage1_banner = true;
            } else if (cyc == 41U && !stage2a_banner) {
                std::printf("--- [STAGE 2a: Cycles 41-70] CP1b Pure Priority Inversion (P=35, Lock Released Before IPC) ---\n");
                g_state.stress_active.store(true);
                stage2a_banner = true;
            } else if (cyc == 71U && !stage2b_banner) {
                std::printf("--- [STAGE 2b: Cycles 71-90] CP2b Pure IPC Blocking (Lock Held Across MsgSend, No Stress) ---\n");
                g_state.stress_active.store(false);
                stage2b_banner = true;
            } else if (cyc == 91U && !stage3_banner) {
                std::printf("--- [STAGE 3: Cycles 91-120] CP2a Nested-Lock Circular Deadlock ---\n");
                g_state.stress_active.store(false);
                stage3_banner = true;
            }
        } else if (cyc == 71U && !freeze_banner) {
            std::printf("[P1-SENSOR]   t=%6.1fms | #%03u [SIM] Injecting frozen sensor stream (SensorNotWorking test)...\n",
                        elapsed_ms(), cyc);
            freeze_banner = true;
        }

        // [DIAGRAM: Simulated Sensors -> Noise / Context Aware Filtering]
        const iaq::IaqSensorRecord raw = generate_simulated_sample(cyc);
        iaq::IaqSensorRecord filtered  = filter.apply(raw);

        // [DIAGRAM: (2) Pass Data -> Threshold Evaluation -> Compare last_sent_state]
        filtered.sensor_state = iaq::evaluate_iaq_cep_state(filtered);
        // Report only genuine Watchdog-detected faults (never hardcoded by cycle).
        const bool wd_fault   = g_state.watchdog_fault_flag.load(std::memory_order_acquire);
        filtered.sensor_fault = wd_fault ? 1U : 0U;

        const bool bypass_ring_lock = (g_cfg.mode == iaq::RunMode::Baseline && cyc <= 40U);
        const bool hold_ring_ipc    = (g_cfg.mode == iaq::RunMode::Baseline && cyc >= 71U && cyc <= 90U);

        // [DIAGRAM: (1) Write Data -> Ring-Buffer (Shared)]
        // Symmetric 5.5 ms Ring-Buffer write window across Baseline & Resolution (within 8.0 ms budget).
        if (bypass_ring_lock) {
            // CP1a: non-atomic split write without mutex, leaving a genuine partial/torn record window.
            const std::size_t next_slot = (g_state.ring_head + 1U) % kRingCapacity;
            volatile std::uint32_t* magic_ptr = &g_state.ring_buffer[next_slot].magic;
            *magic_ptr = iaq::kRecordMagicTorn;
            g_state.ring_buffer[next_slot].seq_num      = filtered.seq_num;
            g_state.ring_buffer[next_slot].timestamp_ns = filtered.timestamp_ns;
            g_state.ring_buffer[next_slot].temp_c       = filtered.temp_c;
            g_state.ring_buffer[next_slot].humidity_pct = filtered.humidity_pct;
            g_state.ring_buffer[next_slot].co2_ppm      = filtered.co2_ppm;
            std::atomic_thread_fence(std::memory_order_seq_cst);
            g_state.ring_head     = next_slot;
            g_state.ring_has_data = true;
            std::atomic_thread_fence(std::memory_order_seq_cst);

            iaq::busy_wait_ms(5.5);

            g_state.ring_buffer[next_slot].tvoc_mg_m3   = filtered.tvoc_mg_m3;
            g_state.ring_buffer[next_slot].pm25_ug_m3   = filtered.pm25_ug_m3;
            g_state.ring_buffer[next_slot].pm10_ug_m3   = filtered.pm10_ug_m3;
            g_state.ring_buffer[next_slot].sensor_state = filtered.sensor_state;
            g_state.ring_buffer[next_slot].sensor_fault = filtered.sensor_fault;
            std::atomic_thread_fence(std::memory_order_seq_cst);
            *magic_ptr = iaq::kRecordMagicValid;
            std::atomic_thread_fence(std::memory_order_seq_cst);
        } else {
            pthread_mutex_lock(&g_state.ring_mutex);
            const std::size_t next_slot = (g_state.ring_head + 1U) % kRingCapacity;
            g_state.ring_buffer[next_slot] = filtered;
            g_state.ring_head              = next_slot;
            g_state.ring_has_data          = true;

            iaq::busy_wait_ms(5.5);
            if (!hold_ring_ipc) {
                pthread_mutex_unlock(&g_state.ring_mutex);
            }
        }

        // [DIAGRAM: If State Flip -> MsgSendPulse() Anomaly Interrupts (Pass Status)]
        if (filtered.sensor_state != last_sent_state) {
            last_sent_state = filtered.sensor_state;
            MsgSendPulse(g_state.actuator_self_coid, iaq::kPrioActuatorWatchdog,
                         iaq::kPulseCodeStateChange, static_cast<int>(filtered.sensor_state));
        }

        // [DIAGRAM: (5) MsgSend() with CRC-32 & Token & seq_num -> Process 2]
        if (g_state.broker_coid >= 0) {
            iaq::IaqIpcMessage msg {};
            msg.hdr.msg_type      = iaq::IaqMsgType::Telemetry;
            msg.hdr.session_token = iaq::kValidSessionToken;
            msg.hdr.seq_num       = filtered.seq_num;
            msg.payload.record    = filtered;
            msg.hdr.crc32         = iaq::compute_crc32(&msg.payload.record, sizeof(msg.payload.record));
            (void)MsgSend(g_state.broker_coid, &msg, sizeof(msg), nullptr, 0);
        }

        if (hold_ring_ipc) {
            pthread_mutex_unlock(&g_state.ring_mutex);
        }

        const double resp_ms = iaq::cycles_to_ms(ClockCycles() - t_start);
        const double exec_ms = has_cpu_clk ? (iaq::thread_cpu_ms(cpu_clk) - cpu_start_ms) : resp_ms;
        iaq::safe_trace_log(1, "SENSOR_CYCLE");
        record_wcet_metric("sensor_node", cyc, resp_ms, iaq::kSensorPeriodMs,
                           false, false, filtered.sensor_state, wd_fault, exec_ms);

        if (cyc == 1U || cyc == 21U || cyc == 41U || cyc == 87U) {
            std::printf("[P1-SENSOR]   t=%6.1fms | #%03u T=%.1fC H=%.0f%% CO2=%.0f TVOC=%.2f PM2.5=%.1f PM10=%.1f -> State %u (%s) (C=%.2fms, R=%.2fms)\n",
                        elapsed_ms(), cyc,
                        filtered.temp_c, filtered.humidity_pct, filtered.co2_ppm,
                        filtered.tvoc_mg_m3, filtered.pm25_ug_m3, filtered.pm10_ug_m3,
                        static_cast<unsigned>(filtered.sensor_state),
                        iaq::state_to_label(filtered.sensor_state),
                        exec_ms, resp_ms);
            std::fflush(stdout);
        }

        if (g_cfg.inject_faults && !faults_injected && cyc == 10U) {
            run_p1_security_fault_probes(cyc);
            faults_injected = true;
        }
    }

    g_state.sensor_done.store(true);
    timer_delete(timer_id);
    ConnectDetach(coid);
    ChannelDestroy(chid);
    return nullptr;
}

// ============================================================================
// [DIAGRAM: Process 1 - actuator_ctrl (P=40, SCHED_FIFO) | MsgReceivePulse()]
// Receives state-flip pulses, updates Protected Alert State, and signals condvar.
// ============================================================================
void* actuator_pulse_rx_thread(void* /*arg*/) {
    iaq::pin_thread_to_cpu0();
    iaq::set_thread_rt_priority(pthread_self(), SCHED_FIFO, iaq::kPrioActuatorWatchdog,
                                "p1_act_rx", "[P1-ACTUATOR]");

    struct _pulse pulse {};
    while (g_state.running.load()) {
        const int rcvid = MsgReceivePulse(g_state.actuator_chid, &pulse, sizeof(pulse), nullptr);
        if (rcvid < 0) {
            if (!g_state.running.load()) {
                break;
            }
            continue;
        }
        if (pulse.code == iaq::kPulseCodeShutdown) {
            break;
        }
        if (pulse.code != iaq::kPulseCodeStateChange) {
            continue;
        }

        const std::uint8_t new_sensor_state = static_cast<std::uint8_t>(pulse.value.sival_int);
        const std::uint64_t t_start         = ClockCycles();

        // [DIAGRAM: Protected Alert State | pthread_mutex_lock()]
        pthread_mutex_lock(&g_state.alert_mutex);

        // Baseline-only CP2a fault injection (Cai & Chan, 2012): intentionally invert
        // lock acquisition order (alert_mutex -> ring_mutex) in Stage 3 to demonstrate
        // circular-wait deadlock. Resolution never acquires ring_mutex inside alert_mutex.
        if (g_cfg.mode == iaq::RunMode::Baseline && g_state.current_cycle.load() >= 91U) {
            g_state.act_holding_alert.store(true, std::memory_order_release);
            std::printf("[P1-ACTUATOR] [BASELINE_DEADLOCK] Holding alert_mutex -> sleeping 200ms before ring_mutex...\n");
            std::fflush(stdout);
            struct timespec dl_sleep {};
            dl_sleep.tv_sec  = 0;
            dl_sleep.tv_nsec = 200000000L; // Yield CPU 0 (> 150 ms Watchdog period) so Watchdog wakes and acquires ring_mutex.
            nanosleep(&dl_sleep, nullptr);
            g_state.act_attempting_deadlock.store(true);
            pthread_mutex_lock(&g_state.ring_mutex); // Circular wait with Watchdog.
            pthread_mutex_unlock(&g_state.ring_mutex);
            g_state.act_holding_alert.store(false, std::memory_order_release);
        }

        g_state.sensor_state    = new_sensor_state;
        g_state.effective_state = g_state.sensor_fault ? 2U : g_state.sensor_state;
        g_state.pending_action  = true;
        g_state.trigger_cycles  = t_start;

        // [DIAGRAM: Protected Alert State | pthread_cond_signal() -> pthread_mutex_unlock()]
        pthread_cond_signal(&g_state.alert_cond);
        pthread_mutex_unlock(&g_state.alert_mutex);
    }
    return nullptr;
}

// ============================================================================
// [DIAGRAM: Process 1 - actuator_ctrl | pthread_cond_wait() -> Actuator Execution]
// Drives Fresh-Air Dampers, Exhaust Fans, and Local Alarm, then logs WCET & Resp.
// ============================================================================
void* actuator_executor_thread(void* /*arg*/) {
    iaq::pin_thread_to_cpu0();
    iaq::set_thread_rt_priority(pthread_self(), SCHED_FIFO, iaq::kPrioActuatorWatchdog,
                                "p1_act_exec", "[P1-ACTUATOR]");

    clockid_t cpu_clk {};
    const bool has_cpu_clk = (pthread_getcpuclockid(pthread_self(), &cpu_clk) == 0);

    while (g_state.running.load()) {
        pthread_mutex_lock(&g_state.alert_mutex);
        while (!g_state.pending_action && g_state.running.load()) {
            pthread_cond_wait(&g_state.alert_cond, &g_state.alert_mutex);
        }
        if (!g_state.running.load() && !g_state.pending_action) {
            pthread_mutex_unlock(&g_state.alert_mutex);
            break;
        }

        const double cpu_start_ms    = has_cpu_clk ? iaq::thread_cpu_ms(cpu_clk) : 0.0;
        const std::uint8_t eff_state = g_state.effective_state;
        const bool fault             = g_state.sensor_fault;
        const std::uint64_t t_trig   = g_state.trigger_cycles;
        g_state.pending_action       = false;
        pthread_mutex_unlock(&g_state.alert_mutex);

        // Simulate deterministic actuator I/O update within C=3 ms budget.
        iaq::busy_wait_ms(0.25);
        const double resp_ms = iaq::cycles_to_ms(ClockCycles() - t_trig);
        const double exec_ms = has_cpu_clk ? (iaq::thread_cpu_ms(cpu_clk) - cpu_start_ms) : resp_ms;
        const bool missed    = (resp_ms > iaq::kHardActuatorDeadMs);
        const char* badge    = missed ? "[DEADLINE MISSED!]" : "[PASS]";

        if (fault) {
            std::printf("[P1-ACTUATOR] State 2 (CRITICAL RISK) -> FAIL-SAFE: Damper FULL OPEN, Fan HIGH, Local Alarm ON (Sensor Fault) | Response=%.2fms (D=%.1fms) %s\n",
                        resp_ms, iaq::kHardActuatorDeadMs, badge);
        } else if (eff_state == 0U) {
            std::printf("[P1-ACTUATOR] State 0 (NORMAL) -> Damper CLOSED, Exhaust Fan OFF, Local Alarm OFF | Response=%.2fms (D=%.1fms) %s\n",
                        resp_ms, iaq::kHardActuatorDeadMs, badge);
        } else if (eff_state == 1U) {
            std::printf("[P1-ACTUATOR] State 1 (LEVEL-1 RISK) -> Fresh-Air Damper OPEN (50%%), Exhaust Fan LOW, Alarm OFF | Response=%.2fms (D=%.1fms) %s\n",
                        resp_ms, iaq::kHardActuatorDeadMs, badge);
        } else {
            std::printf("[P1-ACTUATOR] State 2 (CRITICAL RISK) -> Damper FULL OPEN, Exhaust Fan HIGH, Local Alarm ON | Response=%.2fms (D=%.1fms) %s\n",
                        resp_ms, iaq::kHardActuatorDeadMs, badge);
        }
        std::fflush(stdout);

        iaq::safe_trace_log(2, missed ? "ACTUATOR_MISS" : "ACTUATOR_OK");
        record_wcet_metric("actuator_ctrl", g_state.current_cycle.load(),
                           resp_ms, iaq::kHardActuatorDeadMs, true, false, eff_state, fault, exec_ms);
    }
    return nullptr;
}

// ============================================================================
// [DIAGRAM: Process 1 - Watchdog (P=40, SCHED_FIFO) | 150ms Trigger]
// Checks Ring-Buffer integrity & both SensorNotWorking liveness rules every 150 ms.
// ============================================================================
void* watchdog_thread(void* /*arg*/) {
    iaq::pin_thread_to_cpu0();
    iaq::set_thread_rt_priority(pthread_self(), SCHED_FIFO, iaq::kPrioActuatorWatchdog,
                                "p1_watchdog", "[P1-WATCHDOG]");

    const int chid = ChannelCreate(0);
    const int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);

    struct sigevent sev {};
    SIGEV_PULSE_INIT(&sev, coid, iaq::kPrioActuatorWatchdog, iaq::kPulseCodeTimerTick, 0);

    timer_t timer_id {};
    timer_create(CLOCK_MONOTONIC, &sev, &timer_id);

    // Offset +2.5 ms after every 3rd 50 ms sensor_node tick so Watchdog genuinely
    // contends with sensor_node's 5.5 ms Ring-Buffer write/critical-section window.
    struct itimerspec its {};
    its.it_value            = iaq::ns_to_timespec(g_state.timer_origin_ns + 152500000ULL);
    its.it_interval.tv_sec  = 0;
    its.it_interval.tv_nsec = 150000000L;
    timer_settime(timer_id, TIMER_ABSTIME, &its, nullptr);

    iaq::IaqSensorRecord prev_checked {};
    bool have_prev        = false;
    bool prev_fault       = false;
    bool first_ok_printed = false;

    struct _pulse pulse {};
    while (g_state.running.load() && !g_state.sensor_done.load()) {
        const int rcvid = MsgReceivePulse(chid, &pulse, sizeof(pulse), nullptr);
        if (!g_state.running.load() || g_state.sensor_done.load()) {
            break;
        }
        if (rcvid < 0 || pulse.code != iaq::kPulseCodeTimerTick) {
            continue;
        }

        const std::uint64_t t_wake = ClockCycles();
        const std::uint64_t now_ns = iaq::monotonic_now_ns();
        const std::uint32_t cyc    = g_state.current_cycle.load();
        const bool bypass_ring_lock =
            (g_cfg.mode == iaq::RunMode::Baseline && cyc >= 1U && cyc <= 40U);

        // [DIAGRAM: Watchdog | (1) Read & Compare Data from Ring-Buffer]
        if (!bypass_ring_lock) {
            pthread_mutex_lock(&g_state.ring_mutex);
        }

        // Baseline Stage 3 (CP2a): hold ring_mutex and acquire alert_mutex (deadlock with actuator_pulse_rx).
        if (g_cfg.mode == iaq::RunMode::Baseline && cyc >= 91U) {
            if (g_state.act_holding_alert.load(std::memory_order_acquire)) {
                g_state.wd_attempting_deadlock.store(true);
                std::printf("[P1-WATCHDOG] [BASELINE_DEADLOCK] Holding ring_mutex -> waiting for alert_mutex...\n");
                std::fflush(stdout);
            }
            pthread_mutex_lock(&g_state.alert_mutex);
            pthread_mutex_unlock(&g_state.alert_mutex);
        }

        std::atomic_thread_fence(std::memory_order_acquire);
        const bool has_data = g_state.ring_has_data;
        const iaq::IaqSensorRecord latest =
            has_data ? g_state.ring_buffer[g_state.ring_head] : iaq::IaqSensorRecord{};

        if (!bypass_ring_lock) {
            pthread_mutex_unlock(&g_state.ring_mutex);
        }

        if (!has_data) {
            continue;
        }

        // Check for CP1a unsynchronized Ring-Buffer torn read.
        if (latest.magic != iaq::kRecordMagicValid) {
            const double resp_ms = iaq::cycles_to_ms(ClockCycles() - t_wake);
            pthread_mutex_lock(&g_state.alert_mutex);
            const std::uint8_t eff_state = g_state.effective_state;
            const bool fault             = g_state.sensor_fault;
            pthread_mutex_unlock(&g_state.alert_mutex);
            std::printf("[P1-WATCHDOG] t=%6.1fms | [DATA RACE DETECTED] Torn/corrupted Ring-Buffer read! magic=0x%08X\n",
                        elapsed_ms(), latest.magic);
            std::fflush(stdout);
            record_wcet_metric("watchdog", cyc, resp_ms, iaq::kHardActuatorDeadMs,
                               true, true, eff_state, fault);
            continue;
        }

        // [DIAGRAM: Watchdog | (2) Update New Data -> Fault? (SensorNotWorking)]
        // Rule 1: Equal 6-axis measurements across consecutive checks.
        // Rule 2: Stale / no-new-measurement timeout (seq_num unchanged or timestamp > 300 ms old).
        bool is_frozen = false;
        if (have_prev) {
            const bool equal_readings =
                (latest.seq_num != prev_checked.seq_num &&
                 latest.temp_c == prev_checked.temp_c &&
                 latest.humidity_pct == prev_checked.humidity_pct &&
                 latest.co2_ppm == prev_checked.co2_ppm &&
                 latest.tvoc_mg_m3 == prev_checked.tvoc_mg_m3 &&
                 latest.pm25_ug_m3 == prev_checked.pm25_ug_m3 &&
                 latest.pm10_ug_m3 == prev_checked.pm10_ug_m3);
            const bool stale_timeout =
                (latest.seq_num == prev_checked.seq_num) ||
                (now_ns > latest.timestamp_ns &&
                 (now_ns - latest.timestamp_ns) > iaq::kWatchdogStaleTimeoutNs);
            is_frozen = (equal_readings || stale_timeout);
        }
        prev_checked = latest;
        have_prev    = true;

        // [DIAGRAM: Watchdog | (3) Update Status -> Protected Alert State]
        pthread_mutex_lock(&g_state.alert_mutex);
        g_state.sensor_fault    = is_frozen;
        g_state.effective_state = is_frozen ? 2U : g_state.sensor_state;
        g_state.watchdog_fault_flag.store(is_frozen, std::memory_order_release);
        const std::uint8_t eff_state = g_state.effective_state;
        const bool fault_changed     = (is_frozen != prev_fault);
        if (fault_changed) {
            g_state.pending_action = true;
            g_state.trigger_cycles = t_wake;
            pthread_cond_signal(&g_state.alert_cond);
        }
        pthread_mutex_unlock(&g_state.alert_mutex);

        const double resp_ms = iaq::cycles_to_ms(ClockCycles() - t_wake);
        const bool missed    = (resp_ms > iaq::kHardActuatorDeadMs);
        const char* badge    = missed ? "[DEADLINE MISSED!]" : "[PASS]";

        if (is_frozen && !prev_fault) {
            std::printf("[P1-WATCHDOG] t=%6.1fms | Liveness=FROZEN (SensorNotWorking!) | Response=%.2fms (D=%.1fms) %s\n",
                        elapsed_ms(), resp_ms, iaq::kHardActuatorDeadMs, badge);
            std::fflush(stdout);
        } else if (!is_frozen && prev_fault) {
            std::printf("[P1-WATCHDOG] t=%6.1fms | Liveness=RECOVERED (Normal resumed) | Response=%.2fms (D=%.1fms) %s\n",
                        elapsed_ms(), resp_ms, iaq::kHardActuatorDeadMs, badge);
            std::fflush(stdout);
        } else if (!first_ok_printed || missed) {
            std::printf("[P1-WATCHDOG] t=%6.1fms | Liveness=OK | Response=%.2fms (D=%.1fms) %s\n",
                        elapsed_ms(), resp_ms, iaq::kHardActuatorDeadMs, badge);
            std::fflush(stdout);
            first_ok_printed = true;
        }

        prev_fault = is_frozen;
        iaq::safe_trace_log(3, missed ? "WD_MISS" : "WD_OK");
        record_wcet_metric("watchdog", cyc, resp_ms, iaq::kHardActuatorDeadMs,
                           true, false, eff_state, is_frozen);
    }

    timer_delete(timer_id);
    ConnectDetach(coid);
    ChannelDestroy(chid);
    return nullptr;
}

// ============================================================================
// [DIAGRAM: SIL Stress & Deadlock Observer]
// CPU-load stress thread (P=35) and Baseline Stage 3 mutex-deadlock verifier.
// ============================================================================
void* cpu_stress_thread(void* /*arg*/) {
    iaq::pin_thread_to_cpu0();
    iaq::set_thread_rt_priority(pthread_self(), SCHED_FIFO, iaq::kPrioCpuStress,
                                "p1_stress", "[P1-STRESS]");
    std::printf("[P1-STRESS]   Started CPU stress thread (P=%d, SCHED_FIFO) on CPU 0.\n",
                iaq::kPrioCpuStress);
    std::fflush(stdout);

    std::uint64_t next_wake_ns = g_state.timer_origin_ns + 1500000ULL;
    while (g_state.running.load() && !g_state.sensor_done.load()) {
        const struct timespec wake_ts = iaq::ns_to_timespec(next_wake_ns);
        (void)clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &wake_ts, nullptr);
        next_wake_ns += 37500000ULL; // 37.5 ms fixed period (12 ms busy / 25.5 ms rest; 150 ms / 4 = 37.5 ms)
        if (!g_state.running.load() || g_state.sensor_done.load()) {
            break;
        }
        if (g_state.stress_active.load()) {
            iaq::busy_wait_ms(12.0);
        }
    }
    return nullptr;
}

bool observe_and_confirm_deadlock() {
    struct timespec obs {};
    obs.tv_sec  = 1;
    obs.tv_nsec = 500000000L; // 1.5 s observation window for pidin / .kev capture.
    nanosleep(&obs, nullptr);

    const int rc_ring  = pthread_mutex_trylock(&g_state.ring_mutex);
    const int rc_alert = pthread_mutex_trylock(&g_state.alert_mutex);

    if (rc_ring == EBUSY && rc_alert == EBUSY) {
        g_state.deadlock_confirmed.store(true);
        pthread_mutex_lock(&g_state.stats_mutex);
        g_state.deadlock_events++;
        pthread_mutex_unlock(&g_state.stats_mutex);
        std::printf("[P1-SUPERVISOR] [DEADLOCK CONFIRMED] Watchdog & actuator_ctrl stalled in MUTEX deadlock for 1500.0ms!\n");
        std::fflush(stdout);
        return true;
    }

    if (rc_ring == 0) {
        pthread_mutex_unlock(&g_state.ring_mutex);
    }
    if (rc_alert == 0) {
        pthread_mutex_unlock(&g_state.alert_mutex);
    }
    std::printf("[P1-SUPERVISOR] [WARN] Deadlock observation window elapsed without both mutexes remaining EBUSY (ring=%d, alert=%d).\n",
                rc_ring, rc_alert);
    std::fflush(stdout);
    return false;
}

} // namespace

// ============================================================================
// [DIAGRAM: Process 1 | main() Supervisor & Lifecycle]
// ============================================================================
int main(int argc, char* argv[]) {
    // [MAIN STEP 1 | DIAGRAM: Initialization] Parse CLI --mode (baseline|resolution) and flags.
    if (!parse_args(argc, argv, g_cfg)) {
        return 1;
    }

    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    g_state.t0_ns = iaq::monotonic_now_ns();
    (void)mkdir("traces", 0755);
    g_state.csv_file = std::fopen(g_cfg.csv_path.c_str(), "w");
    if (g_state.csv_file != nullptr) {
        std::fprintf(g_state.csv_file,
                     "cycle,timestamp_ns,mode,thread,response_ms,deadline_ms,deadline_miss,torn_read,state,fault\n");
    }

    std::printf("=================================================================\n");
    std::printf(" Process 1 (sensor_node + actuator_ctrl + Watchdog) Starting\n");
    if (g_cfg.mode == iaq::RunMode::Resolution) {
        std::printf(" Mode: QNX RESOLUTION (PTHREAD_PRIO_INHERIT + Strict Lock Order)\n");
        std::printf(" Stress Thread (P=35): ENABLED | Cycles: %u | CSV: %s\n",
                    g_cfg.max_cycles, g_cfg.csv_path.c_str());
    } else {
        std::printf(" Mode: BASELINE (Fault Suite: Race -> PI -> IPC Block -> Deadlock)\n");
        std::printf(" Stress Thread (P=35): STAGED | Cycles: %u | CSV: %s\n",
                    g_cfg.max_cycles, g_cfg.csv_path.c_str());
    }
    std::printf("=================================================================\n");
    std::fflush(stdout);

    // [MAIN STEP 2 | DIAGRAM: Ring-Buffer (Shared) & Protected Alert State] Initialize RT mutexes & condvar.
    const bool use_prio_inherit = (g_cfg.mode == iaq::RunMode::Resolution);
    iaq::init_rt_mutex(&g_state.ring_mutex, use_prio_inherit);
    iaq::init_rt_mutex(&g_state.alert_mutex, use_prio_inherit);
    pthread_mutex_init(&g_state.stats_mutex, nullptr);
    pthread_cond_init(&g_state.alert_cond, nullptr);

    // [MAIN STEP 3 | DIAGRAM: Process 1 - sensor_node | name_open()] Connect to "iaq_security_broker".
    g_state.broker_coid = name_open(iaq::kBrokerChannelName, 0);
    if (g_state.broker_coid < 0) {
        std::printf("[P1-SENSOR]   [ERROR] name_open(\"%s\") failed: %s (Start p2_ipc_security_broker first!)\n",
                    iaq::kBrokerChannelName, std::strerror(errno));
        return 1;
    }
    std::printf("[P1-SENSOR]   Connected to Process 2 ('%s').\n", iaq::kBrokerChannelName);
    std::fflush(stdout);

    // Create internal pulse channel for sensor_node -> actuator_ctrl MsgSendPulse().
    g_state.actuator_chid      = ChannelCreate(0);
    g_state.actuator_self_coid = ConnectAttach(0, 0, g_state.actuator_chid, _NTO_SIDE_CHANNEL, 0);

    if (g_cfg.mode == iaq::RunMode::Resolution) {
        g_state.stress_active.store(true);
    }

    // [MAIN STEP 4 | DIAGRAM: actuator_ctrl (P=40) + Watchdog (P=40) + cpu_stress (P=35) + sensor_node (P=30)]
    g_state.timer_origin_ns = iaq::monotonic_now_ns() + 20000000ULL;
    pthread_t tid_act_exec {}, tid_act_rx {}, tid_wd {}, tid_stress {}, tid_sensor {};
    pthread_create(&tid_act_exec, nullptr, actuator_executor_thread, nullptr);
    pthread_create(&tid_act_rx,   nullptr, actuator_pulse_rx_thread, nullptr);
    pthread_create(&tid_wd,       nullptr, watchdog_thread,          nullptr);
    pthread_create(&tid_stress,   nullptr, cpu_stress_thread,        nullptr);
    pthread_create(&tid_sensor,   nullptr, sensor_node_thread,       nullptr);

    // Supervise sensor_node completion or Baseline Stage 3 circular deadlock.
    struct timespec poll_ts {};
    poll_ts.tv_sec  = 0;
    poll_ts.tv_nsec = 20000000L; // 20 ms
    while (g_state.running.load() && !g_state.sensor_done.load()) {
        if (g_cfg.mode == iaq::RunMode::Baseline &&
            g_state.current_cycle.load() >= 91U &&
            g_state.wd_attempting_deadlock.load() &&
            g_state.act_attempting_deadlock.load()) {
            if (observe_and_confirm_deadlock()) {
                break;
            }
        }
        nanosleep(&poll_ts, nullptr);
    }

    g_state.running.store(false);
    if (!g_state.deadlock_confirmed.load()) {
        pthread_join(tid_sensor, nullptr);
    } else {
        // In Baseline Stage 3 deadlock, sensor_node may be blocked on ring_mutex while
        // Watchdog holds ring_mutex and actuator_ctrl holds alert_mutex.
        pthread_detach(tid_sensor);
    }

    // [MAIN STEP 5 | DIAGRAM: If Shut Down -> name_close()] Wake non-deadlocked threads and print summary.
    if (!g_state.deadlock_confirmed.load()) {
        pthread_mutex_lock(&g_state.alert_mutex);
        pthread_cond_broadcast(&g_state.alert_cond);
        pthread_mutex_unlock(&g_state.alert_mutex);

        MsgSendPulse(g_state.actuator_self_coid, iaq::kPrioActuatorWatchdog,
                     iaq::kPulseCodeShutdown, 0);

        pthread_join(tid_stress,   nullptr);
        pthread_join(tid_wd,       nullptr);
        pthread_join(tid_act_rx,   nullptr);
        pthread_join(tid_act_exec, nullptr);
    } else {
        pthread_join(tid_stress, nullptr);
    }

    std::printf("\n===================== PROCESS 1 TIMING SUMMARY =====================\n");
    std::printf(" Mode                   : %s\n", iaq::mode_to_string(g_cfg.mode));
    std::printf(" Max sensor_node WCET   : %.2f ms (CPU Exec Budget: %.1f ms)\n",
                g_state.max_sensor_exec_ms, iaq::kSensorBudgetMs);
    std::printf(" Max sensor_node Resp.  : %.2f ms (Deadline: %.1f ms, incl. P=35 preemption)\n",
                g_state.max_sensor_resp_ms, iaq::kSensorPeriodMs);
    std::printf(" Max actuator_ctrl WCET : %.2f ms (CPU Exec Budget: %.1f ms)\n",
                g_state.max_actuator_exec_ms, iaq::kActuatorBudgetMs);
    std::printf(" Max actuator_ctrl Resp.: %.2f ms (Deadline: %.1f ms)\n",
                g_state.max_actuator_resp_ms, iaq::kHardActuatorDeadMs);
    std::printf(" Max Watchdog Response  : %.2f ms (Deadline: %.1f ms)\n",
                g_state.max_watchdog_resp_ms, iaq::kHardActuatorDeadMs);
    std::printf(" Actuator Triggers      : %u\n", g_state.actuator_triggers);
    std::printf(" Hard Deadline Misses   : %u\n", g_state.hard_misses);
    std::printf(" Data Race Torn Reads   : %u\n", g_state.torn_reads);
    std::printf(" Deadlock Events        : %u%s\n",
                g_state.deadlock_events,
                (g_state.deadlock_events > 0U) ? " (Circular wait observed)" : "");
    std::printf("====================================================================\n");
    std::printf("[P1-SENSOR]   Shutting down -> timer_delete() & name_close() complete.\n");
    std::fflush(stdout);

    if (g_state.csv_file != nullptr) {
        std::fflush(g_state.csv_file);
        std::fclose(g_state.csv_file);
    }

    // Notify Process 2 (which in turn drains and notifies Process 3) to shut down cleanly.
    if (g_state.broker_coid >= 0) {
        iaq::IaqIpcMessage shut_msg {};
        shut_msg.hdr.msg_type      = iaq::IaqMsgType::Shutdown;
        shut_msg.hdr.session_token = iaq::kValidSessionToken;
        if (MsgSend(g_state.broker_coid, &shut_msg, sizeof(shut_msg), nullptr, 0) == 0) {
            std::printf("[P1-SENSOR]   Notified Process 2 to shut down cleanly.\n");
        } else {
            std::printf("[P1-SENSOR]   [WARN] Shutdown notify to Process 2 failed: %s\n",
                        std::strerror(errno));
        }
        std::fflush(stdout);
    }

    name_close(g_state.broker_coid);
    ConnectDetach(g_state.actuator_self_coid);
    ChannelDestroy(g_state.actuator_chid);

    if (g_state.deadlock_confirmed.load()) {
        // Exit immediately so deadlocked threads in Baseline Stage 3 do not hang process exit.
        _exit(0);
    }
    return 0;
}
