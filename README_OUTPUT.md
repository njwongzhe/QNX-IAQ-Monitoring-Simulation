# Planned Output Formats Specification (`README_OUTPUT.md`)

This document defines **every planned console, JSON, CSV, `pidin`, and `.kev` output format** across all execution modes (`--mode resolution`, `--mode baseline`, `--inject-faults`), shutdowns, and error conditions for the **QNX IAQ Monitoring Simulation** (100% C++17 QNX Neutrino RTOS SIL System).

---

## 1. Output Format Conventions & Log Tag Reference

| Log Tag | Process / Executable | Thread / Role |
| :--- | :--- | :--- |
| `[P1-STRESS]` | `p1_sensor_actuator` | `P=35, SCHED_FIFO` CPU stress thread on CPU 0 |
| `[P1-SENSOR]` | `p1_sensor_actuator` | `sensor_node` (`P=30, SCHED_FIFO`, 50 ms periodic timer) |
| `[P1-WATCHDOG]` | `p1_sensor_actuator` | `Watchdog` (`P=40, SCHED_FIFO`, 150 ms liveness timer) |
| `[P1-ACTUATOR]` | `p1_sensor_actuator` | `actuator_ctrl` (`P=40, SCHED_FIFO`, $D_i = 10\text{ ms}$ hard RT) |
| `[P1-SUPERVISOR]` | `p1_sensor_actuator` | Deadlock observer in `--mode baseline` Stage 3 |
| `[P1-FAULT-INJ]` | `p1_sensor_actuator` | Bad CRC-32 & replay `seq_num` probe (`--inject-faults`) |
| `[P2-BROKER]` | `p2_ipc_security_broker` | `ipc_security_broker` (`P=20, SCHED_FIFO`) |
| `[P3-CLIENT]` | `p3_telemetry_genai_client` | `telemetry_genai_client` (`P=10, SCHED_RR`, 500 ms UDP offload) |
| `[P3-FAULT-INJ]` | `p3_telemetry_genai_client` | Unauthorized PID & bad token probe (`--inject-faults`) |
| `[HOST-DASH]` | `host_dashboard_genai.exe` | Windows Winsock2 UDP receiver (`0.0.0.0:9000`) & GenAI advisor |

**Standard Status Badges:** `[PASS]`, `[DEADLINE MISSED!]`, `[DATA RACE DETECTED]`, `[DEADLOCK CONFIRMED]`, `[OK]`, `[SENT]`, `[SECURITY ALERT]`, `[WARN]`, `[ERROR]`.

**Per-Message Data Visibility Rules:**
- **Process 2 (`ipc_security_broker`):** Logs the verified **`Stored Data`** on `MSG_TYPE_TELEMETRY` and logs the exact **`Sent Data`** returned to Process 3 on every `MSG_TYPE_FETCH` `MsgReply()`.
- **Process 3 (`telemetry_genai_client`):** Logs **each single round's fetched data** with aggregation progress (`Sample 1/10` .. `Sample 10/10` — showing that round's individual reading, **never** cumulative totals), and upon `sample_count == 10` logs both the **`Sent Data`** averages and **`Sent JSON`** transmitted via UDP.

---

## 2. Scenario 1: QNX Resolution Mode (`--mode resolution`)

### 2.1 Process 1 (`./bin/p1_sensor_actuator --mode resolution --cycles 120`)
Demonstrates `PTHREAD_PRIO_INHERIT`, strict lock ordering (`ring_mutex` $\rightarrow$ `alert_mutex`), lock release before `MsgSend()`, and Watchdog `SensorNotWorking` fail-safe + recovery under active `P=35` CPU stress:

```text
=================================================================
 Process 1 (sensor_node + actuator_ctrl + Watchdog) Starting
 Mode: QNX RESOLUTION (PTHREAD_PRIO_INHERIT + Strict Lock Order)
 Stress Thread (P=35): ENABLED | Cycles: 120 | CSV: traces/wcet_resolution.csv
=================================================================
[P1-STRESS]   Started CPU stress thread (P=35, SCHED_FIFO) on CPU 0.
[P1-SENSOR]   Connected to Process 2 ('iaq_security_broker').
[P1-SENSOR]   t=  95.6ms | #001 T=24.1C H=50% CO2=759 TVOC=0.17 PM2.5=10.5 PM10=25.5 -> State 0 (NORMAL) (C=5.65ms, R=14.25ms)
[P1-WATCHDOG] t= 181.8ms | Liveness=OK | Response=0.00ms (D=10.0ms) [PASS]
[P1-SENSOR]   t=1099.3ms | #021 T=25.4C H=51% CO2=909 TVOC=0.26 PM2.5=10.7 PM10=26.4 -> State 0 (NORMAL) (C=5.65ms, R=14.06ms)
[P1-ACTUATOR] State 1 (LEVEL-1 RISK) -> Fresh-Air Damper OPEN (50%), Exhaust Fan LOW, Alarm OFF | Response=0.31ms (D=10.0ms) [PASS]
[P1-SENSOR]   t=2106.2ms | #041 T=29.0C H=57% CO2=1516 TVOC=0.76 PM2.5=16.8 PM10=39.0 -> State 2 (CRITICAL RISK) (C=5.70ms, R=27.54ms)
[P1-ACTUATOR] State 2 (CRITICAL RISK) -> Damper FULL OPEN, Exhaust Fan HIGH, Local Alarm ON | Response=0.91ms (D=10.0ms) [PASS]
[P1-SENSOR]   t=3571.8ms | #071 [SIM] Injecting frozen sensor stream (SensorNotWorking test)...
[P1-WATCHDOG] t=3924.9ms | Liveness=FROZEN (SensorNotWorking!) | Response=0.01ms (D=10.0ms) [PASS]
[P1-ACTUATOR] State 2 (CRITICAL RISK) -> FAIL-SAFE: Damper FULL OPEN, Fan HIGH, Local Alarm ON (Sensor Fault) | Response=0.47ms (D=10.0ms) [PASS]
[P1-SENSOR]   t=4399.7ms | #087 T=24.8C H=50% CO2=796 TVOC=0.19 PM2.5=10.0 PM10=24.9 -> State 0 (NORMAL) (C=5.62ms, R=27.51ms)
[P1-WATCHDOG] t=4378.5ms | Liveness=RECOVERED (Normal resumed) | Response=4.77ms (D=10.0ms) [PASS]
[P1-ACTUATOR] State 0 (NORMAL) -> Damper CLOSED, Exhaust Fan OFF, Local Alarm OFF | Response=5.31ms (D=10.0ms) [PASS]
...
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
```

### 2.2 Process 2 (`./bin/p2_ipc_security_broker --mode resolution`)

```text
=================================================================
 Process 2 (ipc_security_broker) Running | P=20, SCHED_FIFO
 Mode: QNX RESOLUTION | Channel: /dev/name/local/iaq_security_broker
=================================================================
[P2-BROKER] Subscribe from PID=786455 (scoid=65537) | PID=OK | Token=OK -> MsgReply() [SENT] (Event registered)
[P2-BROKER] Telemetry #1 from PID=786460 | PID=OK | Token=OK | Seq=1>0 | CRC32=0x8A3F19C2 [OK] -> MsgReply() & Notify P3 (C=7.635ms, R=8.472ms)
            Stored Data: #001 T=24.2C H=50.0% CO2=758ppm TVOC=0.170mg/m3 PM2.5=10.6 PM10=25.6 State=0 Fault=0
[P2-BROKER] Fetch from PID=786455 | PID=OK | Token=OK -> MsgReply() [SENT]
            Sent Data: #001 T=24.2C H=50.0% CO2=758ppm TVOC=0.170mg/m3 PM2.5=10.6 PM10=25.6 State=0 Fault=0
...
[P2-BROKER] Telemetry #10 from PID=786460 | PID=OK | Token=OK | Seq=10>9 | CRC32=0x3B91E407 [OK] -> MsgReply() & Notify P3 (C=7.627ms, R=8.277ms)
            Stored Data: #010 T=24.3C H=50.1% CO2=792ppm TVOC=0.185mg/m3 PM2.5=10.3 PM10=26.1 State=0 Fault=0
[P2-BROKER] Fetch from PID=786455 | PID=OK | Token=OK -> MsgReply() [SENT]
            Sent Data: #010 T=24.3C H=50.1% CO2=792ppm TVOC=0.185mg/m3 PM2.5=10.3 PM10=26.1 State=0 Fault=0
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

### 2.3 Process 3 (`./bin/p3_telemetry_genai_client --mode resolution --host 10.0.2.2 --port 9000`)

```text
=================================================================
 Process 3 (telemetry_genai_client) Running | P=10, SCHED_RR
 Mode: QNX RESOLUTION | Subscribed to 'iaq_security_broker'
 UDP Target (VirtualBox NAT): 10.0.2.2:9000
=================================================================
[P3-CLIENT] Sample  1/10 fetched (#001) | T=24.2C H=50.0% CO2=758ppm TVOC=0.170 PM2.5=10.6 PM10=25.6 State=0 Fault=0
[P3-CLIENT] Sample  2/10 fetched (#002) | T=24.2C H=50.0% CO2=762ppm TVOC=0.172 PM2.5=10.5 PM10=25.7 State=0 Fault=0
...
[P3-CLIENT] Sample 10/10 fetched (#010) | T=24.3C H=50.1% CO2=792ppm TVOC=0.185 PM2.5=10.3 PM10=26.1 State=0 Fault=0
[P3-CLIENT] Batch #1 (10/10 aggregated / 500ms) -> UDP 10.0.2.2:9000 [SENT] (C=0.38ms)
            Sent Data: Avg T=24.20C H=50.0% CO2=775.4ppm TVOC=0.178mg/m3 PM2.5=10.45 PM10=25.90 MaxState=0 Fault=0
            Sent JSON: {"batch_id":1,"samples":10,"avg_temp":24.20,"avg_hum":50.0,"avg_co2":775.4,"avg_tvoc":0.178,"avg_pm25":10.45,"avg_pm10":25.90,"max_state":0,"sensor_fault":0}
[P3-CLIENT] Sample  1/10 fetched (#011) | T=24.4C H=50.2% CO2=810ppm TVOC=0.190 PM2.5=10.4 PM10=26.0 State=0 Fault=0
...
===================== PROCESS 3 CLIENT SUMMARY =====================
 Batches Transmitted    : 12
 Samples Aggregated     : 120
 Max Aggregation WCET   : 0.12 ms (CPU Exec Budget: 40.0 ms)
====================================================================
```

### 2.4 Windows Host Dashboard (`.\bin\host_dashboard_genai.exe 9000`)
Includes **all 4 GenAI SDG advisory templates** (`[OPTIMAL - SDG 13]`, `[ADVISORY - SDG 4/11]`, `[CRITICAL - SDG 4/11]`, and `[FAIL-SAFE - SENSOR FAULT]`):

```text
=================================================================
 Windows Host IAQ Dashboard & Rule-Based GenAI SDG Simulator
 Bind: 0.0.0.0:9000 (UDP) | Waiting for QNX Process 3 (10.0.2.2)...
=================================================================
[HOST-DASH] Batch #1 (Interval: N/A - first batch) | Raw JSON: {"batch_id":1,"samples":10,"avg_temp":24.20,"avg_hum":50.0,"avg_co2":775.4,"avg_tvoc":0.178,"avg_pm25":10.45,"avg_pm10":25.90,"max_state":0,"sensor_fault":0}
            Avg: T=24.2C | H=50% | CO2=775ppm | TVOC=0.18 | PM2.5=10.5 | PM10=25.9 | MaxState=0 | Fault=0
            GenAI -> [OPTIMAL - SDG 13] Indoor air quality nominal. Eco-standby ventilation active to save energy.

[HOST-DASH] Batch #3 (Interval: 500.1 ms) | Raw JSON: {"batch_id":3,"samples":10,"avg_temp":27.80,"avg_hum":54.0,"avg_co2":1180.0,"avg_tvoc":0.450,"avg_pm25":11.20,"avg_pm10":28.00,"max_state":1,"sensor_fault":0}
            Avg: T=27.8C | H=54% | CO2=1180ppm | TVOC=0.45 | PM2.5=11.2 | PM10=28.0 | MaxState=1 | Fault=0
            GenAI -> [ADVISORY - SDG 4/11] Moderate IAQ elevation (CO2=1180ppm, Temp=27.8C). Maintain 50% fresh-air dampers & LOW exhaust to preserve classroom focus.

[HOST-DASH] Batch #5 (Interval: 500.3 ms) | Raw JSON: {"batch_id":5,"samples":10,"avg_temp":31.40,"avg_hum":64.0,"avg_co2":2185.0,"avg_tvoc":1.380,"avg_pm25":27.80,"avg_pm10":60.80,"max_state":2,"sensor_fault":0}
            Avg: T=31.4C | H=64% | CO2=2185ppm | TVOC=1.38 | PM2.5=27.8 | PM10=60.8 | MaxState=2 | Fault=0
            GenAI -> [CRITICAL - SDG 4/11] Severe classroom air degradation (CO2=2185ppm, TVOC=1.38mg/m3). Maintain FULL fresh-air dampers & high exhaust until CO2 < 1000ppm.

[HOST-DASH] Batch #8 (Interval: 500.0 ms) | Raw JSON: {"batch_id":8,"samples":10,"avg_temp":25.00,"avg_hum":50.0,"avg_co2":800.0,"avg_tvoc":0.200,"avg_pm25":10.00,"avg_pm10":25.00,"max_state":2,"sensor_fault":1}
            Avg: T=25.0C | H=50% | CO2=800ppm | TVOC=0.20 | PM2.5=10.0 | PM10=25.0 | MaxState=2 | Fault=1
            GenAI -> [FAIL-SAFE - SENSOR FAULT] Watchdog detected frozen sensor stream (SensorNotWorking). Override active: FULL dampers & HIGH exhaust until hardware check.
```

---

## 3. Scenario 2: Baseline Concurrency Fault Mode (`--mode baseline`)

### 3.1 Process 1 (`./bin/p1_sensor_actuator --mode baseline --cycles 120`)
Executes all four Phase 1 concurrency faults sequentially in a single run:

```text
=================================================================
 Process 1 (sensor_node + actuator_ctrl + Watchdog) Starting
 Mode: BASELINE (Fault Suite: Race -> PI -> IPC Block -> Deadlock)
 Stress Thread (P=35): STAGED | Cycles: 120 | CSV: traces/wcet_baseline.csv
=================================================================
[P1-SENSOR]   Connected to Process 2 ('iaq_security_broker').
--- [STAGE 1: Cycles 1-40] CP1a Unsynchronized Ring-Buffer Data Race ---
[P1-WATCHDOG] t= 300.5ms | [DATA RACE DETECTED] Torn/corrupted Ring-Buffer read! magic=0xDEADBEEF
[P1-WATCHDOG] t= 600.8ms | [DATA RACE DETECTED] Torn/corrupted Ring-Buffer read! magic=0xDEADBEEF
--- [STAGE 2a: Cycles 41-70] CP1b Pure Priority Inversion (P=35, Lock Released Before IPC) ---
[P1-STRESS]   Started CPU stress thread (P=35, SCHED_FIFO) on CPU 0.
[P1-WATCHDOG] t=2550.4ms | Liveness=OK | Response=14.52ms (D=10.0ms) [DEADLINE MISSED!]
--- [STAGE 2b: Cycles 71-90] CP2b Pure IPC Blocking (Lock Held Across MsgSend, No Stress) ---
[P1-WATCHDOG] t=3600.4ms | Liveness=OK | Response=10.68ms (D=10.0ms) [DEADLINE MISSED!]
--- [STAGE 3: Cycles 91-120] CP2a Nested-Lock Circular Deadlock ---
[P1-ACTUATOR] [BASELINE_DEADLOCK] Holding alert_mutex -> sleeping 200ms before ring_mutex...
[P1-WATCHDOG] [BASELINE_DEADLOCK] Holding ring_mutex -> waiting for alert_mutex...
[P1-SUPERVISOR] [DEADLOCK CONFIRMED] Watchdog & actuator_ctrl stalled in MUTEX deadlock for 1500.0ms!

===================== PROCESS 1 TIMING SUMMARY =====================
 Mode                   : baseline
 Max sensor_node WCET   : 13.40 ms (CPU Exec Budget: 8.0 ms)
 Max sensor_node Resp.  : 41.20 ms (Deadline: 50.0 ms, incl. P=35 preemption)
 Max actuator_ctrl WCET : 0.35 ms (CPU Exec Budget: 3.0 ms)
 Max actuator_ctrl Resp.: 0.55 ms (Deadline: 10.0 ms)
 Max Watchdog Response  : 16.52 ms (Deadline: 10.0 ms)
 Actuator Triggers      : 3
 Hard Deadline Misses   : 10
 Data Race Torn Reads   : 13
 Deadlock Events        : 1 (Circular wait observed)
====================================================================
```

### 3.2 Process 2, Process 3 & Host Dashboard (`--mode baseline`)

```text
# Process 2
[P2-BROKER] Telemetry #45 from PID=786460 | PID=OK | Token=OK | Seq=45>44 | CRC32=0x8A3F19C2 [OK] -> MsgReply() & Notify P3 (C=7.512ms, R=7.540ms)
            Stored Data: #045 T=31.4C H=64.0% CO2=2185ppm TVOC=1.380mg/m3 PM2.5=27.8 PM10=60.8 State=2 Fault=0
[P2-BROKER] Fetch from PID=786455 | PID=OK | Token=OK -> MsgReply() [SENT]
            Sent Data: #045 T=31.4C H=64.0% CO2=2185ppm TVOC=1.380mg/m3 PM2.5=27.8 PM10=60.8 State=2 Fault=0

# Process 3
[P3-CLIENT] Sample 10/10 fetched (#050) | T=31.4C H=64.0% CO2=2185ppm TVOC=1.380 PM2.5=27.8 PM10=60.8 State=2 Fault=0
[P3-CLIENT] [WARN] Batch #5 (10/10 aggregated) delayed -> Interval=682.4ms -> UDP 10.0.2.2:9000 [SENT] (C=0.28ms)
            Sent Data: Avg T=31.40C H=64.0% CO2=2185.0ppm TVOC=1.380mg/m3 PM2.5=27.80 PM10=60.80 MaxState=2 Fault=0
            Sent JSON: {"batch_id":5,"samples":10,"avg_temp":31.40,"avg_hum":64.0,"avg_co2":2185.0,"avg_tvoc":1.380,"avg_pm25":27.80,"avg_pm10":60.80,"max_state":2,"sensor_fault":0}

# Windows Host Dashboard
[HOST-DASH] [WARN] Batch #5 (Interval: 682.4 ms > 500ms budget) | MaxState=2 | Fault=0
```

---

## 4. Scenario 3: IPC Security Gateway Fault Injection (`--inject-faults`)

Tests all 4 security checks in exact `SYSTEM ARCHITECTURE.png` order (`PID Auth` $\rightarrow$ `Session Token Verify` $\rightarrow$ `seq_num > last_seq` $\rightarrow$ `CRC-32 Check`):

```text
# Process 3 (--inject-faults)
[P3-FAULT-INJ] Injecting rogue PID & bad-token probes to Process 2...
[P3-FAULT-INJ] Probe 1 (Unauthorized PID Telemetry) -> MsgSend returned -1 (expected -1, errno=13 EACCES)
[P3-FAULT-INJ] Probe 2 (Invalid Session Token Fetch) -> MsgSend returned -1 (expected -1, errno=13 EACCES)

# Process 1 (--inject-faults)
[P1-FAULT-INJ] Injecting replay & tampered CRC-32 probes to Process 2...
[P1-FAULT-INJ] Probe 3 (Replay seq_num <= last_seq) -> MsgSend returned -1 (expected -1, errno=88 EILSEQ)
[P1-FAULT-INJ] Probe 4 (Tampered CRC-32 Payload) -> MsgSend returned -1 (expected -1, errno=77 EBADMSG)

# Process 2 (ipc_security_broker)
[P2-BROKER] [SECURITY ALERT] TELEMETRY dropped from PID=786455: Unauthorized sender PID (EACCES)
[P2-BROKER] [SECURITY ALERT] FETCH dropped from PID=786455: Invalid session token 0x0000DEAD (EACCES)
[P2-BROKER] [SECURITY ALERT] TELEMETRY dropped from PID=786460: Replay detected seq=5 <= last_seq=10 (EILSEQ)
[P2-BROKER] [SECURITY ALERT] TELEMETRY dropped from PID=786460: CRC-32 mismatch got=0xBAD0C0DE exp=0x8A3F19C2 (EBADMSG)
```

---

## 5. Scenario 4: MMU Process Isolation & Clean/Forced Disconnect

```text
# Forced kill of Process 3 (slay -9 p3_telemetry_genai_client)
[P2-BROKER] _PULSE_CODE_DISCONNECT received (scoid=65537). Subscriber cleared via ConnectDetach().
[P2-BROKER] Telemetry #52 from PID=786460 | PID=OK | Token=OK | Seq=52>51 | CRC32=0x41C9021B [OK] -> MsgReply() (No subscriber)
            Stored Data: #052 T=24.3C H=50.0% CO2=780ppm TVOC=0.180mg/m3 PM2.5=10.2 PM10=25.1 State=0 Fault=0
[P1-SENSOR] t=2600.1ms | #052 ... -> Process 1 unaffected (MMU Isolated, Hard Deadline Misses: 0)

# Clean Ctrl+C (SIGINT) shutdown across processes
[P1-SENSOR]   Shutting down -> timer_delete() & name_close() complete.
[P2-BROKER]   Shutting down -> name_detach() complete.
[P3-CLIENT]   Shutting down -> close(udp_sock) & name_close() complete.
[HOST-DASH]   Shutting down -> closesocket() & WSACleanup() complete.
```

---

## 6. Scenario 5: CLI Help & Runtime Error Outputs

```text
# Invalid or --help CLI argument
Usage: p1_sensor_actuator --mode <baseline|resolution> [--cycles N] [--inject-faults] [--csv PATH]
       p2_ipc_security_broker --mode <baseline|resolution>
       p3_telemetry_genai_client --mode <baseline|resolution> [--host IP] [--port PORT] [--inject-faults]
       host_dashboard_genai.exe [port]

# Process 2 not running when Process 1 or Process 3 starts
[P3-CLIENT] [ERROR] name_open("iaq_security_broker") failed: No such file or directory (Start p2_ipc_security_broker first!)

# Non-root user attempting SCHED_FIFO
[P1-SENSOR] [WARN] pthread_setschedparam(SCHED_FIFO, P=30) failed (EPERM). Run as 'root' for real-time priorities!

# UDP send failure or Windows port already in use
[P3-CLIENT] [ERROR] sendto(10.0.2.2:9000) failed: Network unreachable (Check VirtualBox NAT Adapter 2!)
[HOST-DASH] [ERROR] bind(0.0.0.0:9000) failed: WSAEADDRINUSE (10048). Close existing instance or choose another port.
```

---

## 7. Scenario 6: Auxiliary Verification Artifacts (CSV, `pidin`, `.kev`)

### 7.1 WCET CSV Output (`traces/wcet_resolution.csv` vs. `traces/wcet_baseline.csv`)
```csv
cycle,timestamp_ns,mode,thread,response_ms,deadline_ms,deadline_miss,torn_read,state,fault
1,50210400,resolution,sensor_node,1.810,50.000,0,0,0,0
3,150402100,resolution,watchdog,0.021,10.000,0,0,0,0
41,2050311000,resolution,actuator_ctrl,0.330,10.000,0,0,2,0
45,2250410000,baseline,watchdog,24.180,10.000,1,0,2,0
```

### 7.2 `pidin` Thread State & Priority Snapshot Comparison

```text
# Resolution Mode (pidin -p <P1_PID> threads)
  pid tid name               prio STATE
786460  1 p1_sensor_actuator  30r RECEIVE   (sensor_node waiting on 50ms pulse)
786460  2 p1_sensor_actuator  40f RECEIVE   (actuator_pulse_rx waiting on MsgReceivePulse)
786460  3 p1_sensor_actuator  40f CONDVAR   (actuator_executor waiting on alert_cond)
786460  4 p1_sensor_actuator  40f RECEIVE   (watchdog waiting on 150ms pulse)
786460  5 p1_sensor_actuator  35f READY     (cpu_stress preempted whenever P=40 runs)

# Baseline Mode Stage 3 (Deadlock Snapshot)
786460  2 p1_sensor_actuator  40f MUTEX     (actuator_pulse_rx blocked on ring_mutex)
786460  4 p1_sensor_actuator  40f MUTEX     (watchdog blocked on alert_mutex)
```

### 7.3 QNX Momentics System Profiler (`.kev`) Expected Signatures
- **`trace/kev/baseline_*.kev`:** Shows `P=35` (`cpu_stress`) running continuously on CPU 0 while `sensor_node (P=30)` is `READY` holding `ring_mutex`, stalling `Watchdog (P=40)` in `MUTEX` wait for $> 10\text{ ms}$; Stage 3 shows permanent `MUTEX` deadlock on `tid 2` and `tid 4`.
- **`trace/kev/resolution_*.kev`:** Shows `sensor_node` dynamically boosted from **`30f` $\rightarrow$ `40f`** via `PTHREAD_PRIO_INHERIT` the instant `Watchdog (40f)` contends for `ring_mutex`, preempting `cpu_stress (35f)` and keeping all `Watchdog`/`actuator_ctrl` bars under $D_i = 10\text{ ms}$.
