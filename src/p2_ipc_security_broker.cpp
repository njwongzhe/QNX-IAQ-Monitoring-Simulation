#include "common.hpp"

#include <atomic>
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>

// ============================================================================
// [DIAGRAM: Process 2 - ipc_security_broker (P=20, SCHED_FIFO)]
// QNX Resource Manager / Native Synchronous IPC Security Gateway (Module 3).
// Validates PID Auth (_msg_info.pid), Session Token, seq_num > last_seq, and
// IEEE CRC-32 checksums before storing latest_valid_telemetry and notifying P3.
// ============================================================================

namespace {

enum class ClientRole {
    Unknown = 0,
    PublisherP1,
    SubscriberP3
};

struct BrokerState {
    iaq::RunMode mode = iaq::RunMode::Resolution;

    // [DIAGRAM: latest_valid_telemetry + Subscriber Event Store]
    bool                 has_telemetry          = false;
    iaq::IaqSensorRecord latest_valid_telemetry {};
    std::uint32_t        last_seq               = 0U;

    bool            has_subscriber = false;
    pid_t           sub_pid        = -1;
    int             sub_scoid      = -1;
    struct sigevent sub_event {};
    struct sigevent sub_shutdown_event {};

    pid_t pub_pid   = -1;
    int   pub_scoid = -1;

    std::uint32_t last_fetched_seq     = 0U;
    bool          shutdown_pending     = false;
    timer_t       shutdown_timer {};
    bool          shutdown_timer_armed = false;
    int           shutdown_self_coid   = -1;

    // Broker statistics for summary output (C vs. R).
    std::uint32_t verified_telemetry = 0U;
    std::uint32_t fetch_replies_sent = 0U;
    std::uint32_t rejected_packets   = 0U;
    std::uint32_t client_disconnects = 0U;
    double        max_exec_ms        = 0.0;
    double        max_resp_ms        = 0.0;
    clockid_t     cpu_clk {};
    bool          has_cpu_clk        = false;
};

std::atomic<bool> g_running { true };
name_attach_t*    g_attach  = nullptr;

void signal_handler(int /*sig*/) {
    g_running.store(false);
    if (g_attach != nullptr && g_attach->chid >= 0) {
        // Unblock MsgReceive() cleanly on Ctrl+C / SIGTERM.
        const int self_coid = ConnectAttach(0, 0, g_attach->chid, _NTO_SIDE_CHANNEL, 0);
        if (self_coid >= 0) {
            (void)MsgSendPulse(self_coid, iaq::kPrioSecurityBroker, iaq::kPulseCodeShutdown, 0);
            ConnectDetach(self_coid);
        }
    }
}

void print_usage() {
    std::printf("Usage: p2_ipc_security_broker --mode <baseline|resolution>\n");
}

bool parse_args(int argc, char* argv[], iaq::RunMode& mode) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            print_usage();
            return false;
        }
        if (arg == "--mode" && i + 1 < argc) {
            if (!iaq::parse_mode_string(argv[++i], mode)) {
                std::printf("[P2-BROKER] [ERROR] Invalid --mode value. Expected 'baseline' or 'resolution'.\n");
                print_usage();
                return false;
            }
        } else if (arg.rfind("--mode=", 0) == 0) {
            if (!iaq::parse_mode_string(arg.substr(7), mode)) {
                std::printf("[P2-BROKER] [ERROR] Invalid --mode value. Expected 'baseline' or 'resolution'.\n");
                print_usage();
                return false;
            }
        } else {
            std::printf("[P2-BROKER] [ERROR] Unknown argument: %s\n", arg.c_str());
            print_usage();
            return false;
        }
    }
    return true;
}

// ============================================================================
// [DIAGRAM: Process 2 | Security Validation | PID Auth & Drop Packet]
// Resolves sender executable identity via /proc/<pid>/exefile (QNX procfs)
// and enforces least-privilege role separation between P1 and P3.
// ============================================================================
ClientRole identify_pid_role(pid_t pid) {
    char proc_path[64];
    std::snprintf(proc_path, sizeof(proc_path), "/proc/%d/exefile", static_cast<int>(pid));
    const int fd = open(proc_path, O_RDONLY);
    if (fd >= 0) {
        char exe_buf[256] {};
        const ssize_t n = read(fd, exe_buf, sizeof(exe_buf) - 1U);
        close(fd);
        if (n > 0) {
            const std::string exe(exe_buf, static_cast<std::size_t>(n));
            if (exe.find("p1_sensor_actuator") != std::string::npos) {
                return ClientRole::PublisherP1;
            }
            if (exe.find("p3_telemetry_genai_client") != std::string::npos) {
                return ClientRole::SubscriberP3;
            }
            return ClientRole::Unknown;
        }
    }
    // If procfs exefile is unavailable, fall back to role-unknown until bound.
    return ClientRole::Unknown;
}

bool authorize_pid(const struct _msg_info& info, iaq::IaqMsgType msg_type, BrokerState& st) {
    const ClientRole role = identify_pid_role(info.pid);
    if (msg_type == iaq::IaqMsgType::Telemetry || msg_type == iaq::IaqMsgType::Shutdown) {
        if (role == ClientRole::PublisherP1) {
            st.pub_pid   = info.pid;
            st.pub_scoid = info.scoid;
            return true;
        }
        if (role == ClientRole::SubscriberP3) {
            // Reject Process 3 attempting to spoof Process 1 telemetry.
            return false;
        }
        if (st.pub_pid < 0 || st.pub_pid == info.pid) {
            st.pub_pid   = info.pid;
            st.pub_scoid = info.scoid;
            return true;
        }
        return false;
    }

    // MSG_TYPE_SUBSCRIBE and MSG_TYPE_FETCH are reserved for Process 3.
    if (role == ClientRole::SubscriberP3) {
        return true;
    }
    if (role == ClientRole::PublisherP1) {
        return false;
    }
    return (st.sub_pid < 0 || st.sub_pid == info.pid);
}

void reject_packet(int rcvid, int err_code, BrokerState& st,
                   const char* msg_label, pid_t pid, const char* reason) {
    st.rejected_packets++;
    std::printf("[P2-BROKER] [SECURITY ALERT] %s dropped from PID=%d: %s\n",
                msg_label, static_cast<int>(pid), reason);
    std::fflush(stdout);
    (void)MsgError(rcvid, err_code);
}

void print_record_line(const char* prefix, const iaq::IaqSensorRecord& r) {
    std::printf("            %s: #%03u T=%.1fC H=%.1f%% CO2=%.0fppm TVOC=%.3fmg/m3 PM2.5=%.1f PM10=%.1f State=%u Fault=%u\n",
                prefix, r.seq_num, r.temp_c, r.humidity_pct, r.co2_ppm,
                r.tvoc_mg_m3, r.pm25_ug_m3, r.pm10_ug_m3,
                static_cast<unsigned>(r.sensor_state),
                static_cast<unsigned>(r.sensor_fault));
}

// ============================================================================
// [DIAGRAM: Process 2 | _PULSE_CODE_DISCONNECT -> ConnectDetach()]
// ============================================================================
void handle_disconnect_pulse(const struct _pulse& pulse, BrokerState& st) {
    st.client_disconnects++;
    if (st.has_subscriber && pulse.scoid == st.sub_scoid) {
        st.has_subscriber = false;
        st.sub_pid        = -1;
        st.sub_scoid      = -1;
        std::printf("[P2-BROKER] _PULSE_CODE_DISCONNECT received (scoid=%d). Subscriber cleared via ConnectDetach().\n",
                    pulse.scoid);
        if (st.shutdown_pending) {
            g_running.store(false);
        }
    } else if (st.pub_scoid >= 0 && pulse.scoid == st.pub_scoid) {
        st.pub_pid   = -1;
        st.pub_scoid = -1;
        st.last_seq  = 0U; // Reset anti-replay window when Process 1 restarts cleanly.
        std::printf("[P2-BROKER] _PULSE_CODE_DISCONNECT received (scoid=%d). Publisher detached via ConnectDetach().\n",
                    pulse.scoid);
    }
    std::fflush(stdout);
    (void)ConnectDetach(pulse.scoid);
}

// ============================================================================
// [DIAGRAM: Process 2 | MSG_TYPE_SUBSCRIBE Handler]
// ============================================================================
void handle_subscribe(int rcvid, const struct _msg_info& info,
                      const iaq::IaqIpcMessage& msg, BrokerState& st) {
    if (!authorize_pid(info, iaq::IaqMsgType::Subscribe, st)) {
        reject_packet(rcvid, EACCES, st, "SUBSCRIBE", info.pid, "Unauthorized sender PID (EACCES)");
        return;
    }
    if (msg.hdr.session_token != iaq::kValidSessionToken) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Invalid session token 0x%08X (EACCES)", msg.hdr.session_token);
        reject_packet(rcvid, EACCES, st, "SUBSCRIBE", info.pid, buf);
        return;
    }

    st.has_subscriber     = true;
    st.sub_pid            = info.pid;
    st.sub_scoid          = info.scoid;
    st.sub_event          = msg.payload.subscribe.telemetry_event;
    st.sub_shutdown_event = msg.payload.subscribe.shutdown_event;

    (void)MsgReply(rcvid, EOK, nullptr, 0);
    std::printf("[P2-BROKER] Subscribe from PID=%d (scoid=%d) | PID=OK | Token=OK -> MsgReply() [SENT] (Event registered)\n",
                static_cast<int>(info.pid), info.scoid);
    std::fflush(stdout);
}

// ============================================================================
// [DIAGRAM: Process 2 | MSG_TYPE_FETCH Handler]
// ============================================================================
void handle_fetch(int rcvid, const struct _msg_info& info,
                  const iaq::IaqIpcMessage& msg, BrokerState& st) {
    if (!authorize_pid(info, iaq::IaqMsgType::Fetch, st)) {
        reject_packet(rcvid, EACCES, st, "FETCH", info.pid, "Unauthorized sender PID (EACCES)");
        return;
    }
    if (msg.hdr.session_token != iaq::kValidSessionToken) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Invalid session token 0x%08X (EACCES)", msg.hdr.session_token);
        reject_packet(rcvid, EACCES, st, "FETCH", info.pid, buf);
        return;
    }
    if (!st.has_telemetry) {
        (void)MsgError(rcvid, ENODATA);
        return;
    }

    // [DIAGRAM: (1) Read latest_valid_telemetry -> (2) MsgReply() Pass New Data to Process 3]
    const iaq::IaqSensorRecord copy = st.latest_valid_telemetry;
    st.last_fetched_seq             = copy.seq_num;
    (void)MsgReply(rcvid, EOK, &copy, sizeof(copy));
    st.fetch_replies_sent++;

    std::printf("[P2-BROKER] Fetch from PID=%d | PID=OK | Token=OK -> MsgReply() [SENT]\n",
                static_cast<int>(info.pid));
    print_record_line("Sent Data", copy);
    std::fflush(stdout);

    if (st.shutdown_pending && st.last_fetched_seq >= st.last_seq) {
        g_running.store(false);
    }
}

// ============================================================================
// [DIAGRAM: Process 2 | MSG_TYPE_TELEMETRY Handler]
// ============================================================================
void handle_telemetry(int rcvid, const struct _msg_info& info,
                      const iaq::IaqIpcMessage& msg, BrokerState& st) {
    const std::uint64_t t_start   = ClockCycles();
    const double cpu_start_ms     = st.has_cpu_clk ? iaq::thread_cpu_ms(st.cpu_clk) : 0.0;

    // 1. PID Auth.
    if (!authorize_pid(info, iaq::IaqMsgType::Telemetry, st)) {
        reject_packet(rcvid, EACCES, st, "TELEMETRY", info.pid, "Unauthorized sender PID (EACCES)");
        return;
    }

    // 2. Session Token Verify.
    if (msg.hdr.session_token != iaq::kValidSessionToken) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Invalid session token 0x%08X (EACCES)", msg.hdr.session_token);
        reject_packet(rcvid, EACCES, st, "TELEMETRY", info.pid, buf);
        return;
    }

    // 3. seq_num > last_seq (Anti-Replay).
    if (msg.hdr.seq_num <= st.last_seq) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "Replay detected seq=%u <= last_seq=%u (EILSEQ)",
                      msg.hdr.seq_num, st.last_seq);
        reject_packet(rcvid, EILSEQ, st, "TELEMETRY", info.pid, buf);
        return;
    }

    // 4. CRC-32 Check.
    const std::uint32_t expected_crc =
        iaq::compute_crc32(&msg.payload.record, sizeof(msg.payload.record));
    if (msg.hdr.crc32 != expected_crc) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "CRC-32 mismatch got=0x%08X exp=0x%08X (EBADMSG)",
                      msg.hdr.crc32, expected_crc);
        reject_packet(rcvid, EBADMSG, st, "TELEMETRY", info.pid, buf);
        return;
    }

    // Symmetric security validation workload (7.5 ms, within P2's 10.0 ms WCET budget)
    // executed identically in both Baseline and Resolution modes.
    iaq::busy_wait_ms(7.5);

    // [DIAGRAM: True (Write Data) -> latest_valid_telemetry]
    const std::uint32_t prev_seq = st.last_seq;
    st.last_seq                  = msg.hdr.seq_num;
    st.latest_valid_telemetry    = msg.payload.record;
    st.has_telemetry             = true;
    st.verified_telemetry++;

    // [DIAGRAM: (1) MsgReply() Notice Process 1 Data Has Been Wrote]
    (void)MsgReply(rcvid, EOK, nullptr, 0);

    // [DIAGRAM: (2) MsgDeliverEvent() Notice Process 3 New Data Arrived]
    if (st.has_subscriber) {
        (void)MsgDeliverEvent(st.sub_scoid, &st.sub_event);
    }

    const double resp_ms = iaq::cycles_to_ms(ClockCycles() - t_start);
    const double exec_ms = st.has_cpu_clk ? (iaq::thread_cpu_ms(st.cpu_clk) - cpu_start_ms) : resp_ms;
    if (exec_ms > st.max_exec_ms) {
        st.max_exec_ms = exec_ms;
    }
    if (resp_ms > st.max_resp_ms) {
        st.max_resp_ms = resp_ms;
    }

    std::printf("[P2-BROKER] Telemetry #%u from PID=%d | PID=OK | Token=OK | Seq=%u>%u | CRC32=0x%08X [OK] -> MsgReply()%s (C=%.3fms, R=%.3fms)\n",
                msg.hdr.seq_num, static_cast<int>(info.pid),
                msg.hdr.seq_num, prev_seq, msg.hdr.crc32,
                st.has_subscriber ? " & Notify P3" : " (No subscriber)",
                exec_ms, resp_ms);
    print_record_line("Stored Data", st.latest_valid_telemetry);
    std::fflush(stdout);
}

// ============================================================================
// [DIAGRAM: Process 2 | MSG_TYPE_SHUTDOWN Handler (P1 -> P2 -> P3 Cascade)]
// ============================================================================
void handle_shutdown(int rcvid, const struct _msg_info& info,
                     const iaq::IaqIpcMessage& msg, BrokerState& st) {
    if (!authorize_pid(info, iaq::IaqMsgType::Shutdown, st)) {
        reject_packet(rcvid, EACCES, st, "SHUTDOWN", info.pid, "Unauthorized sender PID (EACCES)");
        return;
    }
    if (msg.hdr.session_token != iaq::kValidSessionToken) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Invalid session token 0x%08X (EACCES)", msg.hdr.session_token);
        reject_packet(rcvid, EACCES, st, "SHUTDOWN", info.pid, buf);
        return;
    }

    (void)MsgReply(rcvid, EOK, nullptr, 0);
    std::printf("[P2-BROKER] Shutdown from PID=%d (Process 1) | PID=OK | Token=OK -> MsgReply() [SENT]\n",
                static_cast<int>(info.pid));
    std::fflush(stdout);

    if (st.has_subscriber && st.has_telemetry && st.last_fetched_seq < st.last_seq) {
        st.shutdown_pending = true;
        if (g_attach != nullptr && g_attach->chid >= 0 && !st.shutdown_timer_armed) {
            st.shutdown_self_coid = ConnectAttach(0, 0, g_attach->chid, _NTO_SIDE_CHANNEL, 0);
            if (st.shutdown_self_coid >= 0) {
                struct sigevent ev {};
                SIGEV_PULSE_INIT(&ev, st.shutdown_self_coid, iaq::kPrioSecurityBroker,
                                 iaq::kPulseCodeShutdown, 0);
                if (timer_create(CLOCK_MONOTONIC, &ev, &st.shutdown_timer) == 0) {
                    struct itimerspec its {};
                    its.it_value.tv_nsec = 500000000L; // 500 ms grace period for P3 final fetch
                    if (timer_settime(st.shutdown_timer, 0, &its, nullptr) == 0) {
                        st.shutdown_timer_armed = true;
                        return;
                    }
                    timer_delete(st.shutdown_timer);
                }
                ConnectDetach(st.shutdown_self_coid);
                st.shutdown_self_coid = -1;
            }
        }
        return;
    }

    g_running.store(false);
}

} // namespace

// ============================================================================
// [DIAGRAM: Process 2 - ipc_security_broker | main() Channel & Receive Loop]
// ============================================================================
int main(int argc, char* argv[]) {
    BrokerState state;

    // [MAIN STEP 1 | DIAGRAM: Initialization] Parse CLI --mode (baseline|resolution).
    if (!parse_args(argc, argv, state.mode)) {
        return 1;
    }

    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    // [MAIN STEP 2 | DIAGRAM: Process 2 (P=20, SCHED_FIFO)] Pin to CPU 0 & configure RT scheduling.
    iaq::pin_thread_to_cpu0();
    iaq::set_thread_rt_priority(pthread_self(), SCHED_FIFO, iaq::kPrioSecurityBroker,
                                "p2_broker", "[P2-BROKER]");
    state.has_cpu_clk = (pthread_getcpuclockid(pthread_self(), &state.cpu_clk) == 0);

    // [MAIN STEP 3 | DIAGRAM: Initiate Channel -> name_attach()] Register named channel.
    g_attach = name_attach(nullptr, iaq::kBrokerChannelName, 0);
    if (g_attach == nullptr) {
        std::printf("[P2-BROKER] [ERROR] name_attach(\"%s\") failed: %s\n",
                    iaq::kBrokerChannelName, std::strerror(errno));
        return 1;
    }

    std::printf("=================================================================\n");
    std::printf(" Process 2 (ipc_security_broker) Running | P=%d, SCHED_FIFO\n",
                iaq::kPrioSecurityBroker);
    std::printf(" Mode: %s | Channel: /dev/name/local/%s\n",
                (state.mode == iaq::RunMode::Resolution) ? "QNX RESOLUTION" : "BASELINE",
                iaq::kBrokerChannelName);
    std::printf("=================================================================\n");
    std::fflush(stdout);

    // [MAIN STEP 4 | DIAGRAM: MsgReceive() -> rcvid == 0 / rcvid > 0 Dispatch Loop]
    struct {
        union {
            struct _pulse      pulse;
            iaq::IaqIpcMessage msg;
        };
    } rx_buf {};
    struct _msg_info info {};

    while (g_running.load()) {
        const int rcvid = MsgReceive(g_attach->chid, &rx_buf, sizeof(rx_buf), &info);
        if (rcvid < 0) {
            if (!g_running.load()) {
                break;
            }
            continue;
        }

        if (rcvid == 0) {
            if (rx_buf.pulse.code == iaq::kPulseCodeShutdown) {
                break;
            }
            if (rx_buf.pulse.code == _PULSE_CODE_DISCONNECT) {
                handle_disconnect_pulse(rx_buf.pulse, state);
            }
            continue;
        }

        switch (rx_buf.msg.hdr.msg_type) {
            case iaq::IaqMsgType::Subscribe:
                handle_subscribe(rcvid, info, rx_buf.msg, state);
                break;
            case iaq::IaqMsgType::Fetch:
                handle_fetch(rcvid, info, rx_buf.msg, state);
                break;
            case iaq::IaqMsgType::Telemetry:
                handle_telemetry(rcvid, info, rx_buf.msg, state);
                break;
            case iaq::IaqMsgType::Shutdown:
                handle_shutdown(rcvid, info, rx_buf.msg, state);
                break;
            default:
                reject_packet(rcvid, EINVAL, state, "UNKNOWN", info.pid, "Unsupported msg_type (EINVAL)");
                break;
        }
    }

    // [MAIN STEP 5 | DIAGRAM: If Shut Down -> name_detach()] Notify P3, print summary, and detach channel.
    if (state.shutdown_timer_armed) {
        timer_delete(state.shutdown_timer);
        ConnectDetach(state.shutdown_self_coid);
        state.shutdown_timer_armed = false;
        state.shutdown_self_coid   = -1;
    }

    if (state.has_subscriber) {
        (void)MsgDeliverEvent(state.sub_scoid, &state.sub_shutdown_event);
        std::printf("[P2-BROKER]   Notified Process 3 (PID=%d) to shut down via MsgDeliverEvent().\n",
                    static_cast<int>(state.sub_pid));
        std::fflush(stdout);
    }

    std::printf("\n===================== PROCESS 2 BROKER SUMMARY =====================\n");
    std::printf(" Verified Telemetry     : %u\n", state.verified_telemetry);
    std::printf(" Fetch Replies Sent     : %u\n", state.fetch_replies_sent);
    std::printf(" Rejected Packets       : %u\n", state.rejected_packets);
    std::printf(" Client Disconnects     : %u\n", state.client_disconnects);
    std::printf(" Max Validation WCET    : %.3f ms (CPU Exec Budget: %.1f ms)\n",
                state.max_exec_ms, iaq::kBrokerBudgetMs);
    std::printf(" Max Validation Resp.   : %.3f ms (Deadline: %.1f ms)\n",
                state.max_resp_ms, iaq::kBrokerDeadMs);
    std::printf("====================================================================\n");
    std::printf("[P2-BROKER]   Shutting down -> name_detach() complete.\n");
    std::fflush(stdout);

    name_detach(g_attach, 0);
    g_attach = nullptr;
    return 0;
}
