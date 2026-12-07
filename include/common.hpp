#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>

#ifdef __QNX__
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/siginfo.h>
#include <sys/syspage.h>
#include <sys/trace.h>
#include <time.h>
#include <unistd.h>
#endif // __QNX__

// ============================================================================
// [DIAGRAM: Shared Contract | IPC, Security, CEP Rules & Timing Helpers]
// Single shared header for Process 1, Process 2, Process 3, and Host OS.
// ============================================================================

namespace iaq {

// ============================================================================
// [DIAGRAM: Shared Contract | Channel, Token & Real-Time Timing Constants]
// Matches Report Table 1.4.1 (Ti, Ci, Di, Pi) and VirtualBox NAT Adapter 2.
// ============================================================================
constexpr const char*   kBrokerChannelName = "iaq_security_broker";
constexpr std::uint32_t kValidSessionToken = 0x514E5838U; // "QNX8"
constexpr const char*   kDefaultHostIp     = "10.0.2.2";
constexpr std::uint16_t kDefaultHostPort   = 9000U;

// Magic markers used in Process 1 Ring-Buffer to detect unsynchronized torn reads.
constexpr std::uint32_t kRecordMagicValid = 0x5A415131U; // "ZAQ1"
constexpr std::uint32_t kRecordMagicTorn  = 0xDEADBEEFU; // Torn-write marker in Baseline CP1a

// Real-time task timing parameters (Report Table 1.4.1).
constexpr double        kSensorPeriodMs        = 50.0;
constexpr double        kSensorBudgetMs        = 8.0;
constexpr double        kWatchdogPeriodMs      = 150.0;
constexpr double        kActuatorBudgetMs      = 3.0;
constexpr double        kHardActuatorDeadMs    = 10.0;
constexpr double        kBrokerBudgetMs        = 10.0;
constexpr double        kBrokerDeadMs          = 50.0;
constexpr double        kClientPeriodMs        = 500.0;
constexpr double        kClientBudgetMs        = 40.0;
constexpr std::uint64_t kWatchdogStaleTimeoutNs = 300000000ULL; // 300 ms (2x Watchdog period)

constexpr int           kPrioActuatorWatchdog  = 40; // SCHED_FIFO
constexpr int           kPrioCpuStress         = 35; // SCHED_FIFO (CP1b priority inversion slot)
constexpr int           kPrioSensorNode        = 30; // SCHED_FIFO
constexpr int           kPrioSecurityBroker    = 20; // SCHED_FIFO
constexpr int           kPrioTelemetryClient   = 10; // SCHED_RR
constexpr std::uint32_t kBatchSize             = 10U; // 10 samples * 50 ms = 500 ms window

// ============================================================================
// [DIAGRAM: Process 2 - ipc_security_broker | Message Type & Mode Enums]
// ============================================================================
enum class RunMode : std::uint8_t {
    Resolution = 0U,
    Baseline   = 1U
};

enum class IaqMsgType : std::uint32_t {
    Subscribe = 1U, // MSG_TYPE_SUBSCRIBE
    Telemetry = 2U, // MSG_TYPE_TELEMETRY
    Fetch     = 3U, // MSG_TYPE_FETCH
    Shutdown  = 4U  // MSG_TYPE_SHUTDOWN (Process 1 -> Process 2 graceful cascade)
};

// ============================================================================
// [DIAGRAM: Process 1 -> Ring-Buffer -> Process 2 -> Process 3 | Data Payloads]
// ============================================================================
struct IaqSensorRecord {
    std::uint32_t magic;        // kRecordMagicValid when atomic; kRecordMagicTorn if torn
    std::uint32_t seq_num;      // Monotonic sequence counter for anti-replay
    std::uint64_t timestamp_ns; // CLOCK_MONOTONIC timestamp in nanoseconds
    float temp_c;               // SHT31 Temperature (deg C)
    float humidity_pct;         // SHT31 Humidity (% RH)
    float co2_ppm;              // SCD41 CO2 (ppm)
    float tvoc_mg_m3;           // SGP30 TVOC (mg/m3)
    float pm25_ug_m3;           // SPS30 PM2.5 (ug/m3)
    float pm10_ug_m3;           // SPS30 PM10 (ug/m3)
    std::uint8_t sensor_state;  // 0 = NORMAL, 1 = LEVEL-1 RISK, 2 = CRITICAL RISK
    std::uint8_t sensor_fault;  // 0 = OK, 1 = SensorNotWorking
    std::uint8_t reserved[2];
};

static_assert(std::is_trivially_copyable_v<IaqSensorRecord>,
              "IaqSensorRecord must be trivially copyable for QNX MsgSend.");

// ============================================================================
// [DIAGRAM: Process 3 | Data Aggregation -> JSON/UDP Send (10.0.2.2)]
// ============================================================================
struct IaqAggregatedBatch {
    std::uint32_t batch_id;
    std::uint32_t samples;
    double avg_temp;
    double avg_hum;
    double avg_co2;
    double avg_tvoc;
    double avg_pm25;
    double avg_pm10;
    std::uint8_t max_state;
    std::uint8_t sensor_fault;
};

struct IaqMsgHeader {
    IaqMsgType    msg_type;
    std::uint32_t session_token;
    std::uint32_t seq_num;
    std::uint32_t crc32;
};

// ============================================================================
// [DIAGRAM: Process 2 | Security Validation | CRC-32 Check]
// Computes IEEE 802.3 CRC-32 checksum over arbitrary byte buffers.
// ============================================================================
inline std::uint32_t compute_crc32(const void* data, std::size_t len) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= static_cast<std::uint32_t>(bytes[i]);
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = (crc & 1U) ? 0xEDB88320U : 0U;
            crc = (crc >> 1U) ^ mask;
        }
    }
    return ~crc;
}

// ============================================================================
// [DIAGRAM: Process 1 - sensor_node | Threshold Evaluation (Appendix B.1 / Report B.2)]
// Evaluates all 20 active threshold rules from Table IV of Rosa-Bilbao et al. (2025)
// / Report Appendix B.2; the remaining 2 SensorNotWorking liveness rules run in
// watchdog_thread. Returns 0 = NORMAL, 1 = LEVEL-1 RISK, 2 = CRITICAL RISK.
// ============================================================================
inline std::uint8_t evaluate_iaq_cep_state(const IaqSensorRecord& r) {
    std::uint8_t state = 0U;
    auto elevate = [&state](std::uint8_t candidate) {
        if (candidate > state) {
            state = candidate;
        }
    };

    // SPS30: ParticulateMatter25Normal / ParticulateMatter25Risk.
    if (r.pm25_ug_m3 > 15.0F) {
        elevate(2U);
    }

    // SPS30: ParticulateMatter10Normal / ParticulateMatter10Risk.
    if (r.pm10_ug_m3 > 50.0F) {
        elevate(2U);
    }

    // SCD41: NormalCO2 / Level1RiskCO2 / Level2RiskCO2.
    if (r.co2_ppm >= 2000.0F) {
        elevate(2U);
    } else if (r.co2_ppm >= 1000.0F) {
        elevate(1U);
    }

    // SGP30: NormalVOC / Level1RiskVOC..Level5RiskVOC.
    if (r.tvoc_mg_m3 > 1.0F) {
        // Covers Level2RiskVOC (>1..3), Level3RiskVOC (>3..10), Level4RiskVOC (>10..25), Level5RiskVOC (>25).
        elevate(2U);
    } else if (r.tvoc_mg_m3 > 0.3F) {
        elevate(1U);
    }

    // SHT31 Temperature: NormalTemperature / Level1RiskTemperature..Level3RiskTemperature.
    if (r.temp_c > 30.0F) {
        // Covers Level2RiskTemperature (>30..35) and Level3RiskTemperature (>35).
        elevate(2U);
    } else if (r.temp_c > 26.0F) {
        elevate(1U);
    }

    // SHT31 Humidity: NormalHumidity / Level1RiskHumidity (<40%) / Level2RiskHumidity (>60%).
    if (r.humidity_pct > 60.0F) {
        elevate(2U);
    } else if (r.humidity_pct < 40.0F) {
        elevate(1U);
    }

    return state;
}

inline const char* state_to_label(std::uint8_t state) {
    switch (state) {
        case 0U:  return "NORMAL";
        case 1U:  return "LEVEL-1 RISK";
        default:  return "CRITICAL RISK";
    }
}

inline const char* mode_to_string(RunMode mode) {
    return (mode == RunMode::Resolution) ? "resolution" : "baseline";
}

inline bool parse_mode_string(const std::string& val, RunMode& out_mode) {
    if (val == "resolution") {
        out_mode = RunMode::Resolution;
        return true;
    }
    if (val == "baseline") {
        out_mode = RunMode::Baseline;
        return true;
    }
    return false;
}

// Formats the 10-sample aggregated batch as compact JSON matching README_OUTPUT.md.
inline std::string format_batch_json(const IaqAggregatedBatch& b) {
    char buf[512];
    std::snprintf(
        buf, sizeof(buf),
        "{\"batch_id\":%u,\"samples\":%u,\"avg_temp\":%.2f,\"avg_hum\":%.1f,"
        "\"avg_co2\":%.1f,\"avg_tvoc\":%.3f,\"avg_pm25\":%.2f,\"avg_pm10\":%.2f,"
        "\"max_state\":%u,\"sensor_fault\":%u}",
        b.batch_id, b.samples, b.avg_temp, b.avg_hum,
        b.avg_co2, b.avg_tvoc, b.avg_pm25, b.avg_pm10,
        static_cast<unsigned>(b.max_state),
        static_cast<unsigned>(b.sensor_fault));
    return std::string(buf);
}

#ifdef __QNX__

// ============================================================================
// [DIAGRAM: Process 1 <-> Process 2 <-> Process 3 | QNX Pulses & IPC Message]
// ============================================================================
constexpr std::int8_t kPulseCodeTimerTick    = _PULSE_CODE_MINAVAIL + 0;
constexpr std::int8_t kPulseCodeStateChange  = _PULSE_CODE_MINAVAIL + 1;
constexpr std::int8_t kPulseCodeNewTelemetry = _PULSE_CODE_MINAVAIL + 2;
constexpr std::int8_t kPulseCodeShutdown     = _PULSE_CODE_MINAVAIL + 3;

struct IaqSubscribePayload {
    struct sigevent telemetry_event; // Delivered on verified telemetry (kPulseCodeNewTelemetry)
    struct sigevent shutdown_event;  // Delivered when Process 2 shuts down (kPulseCodeShutdown)
};

struct IaqIpcMessage {
    IaqMsgHeader hdr;
    union {
        IaqSubscribePayload subscribe;
        IaqSensorRecord     record;
    } payload;
};

static_assert(std::is_trivially_copyable_v<IaqIpcMessage>,
              "IaqIpcMessage must be trivially copyable for QNX MsgSend.");

// ============================================================================
// [DIAGRAM: QNX Neutrino RTOS | Clocks, CPU Pinning, Scheduling & Trace Helpers]
// ============================================================================

// Returns CLOCK_MONOTONIC time in nanoseconds.
inline std::uint64_t monotonic_now_ns() {
    struct timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ULL +
           static_cast<std::uint64_t>(ts.tv_nsec);
}

// Converts nanoseconds to POSIX struct timespec.
inline struct timespec ns_to_timespec(std::uint64_t ns) {
    struct timespec ts {};
    ts.tv_sec  = static_cast<time_t>(ns / 1000000000ULL);
    ts.tv_nsec = static_cast<long>(ns % 1000000000ULL);
    return ts;
}

// Reads per-thread CPU execution time in milliseconds using pthread_getcpuclockid().
inline double thread_cpu_ms(clockid_t cpu_clk) {
    struct timespec ts {};
    if (clock_gettime(cpu_clk, &ts) != 0) {
        return 0.0;
    }
    return static_cast<double>(ts.tv_sec) * 1000.0 +
           static_cast<double>(ts.tv_nsec) / 1000000.0;
}

// Converts ClockCycles() delta to milliseconds using QNX syspage frequency.
inline double cycles_to_ms(std::uint64_t delta_cycles) {
    const std::uint64_t cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    if (cps == 0ULL) {
        return 0.0;
    }
    return (static_cast<double>(delta_cycles) * 1000.0) / static_cast<double>(cps);
}

// Deterministic CPU-time busy-wait using per-thread CPU clock + 0.1 ms ClockCycles() slices
// so preempted threads consume their full CPU execution budget without kernel-call flooding.
inline void busy_wait_ms(double ms) {
    if (ms <= 0.0) {
        return;
    }
    const std::uint64_t cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    if (cps == 0ULL) {
        return;
    }

    clockid_t cpu_clk {};
    if (pthread_getcpuclockid(pthread_self(), &cpu_clk) == 0) {
        const double start_cpu_ms = thread_cpu_ms(cpu_clk);
        const double slice_ms     = std::min(ms, 0.1);
        const std::uint64_t slice_cycles =
            static_cast<std::uint64_t>((slice_ms / 1000.0) * static_cast<double>(cps));
        while ((thread_cpu_ms(cpu_clk) - start_cpu_ms) < ms) {
            const std::uint64_t slice_target = ClockCycles() + slice_cycles;
            while (ClockCycles() < slice_target) {
                // Intentional spin to consume CPU cycles on the pinned core.
            }
        }
        return;
    }

    const std::uint64_t target =
        ClockCycles() + static_cast<std::uint64_t>((ms / 1000.0) * static_cast<double>(cps));
    while (ClockCycles() < target) {
        // Fallback wall-clock spin if per-thread CPU clock is unavailable.
    }
}

// Pins the calling thread to CPU 0 so single-core priority scheduling is deterministic.
inline void pin_thread_to_cpu0() {
    (void)ThreadCtl(_NTO_TCTL_RUNMASK, reinterpret_cast<void*>(static_cast<std::uintptr_t>(1U)));
}

// Configures thread real-time scheduling policy, priority, and QNX System Profiler name.
inline bool set_thread_rt_priority(pthread_t tid, int policy, int prio,
                                   const char* thread_name, const char* log_tag) {
    if (thread_name != nullptr) {
        (void)pthread_setname_np(tid, thread_name);
    }
    struct sched_param sp {};
    sp.sched_priority = prio;
    const int rc = pthread_setschedparam(tid, policy, &sp);
    if (rc != 0) {
        std::printf("%s [WARN] pthread_setschedparam(policy=%d, P=%d) failed (%s). Run as 'root' for real-time priorities!\n",
                    log_tag, policy, prio, std::strerror(rc));
        std::fflush(stdout);
        return false;
    }
    return true;
}

// Initializes a POSIX mutex with PTHREAD_PRIO_INHERIT (Resolution) or PTHREAD_PRIO_NONE (Baseline).
inline bool init_rt_mutex(pthread_mutex_t* mtx, bool prio_inherit) {
    pthread_mutexattr_t attr;
    if (pthread_mutexattr_init(&attr) != 0) {
        return false;
    }
    const int protocol = prio_inherit ? PTHREAD_PRIO_INHERIT : PTHREAD_PRIO_NONE;
    const int proto_rc = pthread_mutexattr_setprotocol(&attr, protocol);
    if (proto_rc != 0) {
        std::printf("[RT-MUTEX] [WARN] pthread_mutexattr_setprotocol(%s) failed (rc=%d: %s)\n",
                    prio_inherit ? "PTHREAD_PRIO_INHERIT" : "PTHREAD_PRIO_NONE",
                    proto_rc, std::strerror(proto_rc));
        std::fflush(stdout);
    }
    const int rc = pthread_mutex_init(mtx, &attr);
    (void)pthread_mutexattr_destroy(&attr);
    return (rc == 0);
}

// Emits a user string event to QNX tracelogger (.kev) when an instrumented kernel is active.
inline void safe_trace_log(int code, const char* msg) {
    if (msg != nullptr) {
        (void)trace_logf(code, "%s", msg);
    }
}

#endif // __QNX__

} // namespace iaq
