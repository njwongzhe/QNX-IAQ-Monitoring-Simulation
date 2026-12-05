# QNX IAQ Monitoring Simulation

**Course:** SCSE 3143 Ubiquitous Computing — Real-Time Concurrency Programming with QNX RTOS (Software-in-the-Loop)  
**Language:** 100% C++17 (`include/common.hpp` + `src/*.cpp` — zero C files, zero Python scripts)  
**Host & Target Platform:** **Windows 10/11** running **QNX Momentics IDE** + **QNX® SDP 8.0** on **Oracle VirtualBox (`x86_64`, NAT `10.0.2.2`)**

> **Documentation Suite:**
> - [`README.md`](README.md) — System architecture, real-time specification, IPC/JSON contracts, and assignment compliance.
> - [`README_GUIDE.md`](README_GUIDE.md) — Step-by-step Windows + Oracle VirtualBox (NAT `10.0.2.2`) + QNX Momentics IDE build, execution, and `.kev` profiling guide.
> - [`README_OUTPUT.md`](README_OUTPUT.md) — Complete planned console, JSON, CSV, `pidin`, and `.kev` output formats for all modes and scenarios.

---

## 1. Project Overview, SDG Alignment & Current Status

This project adapts a published IoT Indoor Air Quality (IAQ) monitoring system into a deterministic, multi-process, multi-threaded **Software-in-the-Loop (SIL)** real-time application written in **C++17** running on **QNX Neutrino RTOS (SDP 8.0)** inside **Oracle VirtualBox (`x86_64`)** on **Windows**.

- **Base Literature:** Rosa-Bilbao, J., Butt, F. S., Merkl, D., Wagner, M. F., Schäfer, J., & Boubeta-Puig, J. (2025). *"IoT-Based Indoor Air Quality Management System for Intelligent Education Environments"*. IEEE Internet of Things Journal, 12(11), 18031–18041.
- **UN SDG Alignment:**
  - **SDG 4 (Quality Education):** Keeps classroom air clean and comfortable to reduce student fatigue, absenteeism, and health risks.
  - **SDG 11 (Sustainable Cities and Communities):** Actively monitors and mitigates indoor exposure to $\text{CO}_2$, $\text{PM}_{2.5}$, $\text{PM}_{10}$, and TVOCs.
  - **SDG 13 (Climate Action):** Controls classroom temperature and humidity through targeted airflow to avoid energy waste.
- **VirtualBox NAT (`10.0.2.2`) & Momentics IDE Networking:**
  - Oracle VirtualBox runs Dual-NIC (`Paravirtualized Network (virtio-net)`): **Adapter 1 (Host-Only)** for Momentics IDE `qconn:8000`, and **Adapter 2 (NAT, `--nat-net2="10.0.2.0/24" --nat-localhostreachable2=on`)** so QNX maps the Windows Host OS to **`10.0.2.2`**.
  - Process 3 (`p3_telemetry_genai_client`) transmits aggregated JSON/UDP telemetry to **`10.0.2.2:9000`**, where the Windows C++17 Host Dashboard (`host_dashboard_genai.exe`) listens on `0.0.0.0:9000`.
- **Core Real-Time Adaptation:** Replaces the base study's ZigBee/Node-RED/Kafka/Siddhi/Sepolia blockchain pipeline with:
  1. **IoT Edge Layer (Process 1):** Deterministic 50 ms sensing (`SHT31`, `SCD41`, `SGP30`, `SPS30`), 20 active CEP threshold rules, local hard real-time actuation (fresh-air dampers, exhaust fans, local alarm), and a 150 ms Watchdog liveness monitor (`SensorNotWorking`).
  2. **Security & IPC Layer (Process 2):** QNX native synchronous IPC (`MsgSend` / `MsgReceive` / `MsgReply` / `MsgError`) with kernel-enforced sender PID verification (`_msg_info.pid`), session tokens, monotonic sequence numbers, IEEE CRC-32 integrity checks, and hardware MMU process isolation.
  3. **Analytics & Host Offloading Layer (Process 3 + Windows Host):** Event-driven (`MsgDeliverEvent`) telemetry collection, 10-sample (500 ms) batch aggregation, JSON/UDP offloading to Windows (`10.0.2.2:9000`), and C++17 GenAI advisory + Fault-Injection Test Harness.

### Current Project Status

| Artifact | Current State | Notes |
| :--- | :--- | :--- |
| **Documentation Suite** | **Complete** | `README.md`, `README_GUIDE.md`, and `README_OUTPUT.md` define the locked pre-implementation architecture. |
| **C++17 Source Code & `Makefile`** | **Pending Implementation** | To be implemented next according to this specification; strictly **no source code** is created before architecture sign-off. |
| **Technical Report** | **Drafted (Sections 1.0–3.3, 7.0, 8.0)** | See [`Assistance Document/Current Work/UBICOMP ASSIGNMENT REPORT (INCOMPLETE).pdf`](Assistance%20Document/Current%20Work/UBICOMP%20ASSIGNMENT%20REPORT%20(INCOMPLETE).pdf). **Pending:** Sections 4.0, 5.0, 6.0, and Appendix A.3 (GitHub URL). |
| **Architecture Diagram** | **Complete** | See [`Assistance Document/Current Work/SYSTEM ARCHITECTURE.png`](Assistance%20Document/Current%20Work/SYSTEM%20ARCHITECTURE.png). |
| **Assignment Brief & Setup Refs** | **Available** | [`Assistance Document/Detail_Instruction_UBIC_Assignment_2026.pdf`](Assistance%20Document/Detail_Instruction_UBIC_Assignment_2026.pdf), [`Assistance Document/QNX installation.pdf`](Assistance%20Document/QNX%20installation.pdf), [`Assistance Document/Week05 QNX_Neutrino.pptx`](Assistance%20Document/Week05%20QNX_Neutrino.pptx). |

---

## 2. Team Role & Engineering Module Allocation

| Member & Matric No | Assigned Module | Process & Subsystem | Required Concurrency & QNX Primitives |
| :--- | :--- | :--- | :--- |
| **NG JAA WEI** (`A24CS5046`) | **Module 1** | **Process 1 (`sensor_node`)**<br>Edge Sensor & Context-Awareness | Periodic POSIX timer (`timer_create` + `CLOCK_MONOTONIC` + `SIGEV_PULSE_INIT`), shared Ring-Buffer producer, `pthread_mutex_t`, QNX Pulses (`MsgSendPulse`), synchronous `MsgSend`, `name_open` / `name_close`. |
| **NG JAA WEI** (`A24CS5046`) | **Module 2** | **Process 1 (`actuator_ctrl` + `Watchdog`)**<br>Hard Real-Time Actuator & Safety | Highest `SCHED_FIFO` priority (`P=40`), `MsgReceivePulse`, condition variables (`pthread_cond_wait` / `pthread_cond_signal`), priority inheritance (`PTHREAD_PRIO_INHERIT`), `ClockCycles()` / `CLOCK_MONOTONIC` WCET logging, `<sys/trace.h>` markers. |
| **GUI GUANYU** (`A24CS5049`) | **Module 3** | **Process 2 (`ipc_security_broker`)**<br>QNX IPC & Security Gateway | QNX Native Synchronous IPC (`name_attach`, `name_detach`, `MsgReceive`, `MsgReply`, `MsgError`), asynchronous event delivery (`MsgDeliverEvent`), `_PULSE_CODE_DISCONNECT` handling with `ConnectDetach`. |
| **SHAHTAJ ZIMLY SHINEY** (`A24CS4034`) | **Module 4** | **Process 3 (`telemetry_genai_client`) + Windows Host (`host_dashboard_genai.exe`)**<br>Analytics, GenAI Offloader & Fault-Injection | Lower-priority worker thread (`P=10`, `SCHED_RR`), `name_open` / `name_close` / `MsgSend` client, `MsgRegisterEvent` + `MsgReceivePulse`, `io-sock` UDP `socket()` bridge (`10.0.2.2:9000`), Windows Winsock2 dashboard/GenAI advisor, and `--inject-faults` / `P=35` stress triggers. |

---

## 3. Functional & Non-Functional Requirements

| Req. ID | Type | Requirement Description |
| :--- | :---: | :--- |
| **FR-01** | Functional | Process 1 (`sensor_node`) shall periodically sample simulated `SHT31` (Temperature & Humidity), `SCD41` ($\text{CO}_2$), `SGP30` (TVOC), and `SPS30` ($\text{PM}_{2.5}$ & $\text{PM}_{10}$) data every 50 ms and apply noise/context-aware filtering. |
| **FR-02** | Functional | Process 1 (`sensor_node`) shall evaluate filtered readings against the Appendix B.2 CEP rules and send QNX Pulses (`MsgSendPulse`) to `actuator_ctrl` upon state-change anomalies. |
| **FR-03** | Functional | Process 1 (`actuator_ctrl`) shall activate fresh-air dampers, exhaust fans, and local alarms according to `effective_state` upon receiving critical pulses or Watchdog fault signals. |
| **FR-04** | Functional | The `Watchdog` thread in Process 1 shall check sensor liveness every 150 ms against the shared Ring-Buffer to detect frozen sensors (`SensorNotWorking`) and force fail-safe State 2. |
| **FR-05** | Functional | Process 2 (`ipc_security_broker`) shall verify sender PIDs (`_msg_info.pid`), session tokens, monotonic sequence numbers (`seq_num > last_seq`), and IEEE CRC-32 checksums before storing or routing telemetry. |
| **FR-06** | Functional | Process 3 (`telemetry_genai_client`) shall accumulate 10 verified samples (500 ms) and transmit an aggregated JSON/UDP packet to the Windows Host dashboard / GenAI advisor (`10.0.2.2:9000`). |
| **NFR-01** | Non-Functional | Hard real-time actuation tasks (`actuator_ctrl` + `Watchdog`) shall complete within their relative deadline ($D_i = 10\text{ ms}$) with **zero deadline misses** in `--mode resolution`. |
| **NFR-02** | Non-Functional | QNX hardware MMU process memory isolation shall prevent faults or crashes in Process 3 (`telemetry_genai_client`) from corrupting or disrupting safety-critical sensing and actuation in Process 1. |
| **NFR-03** | Non-Functional | Shared Ring-Buffer and Protected Alert State shall prevent data races and unbounded priority inversion using POSIX mutexes configured with `PTHREAD_PRIO_INHERIT` and strict lock ordering. |

---

## 4. Real-Time Timing Parameters ($T_i, C_i, D_i, P_i$) & Schedulability

### Non-Uniform Time Scaling (Base Study $\rightarrow$ QNX SIL)
- **Sub-second CEP detection ($< 1\text{ s}$)** in Rosa-Bilbao et al. (2025) is scaled to **$T_i = 50\text{ ms}$** for fast SIL verification.
- **10-minute forecasting window** is scaled to **$T_i = 500\text{ ms}$** (10-sample batch of 50 ms cycles).
- **Watchdog liveness check** runs at **$T_{\text{wd}} = 150\text{ ms}$** (3× the 50 ms sampling period, preventing false positives while catching frozen sensors rapidly).

### Task Timing Table (Report Table 1.4.1)

| Process | Thread / Subsystem | Period ($T_i$) | WCET Budget ($C_i$) | Relative Deadline ($D_i$) | Priority ($P_i$) & Policy |
| :---: | :--- | :---: | :---: | :---: | :---: |
| **1** | `actuator_ctrl` + `Watchdog` | $50\text{ ms}$ *(WD timer: $150\text{ ms}$)* | $3\text{ ms}$ | **$10\text{ ms}$ (Hard RT)** | **40** (`SCHED_FIFO`) |
| **1** | `sensor_node` | $50\text{ ms}$ | $8\text{ ms}$ | $50\text{ ms}$ | **30** (`SCHED_FIFO`) |
| **2** | `ipc_security_broker` | $50\text{ ms}$ *(min inter-arrival)* | $10\text{ ms}$ | $50\text{ ms}$ | **20** (`SCHED_FIFO`) |
| **3** | `telemetry_genai_client` + Host Bridge | $500\text{ ms}$ *(10-sample batch)* | $40\text{ ms}$ | $500\text{ ms}$ | **10** (`SCHED_RR`) |

### Schedulability & Priority Justification
- **Liu & Layland Rate-Monotonic Utilization Bound ($n = 4$):**
  $$U_{\text{bound}}(4) = 4\left(2^{1/4} - 1\right) \approx 75.7\%$$
- **System Total CPU Utilization:**
  $$U = \frac{3}{50} + \frac{8}{50} + \frac{10}{50} + \frac{40}{500} = 0.06 + 0.16 + 0.20 + 0.08 = 50.0\%$$
  This leaves a **25.7% safety margin** below the theoretical utilization bound.
- **Deadline-Monotonic Priority Assignment:** Priorities `40, 30, 20, 10` sit within the standard QNX user-space range (`10–63`), strictly ordering shorter-deadline tasks higher. The 10-level spacing reserves **`P = 35`** for the CPU stress thread during Priority Inversion testing without altering the production schedule.

---

## 5. IAQ Threshold Rules (22 CEP Rules — Appendix B.2) & State Machine

All 22 event patterns adapted from Table IV (Appendix B.2 of the report, originally from Rosa-Bilbao et al., 2025) are implemented in `include/common.hpp`:

| Sensor | Parameter | Event Pattern Name | Condition | Mapped Control State |
| :--- | :--- | :--- | :--- | :---: |
| **Watchdog** | Liveness | `SensorNotWorking` | 2 equal measures *(SIL: unchanged across 150 ms check)* | **State 2 (Fail-Safe)** |
| **Watchdog** | Liveness | `SensorNotWorking` | 1 measurement in 5 minutes *(SIL: stale timestamp timeout)* | **State 2 (Fail-Safe)** |
| **SPS30** | $\text{PM}_{2.5}$ | `ParticulateMatter25Normal` | $\le 15\ \mu\text{g/m}^3$ | State 0 |
| **SPS30** | $\text{PM}_{2.5}$ | `ParticulateMatter25Risk` | $> 15\ \mu\text{g/m}^3$ | **State 2** |
| **SPS30** | $\text{PM}_{10}$ | `ParticulateMatter10Normal` | $\le 50\ \mu\text{g/m}^3$ | State 0 |
| **SPS30** | $\text{PM}_{10}$ | `ParticulateMatter10Risk` | $> 50\ \mu\text{g/m}^3$ | **State 2** |
| **SCD41** | $\text{CO}_2$ | `NormalCO2` | $< 1000\text{ ppm}$ | State 0 |
| **SCD41** | $\text{CO}_2$ | `Level1RiskCO2` | $\ge 1000\text{ ppm} \land < 2000\text{ ppm}$ | **State 1** |
| **SCD41** | $\text{CO}_2$ | `Level2RiskCO2` | $\ge 2000\text{ ppm}$ | **State 2** |
| **SGP30** | TVOC | `NormalVOC` | $\le 0.3\text{ mg/m}^3$ | State 0 |
| **SGP30** | TVOC | `Level1RiskVOC` | $> 0.3\text{ mg/m}^3 \land \le 1\text{ mg/m}^3$ | **State 1** |
| **SGP30** | TVOC | `Level2RiskVOC` | $> 1\text{ mg/m}^3 \land \le 3\text{ mg/m}^3$ | **State 2** |
| **SGP30** | TVOC | `Level3RiskVOC` | $> 3\text{ mg/m}^3 \land \le 10\text{ mg/m}^3$ | **State 2** |
| **SGP30** | TVOC | `Level4RiskVOC` | $> 10\text{ mg/m}^3 \land \le 25\text{ mg/m}^3$ | **State 2** |
| **SGP30** | TVOC | `Level5RiskVOC` | $> 25\text{ mg/m}^3$ | **State 2** |
| **SHT31** | Temperature | `NormalTemperature` | $\le 26^\circ\text{C}$ | State 0 |
| **SHT31** | Temperature | `Level1RiskTemperature` | $> 26^\circ\text{C} \land \le 30^\circ\text{C}$ | **State 1** |
| **SHT31** | Temperature | `Level2RiskTemperature` | $> 30^\circ\text{C} \land \le 35^\circ\text{C}$ | **State 2** |
| **SHT31** | Temperature | `Level3RiskTemperature` | $> 35^\circ\text{C}$ | **State 2** |
| **SHT31** | Humidity | `NormalHumidity` | $\ge 40\% \land \le 60\%$ | State 0 |
| **SHT31** | Humidity | `Level1RiskHumidity` | $< 40\%$ | **State 1** |
| **SHT31** | Humidity | `Level2RiskHumidity` | $> 60\%$ | **State 2** |

### 3-State Actuation & Fail-Safe Arbitration

| Effective State | Trigger Condition | Fresh-Air Dampers | Exhaust Fans | Local Alarm |
| :---: | :--- | :---: | :---: | :---: |
| **State 0 (NORMAL)** | All 6 metrics within Normal bounds | **CLOSED** | **OFF** | **OFF** |
| **State 1 (LEVEL-1 RISK)** | Highest triggered rule is Level 1 (`Level1Risk*`) | **OPEN (50%)** | **LOW** | **OFF** |
| **State 2 (CRITICAL RISK)** | Any `ParticulateMatter*Risk`, `Level2Risk*`–`Level5Risk*`, **or** `sensor_fault == true` | **FULL OPEN** | **HIGH** | **ON** |

```cpp
// Fail-safe arbitration inside Protected Alert State:
effective_state = sensor_fault ? 2 : sensor_state;
```

---

## 6. System Architecture & Step-by-Step Diagram Walkthrough

This section mirrors **every box, decision diamond, and numbered arrow** in [`Assistance Document/Current Work/SYSTEM ARCHITECTURE.png`](Assistance%20Document/Current%20Work/SYSTEM%20ARCHITECTURE.png) and Report Section 2.1.

```mermaid
flowchart LR
    subgraph P1["Process 1: Edge Sensing & Safety Control (MMU Isolated)"]
        direction TB
        subgraph SN["Process 1 - sensor_node (P=30, SCHED_FIFO)"]
            SN_INIT["name_open() -> timer_create(CLOCK_MONOTONIC) 50ms"]
            SN_SIM["Simulated Sensors: SHT31, SCD41, SGP30, SPS30"]
            SN_FILT["Noise / Context Aware Filtering"]
            SN_CEP["Threshold Evaluation (Appendix B.2) -> last_sent_state (0/1/2)"]
            SN_PULSE["If State Flip: MsgSendPulse()"]
            SN_INIT --> SN_SIM --> SN_FILT --> SN_CEP --> SN_PULSE
        end

        subgraph RB["Ring-Buffer (Shared)"]
            RB_LOCK["pthread_mutex_lock() (PTHREAD_PRIO_INHERIT)"]
            RB_BUF["ring_buffer"]
            RB_UNLOCK["pthread_mutex_unlock()"]
            RB_LOCK --> RB_BUF --> RB_UNLOCK
        end

        subgraph AC_WD["Process 1 - actuator_ctrl (P=40, SCHED_FIFO) + Watchdog (P=40, SCHED_FIFO)"]
            AC_RX["MsgReceivePulse()"]
            subgraph AS["Protected Alert State (alert_mutex, PTHREAD_PRIO_INHERIT)"]
                AS_LOCK["pthread_mutex_lock()"]
                AS_S["sensor_state (0/1/2)"]
                AS_E["effective_state (0/1/2)"]
                AS_F["sensor_fault (true/false)"]
                AS_SIG["pthread_cond_signal() / pthread_cond_wait()"]
                AS_UNLOCK["pthread_mutex_unlock()"]
                AS_LOCK --> AS_S --> AS_E --> AS_SIG --> AS_UNLOCK
            end
            subgraph AE["Actuator Execution"]
                AE_OUT["Fresh-Air Dampers | Exhaust Fans | Local Alarm -> WCET Logging"]
            end
            subgraph WD["Watchdog"]
                WD_TMR["timer_create(CLOCK_MONOTONIC) 150ms"]
                WD_PREV["prev_checked"]
                WD_FLT{"Fault?"}
                WD_TMR --> WD_PREV --> WD_FLT
            end
            AC_RX --> AS_S
            AS_SIG --> AE_OUT
            WD_FLT -->|"True (SensorNotWorking)"| AS_F
            WD_FLT -->|"False (Recover)"| AS_F
        end

        SN_FILT -->|"(1) Write Data"| RB_BUF
        SN_FILT -->|"(2) Pass Data"| SN_CEP
        SN_PULSE -->|"MsgSendPulse()"| AC_RX
        WD_PREV -->|"(1) Read & Compare Data / (2) Update New Data"| RB_BUF
    end

    subgraph P2["Process 2 - ipc_security_broker (P=20, SCHED_FIFO)"]
        P2_INIT["name_attach() -> MsgReceive()"]
        P2_DISC["rcvid == 0: _PULSE_CODE_DISCONNECT -> ConnectDetach()"]
        P2_SUB["MSG_TYPE_SUBSCRIBE: PID Auth -> Token Verify -> Valid?"]
        P2_FET["MSG_TYPE_FETCH: PID Auth -> Token Verify -> Valid?"]
        P2_TEL["MSG_TYPE_TELEMETRY: PID Auth -> Token Verify -> seq_num > last_seq -> CRC-32 -> Valid?"]
        P2_DROP["False: Drop Packet -> MsgError()"]
        P2_STORE["True: latest_valid_telemetry"]

        P2_INIT -->|"rcvid == 0"| P2_DISC
        P2_INIT -->|"rcvid > 0"| P2_SUB
        P2_INIT -->|"rcvid > 0"| P2_FET
        P2_INIT -->|"rcvid > 0"| P2_TEL
        P2_SUB -->|"False"| P2_DROP
        P2_FET -->|"False"| P2_DROP
        P2_TEL -->|"False"| P2_DROP
        P2_TEL -->|"True"| P2_STORE
        P2_FET -->|"True: (1) Read"| P2_STORE
    end

    subgraph P3["Process 3 - telemetry_genai_client (P=10, SCHED_RR)"]
        P3_INIT["name_open() -> socket() 10.0.2.2:9000 -> MsgRegisterEvent() -> Subscribe"]
        P3_WAIT["MsgReceivePulse()"]
        P3_ACC["Data Accumulation: data += newData, sample_count++"]
        P3_AGG["sample_count == 10: aggr_data /= 10 -> Reset & Clear"]
        P3_UDP["JSON/UDP Send (10.0.2.2:9000)"]

        P3_INIT --> P3_WAIT -->|"(2) Pass New Data"| P3_ACC
        P3_ACC -->|"sample_count == 10"| P3_AGG --> P3_UDP
    end

    subgraph HOST["Windows Host OS (10.0.2.2:9000)"]
        H_DASH["host_dashboard_genai.exe (Dashboard / GenAI Advisor)"]
    end

    RB_BUF -->|"(5) MsgSend() with CRC-32 & Token & seq_num"| P2_INIT
    P2_STORE -->|"(1) MsgReply() Notice P1 Data Written"| RB_BUF
    P2_STORE -->|"(2) MsgDeliverEvent() Notice P3 New Data Arrived"| P3_WAIT
    P3_WAIT -->|"(1) MsgSend() MSG_TYPE_FETCH"| P2_INIT
    P2_STORE -->|"(2) MsgReply() Pass New Data to P3"| P3_WAIT
    P3_UDP -->|"UDP JSON :9000"| H_DASH
```

### 6.1 Process 1 — `sensor_node` (`P=30, SCHED_FIFO`)
1. **Initialization:** Connects to `"iaq_security_broker"` via `name_open()` and arms a periodic `timer_create(CLOCK_MONOTONIC, ...)` with `SIGEV_PULSE_INIT` (50 ms trigger).
2. **Simulated Sensors & Filtering:** Generates 6-axis readings (`SHT31`, `SCD41`, `SGP30`, `SPS30`) and applies noise/context-aware filtering.
3. **Parallel Outputs:** **(1) Write Data** into `ring_buffer` under `ring_mutex`, and **(2) Pass Data** to `Threshold Evaluation` (20 active CEP rules).
4. **State-Flip Pulse & IPC Send:** Sends `MsgSendPulse()` to `actuator_ctrl` **only on state flips** (`last_sent_state != new_state`), then sends the telemetry packet via synchronous `MsgSend()` (**Arrow (5)**) with `CRC-32`, `session_token`, and `seq_num` (releasing `ring_mutex` *before* `MsgSend()` in `resolution` mode).

### 6.2 Process 1 — `actuator_ctrl` (`P=40, SCHED_FIFO`) + `Watchdog` (`P=40, SCHED_FIFO`)
- **`actuator_ctrl` (Split into Pulse Receiver + Actuator Executor):** The receiver blocks on `MsgReceivePulse()`, locks `alert_mutex`, updates `sensor_state` and `effective_state`, signals `pthread_cond_signal()`, and unlocks. The executor wakes from `pthread_cond_wait()`, unlocks `alert_mutex`, drives `Fresh-Air Dampers`, `Exhaust Fans`, and `Local Alarm`, and logs WCET via `ClockCycles()` / `CLOCK_MONOTONIC`.
- **`Watchdog` (150 ms Timer):** Locks `ring_mutex`, reads and compares the latest sample against `prev_checked` (**Arrows (1) & (2)**), updates `prev_checked`, unlocks `ring_mutex`, then locks `alert_mutex` (**Arrow (3)**) to set `sensor_fault = true` (fail-safe State 2 on `SensorNotWorking`) or `false` (recover).

### 6.3 Process 2 — `ipc_security_broker` (`P=20, SCHED_FIFO`)
- Attaches `"iaq_security_broker"` via `name_attach()` and loops on `MsgReceive()`.
- **`rcvid == 0`:** Handles `_PULSE_CODE_DISCONNECT` and calls `ConnectDetach()`.
- **`rcvid > 0`:** Routes `MSG_TYPE_SUBSCRIBE`, `MSG_TYPE_FETCH`, and `MSG_TYPE_TELEMETRY` through `PID Auth` (`_msg_info.pid`) $\rightarrow$ `Session Token Verify` $\rightarrow$ (`seq_num > last_seq` & `CRC-32 Check` for telemetry). Drops invalid packets with `MsgError()`; on valid telemetry, updates `latest_valid_telemetry`, **logs the verified `Stored Data`**, replies to P1 via `MsgReply()`, and notifies P3 via `MsgDeliverEvent()`. On valid `MSG_TYPE_FETCH`, **logs the exact `Sent Data`** returned to P3 via `MsgReply()`.

### 6.4 Process 3 — `telemetry_genai_client` (`P=10, SCHED_RR`) & Windows Host (`10.0.2.2:9000`)
- Connects via `name_open()`, opens a UDP socket to `10.0.2.2:9000`, registers its notification pulse with `MsgRegisterEvent()`, and subscribes (`MSG_TYPE_SUBSCRIBE`).
- On each `MsgDeliverEvent()` pulse, fetches the latest record (`MSG_TYPE_FETCH`), **logs that single round's fetched sensor data alongside its accumulation progress (`Sample 1/10` through `Sample 10/10`, never cumulative sums)**, accumulates `data += newData`, and when `sample_count == 10` (500 ms), computes averages (`aggr_data /= 10`), resets `sample_count` and clears `data`, transmits JSON over UDP to Windows `host_dashboard_genai.exe`, and **logs both the `Sent Data` averages and `Sent JSON` payload**.

### 6.5 Complete Verbatim Keyword Inventory (`SYSTEM ARCHITECTURE.png`)
Every C++17 module, function, variable, and comment banner maps directly to the verbatim labels extracted from [`SYSTEM ARCHITECTURE.png`](Assistance%20Document/Current%20Work/SYSTEM%20ARCHITECTURE.png):

| Diagram Container / Block | Verbatim Keywords, Sub-Boxes, Decisions & Numbered Arrows |
| :--- | :--- |
| **`Process 1 - sensor_node (P=30, SCHED_FIFO)`** | `Initialization`, `name_open()`, `name_close()`, `If Shut Down`, `timer_create(CLOCK_MONOTONIC)`, `50ms Trigger`, `Simulated Sensors`, `SHT31 (Temp & Humid)`, `SCD41 (CO2)`, `SGP30 (TVOC)`, `SPS30 (PM2.5 & PM10)`, `Noise / Context Aware Filtering`, `(1) Write Data`, `(2) Pass Data`, `Threshold Evaluation (Appendix B.1)` *(Appendix B.2 in report)*, `Compare`, `last_sent_state (0 / 1 / 2)`, `Update New State`, `If State Flip`, `Anomaly Interrupts (Pass Status)`, `MsgSendPulse()` |
| **`Ring-Buffer (Shared)`** | `pthread_mutex_t (PTHREAD_PRIO_INHERIT)`, `pthread_mutex_lock()`, `ring_buffer`, `pthread_mutex_unlock()`, `(5) MsgSend() with CRC-32 & Token & seq_num`, `(1) MsgReply() Notice Process 1 Data Has Been Wrote` |
| **`Process 1 - actuator_ctrl (P=40, SCHED_FIFO) + Watchdog`** | `MsgReceivePulse()`, `pthread_mutex_t (PTHREAD_PRIO_INHERIT)`, `pthread_mutex_lock()`, `Protected Alert State`, `sensor_state (0 / 1 / 2)`, `effective_state (0 / 1 / 2)`, `sensor_fault (true / false)`, `pthread_cond_signal()`, `pthread_cond_wait()`, `pthread_mutex_unlock()`, `Actuator Execution`, `Fresh-Air Dampers`, `Exhaust Fans`, `Local Alarm`, `WCET Logging`, `Watchdog`, `timer_create(CLOCK_MONOTONIC)`, `150ms Trigger`, `prev_checked`, `(1) Read & Compare Data`, `(2) Update New Data`, `(3) Update Status`, `Fault`, `True (SensorNotWorking)`, `False (Recover)` |
| **`Process 2 - ipc_security_broker (P=20, SCHED_FIFO)`** | `Initiate Channel`, `name_attach()`, `If Shut Down`, `name_detach()`, `MsgReceive()`, `rcvid == 0`, `_PULSE_CODE_DISCONNECT`, `ConnectDetach()`, `rcvid > 0`, `Message Type`, `MSG_TYPE_SUBSCRIBE`, `MSG_TYPE_FETCH`, `MSG_TYPE_TELEMETRY`, `Security Validation`, `PID Auth`, `Session Token Verify`, `seq_num > last_seq`, `CRC-32 Check`, `Valid`, `False`, `True (Write Data)`, `Drop Packet`, `Reply Message`, `MsgError()`, `MsgReply()`, `latest_valid_telemetry`, `(1) Read`, `(2) MsgReply() Pass New Data to Process 3`, `(1) MsgReply() Notice Process 1 Data Has Been Wrote`, `(2) MsgDeliverEvent() Notice Process 3 New Data Arrived` |
| **`Process 3 - telemetry_genai_client (P=10, SCHED_RR)`** | `Initialization`, `name_open()`, `socket() 10.0.2.2`, `MsgSend() Initialize Connection`, `MsgReceivePulse()`, `(1) MsgSend() Request New Data`, `(2) Pass New Data`, `Data Accumulation`, `data += newData`, `Increment`, `sample_count`, `sample_count == 10`, `(1) Reset to 0`, `(2) Clear Data`, `Data Aggregation`, `aggr_data /= 10`, `JSON/UDP Send (10.0.2.2)`, `If Shut Down`, `name_close()` |
| **`Host OS (10.0.2.2)`** | `Fault-Injection Test Harness`, `Dashboard / GenAI Script` |

---

## 7. Two-Mode Experimental Design: `--mode baseline` vs. `--mode resolution`

All three QNX binaries accept **strictly two modes** via `--mode baseline` or `--mode resolution` (configured in QNX Momentics IDE Run Configurations):

| Dimension | `--mode baseline` (3-Stage Automated Fault Suite, 120 Cycles) | `--mode resolution` (QNX Resolved Mode, 120 Cycles) |
| :--- | :--- | :--- |
| **Stage 1: Cycles 1–40 (0.0–2.0 s)**<br>**CP1a: Ring-Buffer Data Race** | `ring_mutex` **bypassed**. `Watchdog (P=40)` preempts `sensor_node (P=30)` mid-write $\rightarrow$ torn reads (`magic=0xDEADBEEF`). | `ring_mutex` (`PTHREAD_PRIO_INHERIT`) **enforced** $\rightarrow$ **0 torn reads**. |
| **Stage 2: Cycles 41–90 (2.0–4.5 s)**<br>**CP1b: Priority Inversion + CP2b: Transitive IPC Blocking** | `ring_mutex` uses `PTHREAD_PRIO_NONE`; `P=35` CPU stress thread enabled on CPU 0; P1 holds `ring_mutex` across `MsgSend()`; P2 adds 18 ms simulated validation delay $\rightarrow$ `Watchdog` & `actuator_ctrl` miss $D_i = 10\text{ ms}$ (`[DEADLINE MISSED!]`). | `PTHREAD_PRIO_INHERIT` boosts `sensor_node` (`P=30` $\rightarrow$ `P=40`) over `P=35` stress; `ring_mutex` released before `MsgSend()`; QNX SyncMP boosts P2 (`P=20` $\rightarrow$ `P=30`) $\rightarrow$ **0 deadline misses**. |
| **Stage 3: Cycles 91–120 (4.5–6.0 s)**<br>**CP2a: Nested-Lock Circular Deadlock** | `Watchdog` locks `ring_mutex` $\rightarrow$ `alert_mutex` while `actuator_ctrl` locks `alert_mutex` $\rightarrow$ `ring_mutex`. Both freeze in `MUTEX` deadlock for a 1.5 s observation window, then supervisor logs `[DEADLOCK CONFIRMED]` and prints summary. | Strict acyclic lock order (`ring_mutex` always before `alert_mutex`) + non-blocking `MsgSendPulse()` $\rightarrow$ **0 deadlocks**; completes State 0 $\rightarrow$ 1 $\rightarrow$ 2 $\rightarrow$ Watchdog `SensorNotWorking` fail-safe & recovery sweep. |
| **Security Fault Injection (`--inject-faults`)** | Optional flag on P1 (bad CRC-32 & replay `seq_num`) and P3 (bad PID & bad token) to verify P2 drops all 4 attack classes with `MsgError()`. | Identical `--inject-faults` verification against P2. |

---

## 8. Flat C++17 Project Structure & Diagram Mapping

To keep the repository clean and avoid scattered `.h`/`.hpp` class splits, **only one shared header (`include/common.hpp`)** is used for shared types, IPC structs, 22 CEP rules, CRC-32, and timing/CLI helpers. Each process is self-contained in a single `.cpp` file:

```text
QNX-IAQ-Monitoring-Simulation/
├── README.md                          # System architecture & technical specification (this file)
├── README_GUIDE.md                    # Windows + Momentics IDE + VirtualBox (NAT 10.0.2.2) guide
├── README_OUTPUT.md                   # Complete planned output formats for all modes & scenarios
├── Makefile                           # QNX Momentics IDE build file (builds p1, p2, p3 into bin/)
├── include/
│   └── common.hpp                     # Single shared header: structs, IPC contract, 22 CEP rules,
│                                      #   IEEE CRC-32, CLOCK_MONOTONIC/ClockCycles, RT & CLI helpers
├── src/
│   ├── p1_sensor_actuator.cpp         # Process 1 (NG JAA WEI — Modules 1 & 2)
│   ├── p2_ipc_security_broker.cpp     # Process 2 (GUI GUANYU — Module 3)
│   ├── p3_telemetry_genai_client.cpp  # Process 3 (SHAHTAJ ZIMLY SHINEY — Module 4)
│   └── host_dashboard_genai.cpp       # Windows Host OS Winsock2 Dashboard/GenAI (Module 4)
├── bin/                               # Compiled QNX ELF binaries + host_dashboard_genai.exe
├── traces/                            # System Profiler .kev traces (baseline.kev, resolution.kev) & WCET CSVs
└── Assistance Document/               # Assignment brief, QNX setup, slides, report & architecture diagram
```

| `SYSTEM ARCHITECTURE.png` Block(s) | C++17 File & Section Tag (`// === [DIAGRAM: ...] ===`) |
| :--- | :--- |
| `sensor_node`, `Simulated Sensors`, `Noise/Filtering`, `Threshold Evaluation`, `Ring-Buffer (Shared)`, `actuator_ctrl`, `Protected Alert State`, `Actuator Execution`, `WCET Logging`, `Watchdog`, `P=35` Stress | `src/p1_sensor_actuator.cpp` |
| `ipc_security_broker`, `name_attach()`, `_PULSE_CODE_DISCONNECT`, `MSG_TYPE_SUBSCRIBE / FETCH / TELEMETRY`, `Security Validation`, `latest_valid_telemetry` | `src/p2_ipc_security_broker.cpp` |
| `telemetry_genai_client`, `name_open()`, `MsgRegisterEvent()`, `Data Accumulation`, `Data Aggregation`, `JSON/UDP Send (10.0.2.2)` | `src/p3_telemetry_genai_client.cpp` |
| `Host OS (10.0.2.2)`: `Dashboard / GenAI Script` + `Fault-Injection Test Harness` | `src/host_dashboard_genai.cpp` + `--inject-faults` in `p1`/`p3` |

---

## 9. C++17 Shared IPC & UDP JSON Protocol Contract (`include/common.hpp`)

- **QNX Named Channel:** `"iaq_security_broker"` (`/dev/name/local/iaq_security_broker`)
- **Pulse Codes:**
  - `kPulseCodeTimerTick` (`_PULSE_CODE_MINAVAIL + 0`): Periodic POSIX timer pulse (`sensor_node` 50 ms, `Watchdog` 150 ms).
  - `kPulseCodeStateChange` (`_PULSE_CODE_MINAVAIL + 1`): Internal Process 1 state-flip pulse (`sensor_node` $\rightarrow$ `actuator_ctrl`).
  - `kPulseCodeNewTelemetry` (`_PULSE_CODE_MINAVAIL + 2`): Async notification (`Process 2` $\rightarrow$ `Process 3` via `MsgDeliverEvent`).
- **Trivially Copyable IPC Structs:**
  ```cpp
  constexpr std::uint32_t kRecordMagicValid = 0x5A415131U; // "ZAQ1"
  constexpr std::uint32_t kRecordMagicTorn  = 0xDEADBEEFU; // Torn-read marker in baseline CP1a

  enum class IaqMsgType : std::uint32_t {
      Subscribe = 1U,
      Telemetry = 2U,
      Fetch     = 3U
  };

  struct IaqSensorRecord {
      std::uint32_t magic;        // kRecordMagicValid when write is atomic; detects torn reads
      std::uint32_t seq_num;
      std::uint64_t timestamp_ns;
      float temp_c;
      float humidity_pct;
      float co2_ppm;
      float tvoc_mg_m3;
      float pm25_ug_m3;
      float pm10_ug_m3;
      std::uint8_t  sensor_state; // 0 = Normal, 1 = Level 1, 2 = Level 2+
      std::uint8_t  sensor_fault; // 0 = OK, 1 = SensorNotWorking
      std::uint8_t  reserved[2];
  };

  struct IaqMsgHeader {
      IaqMsgType    msg_type;
      std::uint32_t session_token;
      std::uint32_t seq_num;
      std::uint32_t crc32;
  };

  struct IaqIpcMessage {
      IaqMsgHeader hdr;
      union {
          struct sigevent event;
          IaqSensorRecord record;
      } payload;
  };
  ```
- **Host UDP JSON Schema (`10.0.2.2:9000`):**
  ```json
  {"batch_id":1,"samples":10,"avg_temp":24.20,"avg_hum":50.0,"avg_co2":775.4,"avg_tvoc":0.178,"avg_pm25":10.45,"avg_pm10":25.90,"max_state":0,"sensor_fault":0}
  ```

---

## 10. C++17 Code Comment Format & Diagram Traceability Standard

Every file in `include/` and `src/` **must** follow this 3-tier comment standard so every block and `main()` step traces directly back to [`SYSTEM ARCHITECTURE.png`](Assistance%20Document/Current%20Work/SYSTEM%20ARCHITECTURE.png):

1. **Tier 1 — Section Banner Comments (`// ===...===`):** Placed above every major class/subsystem/function:
   ```cpp
   // ============================================================================
   // [DIAGRAM: Process 1 - sensor_node | Simulated Sensors -> Noise / Context Aware Filtering]
   // ============================================================================
   ```
2. **Tier 2 — `main()` Step-by-Step Traceability Comments (`// [MAIN STEP k | DIAGRAM: ...]`):** Every logical phase inside `main()` **must** declare its step number and exact diagram container, box, and arrow:
   ```cpp
   int main(int argc, char* argv[]) {
       // [MAIN STEP 1 | DIAGRAM: Initialization] Parse CLI --mode (baseline|resolution) and runtime flags.
       ...
       // [MAIN STEP 2 | DIAGRAM: Process 1 - sensor_node | name_open()] Connect to "iaq_security_broker".
       ...
       // [MAIN STEP 3 | DIAGRAM: Ring-Buffer (Shared) & Protected Alert State] Initialize PTHREAD_PRIO_INHERIT mutexes.
       ...
       // [MAIN STEP 4 | DIAGRAM: actuator_ctrl (P=40) + Watchdog (P=40) + sensor_node (P=30)] Spawn SCHED_FIFO threads.
       ...
       // [MAIN STEP 5 | DIAGRAM: If Shut Down -> name_close()] Wait for cycle completion/SIGINT and clean up resources.
   }
   ```
3. **Tier 3 — Inline Engineering Comments (`// ...`):** Explains *why* QNX SDP 8.0 APIs, priorities, lock ordering, or numbered diagram arrows (`(1)`, `(2)`, `(5)`) are used.

---

## 11. QNX SDP 8.0 Engineering Pitfalls & Assignment Compliance Matrix

### Critical QNX SDP 8.0 Engineering Notes
1. **Compiler & Linking:** Compile QNX targets with `q++ -Vgcc_ntox86_64 -std=gnu++17 -D_QNX_SOURCE -O2 -Wall -Wextra` (linking `-lsocket` for `p3_telemetry_genai_client`). `host_dashboard_genai.cpp` is excluded from the QNX `Makefile` default `all` target so Momentics IDE QNX builds never encounter Windows `<winsock2.h>`.
2. **Single-Thread Blocking Trap in `actuator_ctrl`:** A single thread cannot block on both `MsgReceivePulse()` and `pthread_cond_wait()`. Split `actuator_ctrl` into two `P=40, SCHED_FIFO` threads: **Pulse Receiver** and **Actuator Executor**.
3. **`MsgRegisterEvent()` (QNX SDP 8.0):** Process 3 must call `MsgRegisterEvent(&event, broker_coid)` before sending `MSG_TYPE_SUBSCRIBE`; otherwise `MsgDeliverEvent()` fails with `EPERM`.
4. **System Profiler `.kev` Instrumentation:** Embed `<sys/trace.h>` `trace_logf()` user events and run on an instrumented kernel (`procnto-smp-instr` / `procnto-instr`) as `root` so `baseline.kev` and `resolution.kev` capture priority inheritance and mutex contention cleanly.
5. **Report Appendix Numbering:** `SYSTEM ARCHITECTURE.png` labels thresholds as `(Appendix B.1)`, whereas `UBICOMP ASSIGNMENT REPORT (INCOMPLETE).pdf` places Table IV in **Appendix B.2** (p. 23). Always reference **Appendix B.2**.

### Assignment Compliance Matrix (`Detail_Instruction_UBIC_Assignment_2026.pdf`)

| Deliverable / Requirement | Weight | Status & Evidence Path |
| :--- | :---: | :--- |
| **Report Sec 1.0–3.3** (SDG App, 3 CP Papers, 3-RTOS Matrix) | 10% *(part)* | Complete in [`UBICOMP ASSIGNMENT REPORT (INCOMPLETE).pdf`](Assistance%20Document/Current%20Work/UBICOMP%20ASSIGNMENT%20REPORT%20(INCOMPLETE).pdf). |
| **Report Sec 4.0–6.0 & App A.3** (SIL Verification, Discussion, Conclusion) | 10% *(part)* | Pending C++ implementation, `.kev` captures, and WCET CSV tables (due **12 Dec 2026**). |
| **QNX SIL Implementation Code** (C++17, `Makefile`, `.kev`, Git commits) | 3% | Architecture locked in `README.md` / `README_GUIDE.md` / `README_OUTPUT.md` (due **12 Dec 2026**). |
| **Presentation & SIL Demo Video** (6–8 min, all faces visible, live VM) | 3% | Live VirtualBox `--mode baseline` vs. `--mode resolution` demo (due **8 Dec 2026**). |
| **Forum Q&A & Group Reflection** (Gibbs' Model, 500–1000 words) | 2% + 2% | Forum **9–11 Dec 2026**; Reflection **13 Dec 2026**. |
