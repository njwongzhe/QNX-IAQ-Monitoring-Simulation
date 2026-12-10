# Log Reading Guide (`README_OUTPUT.md`)

This guide explains how to read, decode, and verify every console log (`trace/logs/*.log`) and Windows Host Dashboard output produced by the **QNX IAQ Monitoring Simulation** across `IAQ_Resolution`, `IAQ_Baseline`, and `IAQ_Security_Faults`.

---

## 1. Quick Reference — Tags, Badges & Field Meanings

### 1.1 Log Tags
| Tag | Executable | Thread (`Priority, Policy`) | What It Logs |
| :--- | :--- | :--- | :--- |
| `[P1-STRESS]` | `p1_sensor_actuator` | `p1_stress` (`P=35, SCHED_FIFO`) | CPU 0 stress thread startup |
| `[P1-SENSOR]` | `p1_sensor_actuator` | `p1_sensor` (`P=30, SCHED_FIFO`) | 50 ms sensor sampling, checkpoint readings, shutdown |
| `[P1-WATCHDOG]` | `p1_sensor_actuator` | `p1_watchdog` (`P=40, SCHED_FIFO`) | 150 ms liveness check, frozen/recovery, race/deadline alerts |
| `[P1-ACTUATOR]` | `p1_sensor_actuator` | `p1_act_rx` + `p1_act_exec` (`P=40, SCHED_FIFO`) | State-flip damper/fan/alarm actions ($D_i = 10\text{ ms}$) |
| `[P1-SUPERVISOR]` | `p1_sensor_actuator` | `main` (`tid 1`) | Stage 3 circular-deadlock confirmation (`--mode baseline`) |
| `[P1-FAULT-INJ]` | `p1_sensor_actuator` | `p1_sensor` (`--inject-faults`) | Replay `seq_num` & tampered CRC-32 probe results |
| `[P2-BROKER]` | `p2_ipc_security_broker` | `p2_broker` (`P=20, SCHED_FIFO`) | IPC validation, `Stored Data`, `Sent Data`, security drops |
| `[P3-CLIENT]` | `p3_telemetry_genai_client` | `p3_client` (`P=10, SCHED_RR`) | Single-round `Sample k/10`, 500 ms `Batch #N`, `Sent JSON` |
| `[P3-FAULT-INJ]` | `p3_telemetry_genai_client` | `p3_client` (`--inject-faults`) | Unauthorized PID & bad session token probe results |
| `[HOST-DASH]` | `host_dashboard_genai.exe` | Windows Winsock2 (`0.0.0.0:9000`) | Received UDP batch intervals, averages, GenAI SDG advisories |

### 1.2 Status Badges
| Badge | Meaning & How to Interpret |
| :--- | :--- |
| `[PASS]` | Hard real-time response $R \le D_i$ (`10.0 ms`). Expected on all `Watchdog` / `actuator_ctrl` lines in Resolution. |
| `[OK]` | IPC security check (`PID`, `Token`, `Seq`, `CRC32`) passed in Process 2. |
| `[SENT]` | `MsgReply()` or UDP packet transmitted successfully. |
| `[DEADLINE MISSED!]` | `Watchdog` or `actuator_ctrl` exceeded $D_i = 10.0\text{ ms}$. Expected in Baseline Stage 2a/2b; must be `0` in Resolution. |
| `[DATA RACE DETECTED]` | `Watchdog` read a half-written Ring-Buffer slot (`magic=0xDEADBEEF`). Expected in Baseline Stage 1; `0` in Resolution. |
| `[DEADLOCK CONFIRMED]` | `main` supervisor confirmed `ring_mutex` + `alert_mutex` circular wait for `1500.0 ms`. Expected in Baseline Stage 3. |
| `[SECURITY ALERT]` | Process 2 blocked an invalid IPC packet via `MsgError()`. Expected (`4` total) in `--inject-faults`. |
| `[WARN]` | Non-fatal warning (e.g., non-root `SCHED_FIFO` fallback, or UDP batch interval `> 550 ms`). |
| `[ERROR]` | Fatal startup or network error (e.g., Process 2 not started, unreachable host, port already in use). |

### 1.3 Field Glossary
| Field | How to Read It |
| :--- | :--- |
| `t=  95.6ms` | Elapsed monotonic time (`CLOCK_MONOTONIC`) since Process 1 started. |
| `#001` .. `#120` | `seq_num` — monotonic cycle index (`1` sample per `50 ms`, `120` cycles = `6.0 s`). |
| `T`, `H`, `CO2`, `TVOC`, `PM2.5`, `PM10` | 3-sample moving-average filtered readings (`°C`, `% RH`, `ppm`, `mg/m3`, `ug/m3`). |
| `State 0 / 1 / 2` | `0 = NORMAL` (damper closed), `1 = LEVEL-1 RISK` (50% damper, fan LOW), `2 = CRITICAL RISK` (full damper, fan HIGH, alarm ON). |
| `Fault=0 / 1` | Watchdog `SensorNotWorking` flag: `0 = OK`, `1 = frozen/stale sensor -> forces Fail-Safe State 2`. |
| `C=...ms` vs. `R=...ms` | **`C`** = pure CPU execution time (`pthread_getcpuclockid`, checked against budget $C_i$). **`R`** = wall-clock response time (`ClockCycles()`, includes preemption/blocking, checked against deadline $D_i$). |
| `PID=OK \| Token=OK \| Seq=1>0 \| CRC32=0x...` | Process 2's 4 sequential IPC checks: sender executable role, session token (`0x514E5838`), anti-replay (`seq > last_seq`), and IEEE CRC-32. |
| `Stored Data` vs. `Sent Data` (P2) | `Stored Data` = verified record saved in P2; `Sent Data` = exact copy returned to P3 on `MSG_TYPE_FETCH`. |
| `Sample  k/10` vs. `Batch #N` (P3) | Each `Sample k/10` line prints **that round's single reading** (never cumulative). At `10/10` (`500 ms`), P3 prints `Sent Data` averages + `Sent JSON`. |
| `Interval: ... ms` (Host) | Wall-clock gap between consecutive UDP batches (`~500 ms` nominal; `> 550 ms` emits `[WARN]`). |

---

## 2. Reading Normal Execution (`IAQ_Resolution`, `--mode resolution`)

### 2.1 Process 1 (`resolution_p1_*.log`)
```text
[P1-SENSOR]   Connected to Process 2 ('iaq_security_broker').
[P1-STRESS]   Started CPU stress thread (P=35, SCHED_FIFO) on CPU 0.
[P1-SENSOR]   t=  95.6ms | #001 T=24.1C H=50% CO2=759 TVOC=0.17 PM2.5=10.5 PM10=25.5 -> State 0 (NORMAL) (C=5.65ms, R=14.25ms)
[P1-WATCHDOG] t= 181.8ms | Liveness=OK | Response=0.00ms (D=10.0ms) [PASS]
[P1-SENSOR]   t=1099.3ms | #021 T=25.4C H=51% CO2=909 TVOC=0.26 PM2.5=10.7 PM10=26.4 -> State 0 (NORMAL) (C=5.65ms, R=14.06ms)
[P1-ACTUATOR] State 1 (LEVEL-1 RISK) -> Fresh-Air Damper OPEN (50%), Exhaust Fan LOW, Alarm OFF | Response=0.31ms (D=10.0ms) [PASS]
[P1-ACTUATOR] State 2 (CRITICAL RISK) -> Damper FULL OPEN, Exhaust Fan HIGH, Local Alarm ON | Response=0.91ms (D=10.0ms) [PASS]
[P1-SENSOR]   t=2106.2ms | #041 T=29.0C H=57% CO2=1516 TVOC=0.76 PM2.5=16.8 PM10=39.0 -> State 2 (CRITICAL RISK) (C=5.70ms, R=27.54ms)
[P1-SENSOR]   t=3571.8ms | #071 [SIM] Injecting frozen sensor stream (SensorNotWorking test)...
[P1-ACTUATOR] State 0 (NORMAL) -> Damper CLOSED, Exhaust Fan OFF, Local Alarm OFF | Response=0.39ms (D=10.0ms) [PASS]
[P1-WATCHDOG] t=3924.9ms | Liveness=FROZEN (SensorNotWorking!) | Response=0.01ms (D=10.0ms) [PASS]
[P1-ACTUATOR] State 2 (CRITICAL RISK) -> FAIL-SAFE: Damper FULL OPEN, Fan HIGH, Local Alarm ON (Sensor Fault) | Response=0.47ms (D=10.0ms) [PASS]
[P1-WATCHDOG] t=4378.5ms | Liveness=RECOVERED (Normal resumed) | Response=4.77ms (D=10.0ms) [PASS]
[P1-ACTUATOR] State 0 (NORMAL) -> Damper CLOSED, Exhaust Fan OFF, Local Alarm OFF | Response=5.31ms (D=10.0ms) [PASS]
[P1-SENSOR]   t=4399.7ms | #087 T=24.8C H=50% CO2=796 TVOC=0.19 PM2.5=10.0 PM10=24.9 -> State 0 (NORMAL) (C=5.62ms, R=27.51ms)

===================== PROCESS 1 TIMING SUMMARY =====================
 Mode                   : resolution
 Max sensor_node WCET   : 7.13 ms (CPU Exec Budget: 8.0 ms)
 Max sensor_node Resp.  : 28.18 ms (Deadline: 50.0 ms, incl. P=35 preemption)
 Max actuator_ctrl WCET : 0.49 ms (CPU Exec Budget: 3.0 ms)
 Max actuator_ctrl Resp.: 5.31 ms (Deadline: 10.0 ms)
 Max Watchdog Response  : 4.77 ms (Deadline: 10.0 ms)
 Actuator Triggers      : 5
 Hard Deadline Misses   : 0
 Data Race Torn Reads   : 0
 Deadlock Events        : 0
====================================================================
[P1-SENSOR]   Shutting down -> timer_delete() & name_close() complete.
[P1-SENSOR]   Notified Process 2 to shut down cleanly.
```
**How to Read This Log:**
- **Checkpoints (`#001`, `#021`, `#041`, `#087`):** `sensor_node` only prints at these 4 checkpoint cycles to avoid flooding stdout; all `120` cycles still run every `50 ms` and send telemetry over IPC.
- **Why 5 Actuator Triggers:** (1) `State 1` (`#022`), (2) `State 2` (`#042`), (3) brief `State 0` when `#071` injects constant normal readings before Watchdog detects the freeze, (4) `FAIL-SAFE State 2` when Watchdog flags `Liveness=FROZEN`, and (5) `State 0` on `Liveness=RECOVERED`.
- **Why `t=4378.5ms` Appears Before `#087` (`t=4399.7ms`):** `Watchdog` and `actuator_ctrl` run at `P=40`, so they preempt `sensor_node` (`P=30`), complete recovery, and print first.
- **Pass Criteria:** Every `C` is below its CPU budget (`7.13 <= 8.0 ms`, `0.49 <= 3.0 ms`), every `R` is below its deadline (`28.18 <= 50.0 ms`, `5.31 <= 10.0 ms`, `4.77 <= 10.0 ms`), and `Hard Deadline Misses`, `Data Race Torn Reads`, and `Deadlock Events` are all `0`.

### 2.2 Process 2 (`resolution_p2_*.log`)
```text
[P2-BROKER] Subscribe from PID=5386261 (scoid=65537) | PID=OK | Token=OK -> MsgReply() [SENT] (Event registered)
[P2-BROKER] Telemetry #1 from PID=5386263 | PID=OK | Token=OK | Seq=1>0 | CRC32=0x21DEB6EC [OK] -> MsgReply() & Notify P3 (C=7.579ms, R=8.469ms)
            Stored Data: #001 T=24.1C H=50.0% CO2=759ppm TVOC=0.171mg/m3 PM2.5=10.5 PM10=25.5 State=0 Fault=0
[P2-BROKER] Fetch from PID=5386261 | PID=OK | Token=OK -> MsgReply() [SENT]
            Sent Data: #001 T=24.1C H=50.0% CO2=759ppm TVOC=0.171mg/m3 PM2.5=10.5 PM10=25.5 State=0 Fault=0
...
===================== PROCESS 2 BROKER SUMMARY =====================
 Verified Telemetry     : 120
 Fetch Replies Sent     : 120
 Rejected Packets       : 0
 Client Disconnects     : 0
 Max Validation WCET    : 8.103 ms (CPU Exec Budget: 10.0 ms)
 Max Validation Resp.   : 21.184 ms (Deadline: 50.0 ms)
====================================================================
```
**How to Read This Log:**
- Every `Telemetry` line confirms all 4 checks passed (`PID=OK | Token=OK | Seq=N>M | CRC32=... [OK]`), and `Stored Data` matches the subsequent `Fetch` `Sent Data`.
- `C` stays around `~7.6–8.1 ms` (`<= 10.0 ms`), while `R` can spike to `~21 ms` (`<= 50.0 ms`) when `P=35` stress preempts `p2_broker` (`P=20`, boosted to `P=30` during `MsgSend`).
- In Resolution, `Verified Telemetry == Fetch Replies Sent == 120` and `Rejected Packets == 0`.

### 2.3 Process 3 (`resolution_p3_*.log`)
```text
[P3-CLIENT] Sample  1/10 fetched (#001) | T=24.1C H=50.0% CO2=759ppm TVOC=0.171 PM2.5=10.5 PM10=25.5 State=0 Fault=0
...
[P3-CLIENT] Sample 10/10 fetched (#010) | T=24.1C H=50.0% CO2=778ppm TVOC=0.172 PM2.5=10.5 PM10=25.5 State=0 Fault=0
[P3-CLIENT] Batch #1 (10/10 aggregated / 500ms) -> UDP 10.0.2.2:9000 [SENT] (C=0.07ms)
            Sent Data: Avg T=24.14C H=50.0% CO2=772.3ppm TVOC=0.172mg/m3 PM2.5=10.48 PM10=25.54 MaxState=0 Fault=0
            Sent JSON: {"batch_id":1,"samples":10,"avg_temp":24.14,"avg_hum":50.0,"avg_co2":772.3,"avg_tvoc":0.172,"avg_pm25":10.48,"avg_pm10":25.54,"max_state":0,"sensor_fault":0}
...
===================== PROCESS 3 CLIENT SUMMARY =====================
 Batches Transmitted    : 12
 Samples Aggregated     : 120
 Max Aggregation WCET   : 0.12 ms (CPU Exec Budget: 40.0 ms)
====================================================================
```
**How to Read This Log:**
- `Sample 1/10..10/10` shows individual fetched readings; every 10th sample emits `Batch #N` with 10-sample averages (`Sent Data`), the exact UDP payload (`Sent JSON`), and `Batches Transmitted : 12` / `Samples Aggregated : 120`.

### 2.4 Windows Host Dashboard (`host_dashboard_genai.exe`)
```text
[HOST-DASH] Batch #1 (Interval: N/A - first batch) | Raw JSON: {"batch_id":1,"samples":10,"avg_temp":24.14,"avg_hum":50.0,"avg_co2":772.3,"avg_tvoc":0.172,"avg_pm25":10.48,"avg_pm10":25.54,"max_state":0,"sensor_fault":0}
            Avg: T=24.1C | H=50% | CO2=772ppm | TVOC=0.17 | PM2.5=10.5 | PM10=25.5 | MaxState=0 | Fault=0
            GenAI -> [OPTIMAL - SDG 13] Indoor air quality nominal. Eco-standby ventilation active to save energy.

[HOST-DASH] Batch #3 (Interval: 542.4 ms) | ... MaxState=1 | Fault=0
            GenAI -> [ADVISORY - SDG 4/11] Moderate IAQ elevation (CO2=1140ppm, Temp=27.4C). Maintain 50% fresh-air dampers & LOW exhaust to preserve classroom focus.

[HOST-DASH] Batch #5 (Interval: 505.9 ms) | ... MaxState=2 | Fault=0
            GenAI -> [CRITICAL - SDG 4/11] Severe classroom air degradation (CO2=2086ppm, TVOC=1.29mg/m3). Maintain FULL fresh-air dampers & high exhaust until CO2 < 1000ppm.

[HOST-DASH] Batch #8 (Interval: 524.1 ms) | ... MaxState=2 | Fault=1
            GenAI -> [FAIL-SAFE - SENSOR FAULT] Watchdog detected frozen sensor stream (SensorNotWorking). Override active: FULL dampers & HIGH exhaust until hardware check.

[HOST-DASH] Batch #10 (Interval: 486.9 ms) | ... MaxState=0 | Fault=0
            GenAI -> [OPTIMAL - SDG 13] Indoor air quality nominal. Eco-standby ventilation active to save energy.
```
**How to Read This Output:**
- **Batch Arrival:** `Batch #1` shows `Interval: N/A - first batch`; subsequent batches arrive near `500 ms` (`451.3–542.4 ms`, `0` delay warnings).
- **GenAI Advisory Mapping:** `Fault=1` $\rightarrow$ `[FAIL-SAFE - SENSOR FAULT]`; otherwise `MaxState=0` $\rightarrow$ `[OPTIMAL - SDG 13]`, `MaxState=1` $\rightarrow$ `[ADVISORY - SDG 4/11]`, `MaxState=2` $\rightarrow$ `[CRITICAL - SDG 4/11]`. `Batch #10` confirms recovery back to `NORMAL`.

---

## 3. Reading Fault Scenarios (`IAQ_Baseline` & `IAQ_Security_Faults`)

### 3.1 Baseline Concurrency Faults (`baseline_p1_*.log` & Downstream Impact)
```text
--- [STAGE 1: Cycles 1-40] CP1a Unsynchronized Ring-Buffer Data Race ---
[P1-WATCHDOG] t= 327.7ms | [DATA RACE DETECTED] Torn/corrupted Ring-Buffer read! magic=0xDEADBEEF
... (3 torn reads total)
--- [STAGE 2a: Cycles 41-70] CP1b Pure Priority Inversion (P=35, Lock Released Before IPC) ---
[P1-ACTUATOR] State 2 (CRITICAL RISK) -> Damper FULL OPEN, Exhaust Fan HIGH, Local Alarm ON | Response=0.31ms (D=10.0ms) [PASS]
[P1-WATCHDOG] t=2140.7ms | Liveness=OK | Response=14.13ms (D=10.0ms) [DEADLINE MISSED!]
... (4 priority-inversion misses total: 12.85–14.13 ms)
--- [STAGE 2b: Cycles 71-90] CP2b Pure IPC Blocking (Lock Held Across MsgSend, No Stress) ---
[P1-WATCHDOG] t=4089.4ms | Liveness=OK | Response=13.45ms (D=10.0ms) [DEADLINE MISSED!]
... (3 IPC-blocking misses total: 13.00–13.45 ms)
--- [STAGE 3: Cycles 91-120] CP2a Nested-Lock Circular Deadlock ---
[P1-ACTUATOR] [BASELINE_DEADLOCK] Holding alert_mutex -> sleeping 200ms before ring_mutex...
[P1-WATCHDOG] [BASELINE_DEADLOCK] Holding ring_mutex -> waiting for alert_mutex...
[P1-SUPERVISOR] [DEADLOCK CONFIRMED] Watchdog & actuator_ctrl stalled in MUTEX deadlock for 1500.0ms!

===================== PROCESS 1 TIMING SUMMARY =====================
 Mode                   : baseline
 Max sensor_node WCET   : 6.21 ms (CPU Exec Budget: 8.0 ms)
 Max sensor_node Resp.  : 28.26 ms (Deadline: 50.0 ms, incl. P=35 preemption)
 Max actuator_ctrl WCET : 0.30 ms (CPU Exec Budget: 3.0 ms)
 Max actuator_ctrl Resp.: 0.31 ms (Deadline: 10.0 ms)
 Max Watchdog Response  : 14.13 ms (Deadline: 10.0 ms)
 Actuator Triggers      : 1
 Hard Deadline Misses   : 7
 Data Race Torn Reads   : 3
 Deadlock Events        : 1 (Circular wait observed)
====================================================================
```

**How to Read Baseline Logs:**

| Stage | Fault Demonstrated | What to Look For in Logs |
| :--- | :--- | :--- |
| **Stage 1** (`1–40`) | `CP1a` Data Race | `ring_mutex` bypassed $\rightarrow$ `Watchdog` catches `[DATA RACE DETECTED] ... magic=0xDEADBEEF` (`3` torn reads). |
| **Stage 2a** (`41–70`) | `CP1b` Priority Inversion | `P=35` stress preempts `sensor_node` (`P=30`) holding `PTHREAD_PRIO_NONE` mutex $\rightarrow$ `4` `Watchdog` `[DEADLINE MISSED!]` (`14.13 ms > 10.0 ms`). |
| **Stage 2b** (`71–90`) | `CP2b` IPC Blocking | Stress OFF, but `ring_mutex` held across `MsgSend()` $\rightarrow$ `3` `Watchdog` `[DEADLINE MISSED!]` (`13.00–13.45 ms`). |
| **Stage 3** (`91–120`) | `CP2a` Circular Deadlock | Inverted lock order (`alert_mutex` $\leftrightarrow$ `ring_mutex`) stalls both `P=40` threads $\rightarrow$ `[DEADLOCK CONFIRMED]` (`1500.0 ms`). |

- **Summary Nuances:** `Max sensor_node WCET` (`6.21 ms`) still passes `8.0 ms` because `pthread_getcpuclockid()` measures CPU time (excluding `MsgSend()` blocking). `Actuator Triggers` is `1` because Stage 3 deadlocks before waking `actuator_executor`.
- **Downstream Impact (P2 / P3 / Host):** Because Stage 3 stalls Process 1 at `#095`, Process 2 stops at `Verified Telemetry : 95` and Process 3 / Host stop at `9/12` batches (`Sample 5/10 fetched (#095)`).
- **Conditional Delay Warning (`interval_ms > 550.0`):** When host/hypervisor jitter delays a batch beyond `550 ms`, P3 and Host print `[WARN]` immediately before the standard batch lines:
  ```text
  [P3-CLIENT] [WARN] Batch #5 (10/10 aggregated) delayed -> Interval=682.4ms -> UDP 10.0.2.2:9000 [SENT] (C=0.28ms)
  [HOST-DASH] [WARN] Batch #5 (Interval: 682.4 ms > 500ms budget) | MaxState=2 | Fault=0
  ```

### 3.2 Security Fault Injection (`faults_*_.log`, `--inject-faults`)
```text
# Process 3
[P3-FAULT-INJ] Injecting rogue PID & bad-token probes to Process 2...
[P3-FAULT-INJ] Probe 1 (Unauthorized PID Telemetry) -> MsgSend returned -1 (expected -1, errno=13 Permission denied)
[P3-FAULT-INJ] Probe 2 (Invalid Session Token Fetch) -> MsgSend returned -1 (expected -1, errno=13 Permission denied)

# Process 1
[P1-FAULT-INJ] Injecting replay & tampered CRC-32 probes to Process 2...
[P1-FAULT-INJ] Probe 3 (Replay seq_num <= last_seq) -> MsgSend returned -1 (expected -1, errno=88 Illegal byte sequence.)
[P1-FAULT-INJ] Probe 4 (Tampered CRC-32 Payload) -> MsgSend returned -1 (expected -1, errno=77 Bad message)

# Process 2
[P2-BROKER] [SECURITY ALERT] TELEMETRY dropped from PID=5595157: Unauthorized sender PID (EACCES)
[P2-BROKER] [SECURITY ALERT] FETCH dropped from PID=5595157: Invalid session token 0x0000DEAD (EACCES)
[P2-BROKER] [SECURITY ALERT] TELEMETRY dropped from PID=5595159: Replay detected seq=5 <= last_seq=10 (EILSEQ)
[P2-BROKER] [SECURITY ALERT] TELEMETRY dropped from PID=5595159: CRC-32 mismatch got=0xBAD0C0DE exp=0x34644235 (EBADMSG)
```
**How to Read Security Logs:**
- **`MsgSend returned -1 (expected -1, ...)` = PASS:** Every attack probe was rejected by Process 2's `MsgError()`:
  - `errno=13 Permission denied` (`EACCES`) = Probe 1 (PID spoofing) & Probe 2 (bad token `0x0000DEAD`).
  - `errno=88 Illegal byte sequence.` (`EILSEQ`) = Probe 3 (replayed `seq=5 <= last_seq=10`).
  - `errno=77 Bad message` (`EBADMSG`) = Probe 4 (tampered CRC-32 `0xBAD0C0DE`).
- **Verify Isolation:** In the summaries, Process 2 shows `Verified Telemetry : 40` / `Rejected Packets : 4`, Process 1 shows `Hard Deadline Misses : 0`, and Host receives `4/4` batches.

---

## 4. Reading Shutdowns, Disconnects & Runtime Errors

### 4.1 MMU Isolation & Shutdown Sequence
```text
# Forced kill of Process 3 (slay -9 p3_telemetry_genai_client)
[P2-BROKER] _PULSE_CODE_DISCONNECT received (scoid=65537). Subscriber cleared via ConnectDetach().
[P2-BROKER] Telemetry #52 from PID=5386263 | PID=OK | Token=OK | Seq=52>51 | CRC32=0x41C9021B [OK] -> MsgReply() (No subscriber) (C=7.590ms, R=8.240ms)

# Automatic P1 -> P2 -> P3 cascade shutdown (or Ctrl+C)
[P1-SENSOR]   Shutting down -> timer_delete() & name_close() complete.
[P1-SENSOR]   Notified Process 2 to shut down cleanly.
[P2-BROKER] Shutdown from PID=5386263 (Process 1) | PID=OK | Token=OK -> MsgReply() [SENT]
[P2-BROKER]   Notified Process 3 (PID=5386261) to shut down via MsgDeliverEvent().
[P2-BROKER]   Shutting down -> name_detach() complete.
[P3-CLIENT] Shutdown notification received from Process 2.
[P3-CLIENT]   Shutting down -> close(udp_sock) & name_close() complete.
[HOST-DASH]   Shutting down -> closesocket() & WSACleanup() complete.
```
- **Forced Kill:** Process 2 cleans up the dead client via `ConnectDetach()`, switches to `(No subscriber)`, and Process 1 continues uninterrupted (`Hard Deadline Misses : 0`).
- **Normal Cascade:** Process 1 finishes `--cycles` $\rightarrow$ sends `MSG_TYPE_SHUTDOWN` to Process 2 $\rightarrow$ Process 2 delivers `kPulseCodeShutdown` to Process 3 $\rightarrow$ all three exit cleanly.

### 4.2 Runtime Errors & Quick Fixes
| Exact Log Message | Cause & Fix |
| :--- | :--- |
| `[P3-CLIENT] [ERROR] name_open("iaq_security_broker") failed: No such file or directory (Start p2_ipc_security_broker first!)` | Process 2 is not running yet. Start `p2_ipc_security_broker` before P1 and P3. |
| `[P1-SENSOR] [WARN] pthread_setschedparam(policy=1, P=30) failed (Operation not permitted). Run as 'root' for real-time priorities!` | Process launched as non-root user (`policy=1` is `SCHED_FIFO`). Run as `root` for RT priorities. |
| `[P3-CLIENT] [ERROR] sendto(10.0.2.2:9000) failed: Network unreachable (Check VirtualBox NAT Adapter 2!)` | VirtualBox NAT Adapter 2 is disabled or misconfigured. Verify `10.0.2.0/24` NAT and `--nat-localhostreachable2=on`. |
| `[HOST-DASH] [ERROR] bind(0.0.0.0:9000) failed: WSAEADDRINUSE (10048). Close existing instance or choose another port.` | Another `host_dashboard_genai.exe` (or process) already holds UDP port `9000`. |
