<div align="center">

# QNX IAQ Monitoring Simulation
Real-Time Indoor Air Quality Monitoring & Safety Control System (QNX Neutrino RTOS SIL)

[![Platform - QNX Neutrino RTOS (SDP 8.0)](https://img.shields.io/badge/Platform-QNX%20Neutrino%20RTOS%20(SDP%208.0)-000000?logo=qnx&logoColor=white)](#)
[![Language - C++17](https://img.shields.io/badge/Language-C%2B%2B17-00599C?logo=cplusplus&logoColor=white)](#)
[![Host - Windows 10/11](https://img.shields.io/badge/Host-Windows%2010%2F11-0078D6?logo=windows&logoColor=white)](#)
[![VM - VirtualBox x86_64](https://img.shields.io/badge/VM-VirtualBox%20x86__64-183A61?logo=virtualbox&logoColor=white)](#)
[![IDE - QNX Momentics](https://img.shields.io/badge/IDE-QNX%20Momentics-2B5B84)](#)
[![IPC - QNX SyncMP & Pulses](https://img.shields.io/badge/IPC-QNX%20SyncMP%20%26%20Pulses-009688)](#)
[![Telemetry - JSON / UDP](https://img.shields.io/badge/Telemetry-JSON%20%2F%20UDP-orange)](#)

---
</div>

**QNX IAQ Monitoring Simulation** is a deterministic, multi-process, multi-threaded **Software-in-the-Loop (SIL)** real-time Indoor Air Quality (IAQ) monitoring and safety control application written 100% in **C++17** (`include/common.hpp` + `src/*.cpp`) running on **QNX Neutrino RTOS (SDP 8.0)** inside **Oracle VirtualBox (`x86_64`)** on **Windows**.

It adapts a published IoT IAQ monitoring pipeline into a three-process QNX architecture—combining hard real-time edge sensing and actuation (**Process 1**), kernel-enforced IPC security brokering (**Process 2**), and event-driven telemetry aggregation (**Process 3**) offloaded over JSON/UDP to a **Windows C++17 Host Dashboard & GenAI Advisor**.

> **Documentation Suite:**
> *   [`README.md`](README.md) — System architecture, real-time specification, and IPC/JSON contracts.
> *   [`README_GUIDE.md`](README_GUIDE.md) — Step-by-step Windows + Oracle VirtualBox (NAT `10.0.2.2`) + QNX Momentics IDE build, execution, and `.kev` profiling guide.
> *   [`README_OUTPUT.md`](README_OUTPUT.md) — Complete planned console, JSON, CSV, `pidin`, and `.kev` output formats for all modes and scenarios.

<br />

---

<br />

## 📌 Table of Contents
1. [Project Overview & SDG Alignment](#-project-overview--sdg-alignment)
2. [System Modules & Concurrency Primitives](#-system-modules--concurrency-primitives)
3. [Functional & Non-Functional Requirements](#-functional--non-functional-requirements)
4. [Real-Time Timing Parameters & Schedulability](#-real-time-timing-parameters--schedulability)
5. [IAQ Threshold Rules & State Machine](#-iaq-threshold-rules--state-machine)
6. [System Architecture & Component Walkthrough](#-system-architecture--component-walkthrough)
7. [Three-Mode Experimental Design](#-three-mode-experimental-design)
8. [Directory Structure & Diagram Mapping](#-directory-structure--diagram-mapping)
9. [Shared IPC & UDP JSON Protocol Contract](#-shared-ipc--udp-json-protocol-contract)
10. [Code Comment & Diagram Traceability Standard](#-code-comment--diagram-traceability-standard)
11. [QNX SDP 8.0 Engineering Notes](#-qnx-sdp-80-engineering-notes)

<br />

---

<br />

## 🌟 Project Overview & SDG Alignment

*   **Base Literature**: Rosa-Bilbao, J., Butt, F. S., Merkl, D., Wagner, M. F., Schäfer, J., & Boubeta-Puig, J. (2025). *"IoT-Based Indoor Air Quality Management System for Intelligent Education Environments"*. IEEE Internet of Things Journal, 12(11), 18031–18041.
*   **UN SDG Alignment**:
    *   **SDG 4 (Quality Education)**: Keeps classroom air clean and comfortable to reduce student fatigue, absenteeism, and health risks.
    *   **SDG 11 (Sustainable Cities and Communities)**: Actively monitors and mitigates indoor exposure to $\text{CO}_2$, $\text{PM}_{2.5}$, $\text{PM}_{10}$, and TVOCs.
    *   **SDG 13 (Climate Action)**: Controls classroom temperature and humidity through targeted airflow to avoid energy waste.
*   **VirtualBox NAT (`10.0.2.2`) & Momentics IDE Networking**:
    *   Oracle VirtualBox runs Dual-NIC (`Paravirtualized Network (virtio-net)`): **Adapter 1 (Host-Only)** for Momentics IDE `qconn:8000`, and **Adapter 2 (NAT, `--nat-net2="10.0.2.0/24" --nat-localhostreachable2=on`)** so QNX maps the Windows Host OS to **`10.0.2.2`**.
    *   Process 3 (`p3_telemetry_genai_client`) transmits aggregated JSON/UDP telemetry to **`10.0.2.2:9000`**, where the Windows C++17 Host Dashboard (`host_dashboard_genai.exe`) listens on `0.0.0.0:9000`.
*   **Core Real-Time Adaptation**: Replaces the base study's ZigBee/Node-RED/Kafka/Siddhi/Sepolia blockchain pipeline with:
    1.  **IoT Edge Layer (Process 1)**: Deterministic 50 ms sensing (`SHT31`, `SCD41`, `SGP30`, `SPS30`), 20 active CEP threshold rules, local hard real-time actuation (fresh-air dampers, exhaust fans, local alarm), and a 150 ms Watchdog liveness monitor (`SensorNotWorking`).
    2.  **Security & IPC Layer (Process 2)**: QNX native synchronous IPC (`MsgSend` / `MsgReceive` / `MsgReply` / `MsgError`) with kernel-enforced sender PID verification (`_msg_info.pid`), session tokens, monotonic sequence numbers, IEEE CRC-32 integrity checks, and hardware MMU process isolation.
    3.  **Analytics & Host Offloading Layer (Process 3 + Windows Host)**: Event-driven (`MsgDeliverEvent`) telemetry collection, 10-sample (500 ms) batch aggregation, JSON/UDP offloading to Windows (`10.0.2.2:9000`), and C++17 GenAI advisory + Fault-Injection Test Harness.

<br />

---

<br />

## 🧩 System Modules & Concurrency Primitives

| Module | Process & Subsystem | Concurrency & QNX Primitives |
| :--- | :--- | :--- |
| **Module 1** | **Process 1 (`sensor_node`)**<br>Edge Sensor & Context-Awareness | Periodic POSIX timer (`timer_create` + `CLOCK_MONOTONIC` + `SIGEV_PULSE_INIT`), shared Ring-Buffer producer, `pthread_mutex_t`, QNX Pulses (`MsgSendPulse`), synchronous `MsgSend`, `name_open` / `name_close`. |
| **Module 2** | **Process 1 (`actuator_ctrl` + `Watchdog`)**<br>Hard Real-Time Actuator & Safety | Highest `SCHED_FIFO` priority (`P=40`), `MsgReceivePulse`, condition variables (`pthread_cond_wait` / `pthread_cond_signal`), priority inheritance (`PTHREAD_PRIO_INHERIT`), `ClockCycles()` / `CLOCK_MONOTONIC` WCET logging, `<sys/trace.h>` markers. |
| **Module 3** | **Process 2 (`ipc_security_broker`)**<br>QNX IPC & Security Gateway | QNX Native Synchronous IPC (`name_attach`, `name_detach`, `MsgReceive`, `MsgReply`, `MsgError`), asynchronous event delivery (`MsgDeliverEvent`), `_PULSE_CODE_DISCONNECT` handling with `ConnectDetach`. |
| **Module 4** | **Process 3 (`telemetry_genai_client`) + Windows Host (`host_dashboard_genai.exe`)**<br>Analytics, GenAI Offloader & Fault-Injection | Lower-priority worker thread (`P=10`, `SCHED_RR`), `name_open` / `name_close` / `MsgSend` client, `MsgRegisterEvent` + `MsgReceivePulse`, `io-sock` UDP `socket()` bridge (`10.0.2.2:9000`), Windows Winsock2 dashboard/GenAI advisor, and `--inject-faults` / `P=35` stress triggers. |

<br />

---

<br />

## 📋 Functional & Non-Functional Requirements

| Req. ID | Type | Requirement Description |
| :--- | :---: | :--- |
| **FR-01** | Functional | Process 1 (`sensor_node`) shall periodically sample simulated `SHT31` (Temperature & Humidity), `SCD41` ($\text{CO}_2$), `SGP30` (TVOC), and `SPS30` ($\text{PM}_{2.5}$ & $\text{PM}_{10}$) data every 50 ms and apply noise/context-aware filtering. |
| **FR-02** | Functional | Process 1 (`sensor_node`) shall evaluate filtered readings against the 20 active IAQ CEP threshold rules and send QNX Pulses (`MsgSendPulse`) to `actuator_ctrl` upon state-change anomalies. |
| **FR-03** | Functional | Process 1 (`actuator_ctrl`) shall activate fresh-air dampers, exhaust fans, and local alarms according to `effective_state` upon receiving critical pulses or Watchdog fault signals. |
| **FR-04** | Functional | The `Watchdog` thread in Process 1 shall check sensor liveness every 150 ms against the shared Ring-Buffer to detect frozen sensors (`SensorNotWorking`) and force fail-safe State 2. |
| **FR-05** | Functional | Process 2 (`ipc_security_broker`) shall verify sender PIDs (`_msg_info.pid`), session tokens, monotonic sequence numbers (`seq_num > last_seq`), and IEEE CRC-32 checksums before storing or routing telemetry. |
| **FR-06** | Functional | Process 3 (`telemetry_genai_client`) shall accumulate 10 verified samples (500 ms) and transmit an aggregated JSON/UDP packet to the Windows Host dashboard / GenAI advisor (`10.0.2.2:9000`). |
| **NFR-01** | Non-Functional | Hard real-time actuation tasks (`actuator_ctrl` + `Watchdog`) shall complete within their relative deadline ($D_i = 10\text{ ms}$) with **zero deadline misses** in `--mode resolution`. |
| **NFR-02** | Non-Functional | QNX hardware MMU process memory isolation shall prevent faults or crashes in Process 3 (`telemetry_genai_client`) from corrupting or disrupting safety-critical sensing and actuation in Process 1. |
| **NFR-03** | Non-Functional | Shared Ring-Buffer and Protected Alert State shall prevent data races and unbounded priority inversion using POSIX mutexes configured with `PTHREAD_PRIO_INHERIT` and strict lock ordering. |

<br />

---

<br />

## ⚡ Real-Time Timing Parameters & Schedulability

### 1. Non-Uniform Time Scaling (Base Study $\rightarrow$ QNX SIL)
*   **Sub-second CEP detection ($< 1\text{ s}$)** in Rosa-Bilbao et al. (2025) is scaled to **$T_i = 50\text{ ms}$** for fast SIL verification.
*   **10-minute forecasting window** is scaled to **$T_i = 500\text{ ms}$** (10-sample batch of 50 ms cycles).
*   **Watchdog liveness check** runs at **$T_{\text{wd}} = 150\text{ ms}$** (3× the 50 ms sampling period, preventing false positives while catching frozen sensors rapidly).

### 2. Task Timing Table

| Process | Thread / Subsystem | Period ($T_i$) | WCET Budget ($C_i$) | Relative Deadline ($D_i$) | Priority ($P_i$) & Policy |
| :---: | :--- | :---: | :---: | :---: | :---: |
| **1** | `actuator_ctrl` + `Watchdog` | $50\text{ ms}$ *(WD timer: $150\text{ ms}$)* | $3\text{ ms}$ | **$10\text{ ms}$ (Hard RT)** | **40** (`SCHED_FIFO`) |
| **1** | `sensor_node` | $50\text{ ms}$ | $8\text{ ms}$ | $50\text{ ms}$ | **30** (`SCHED_FIFO`) |
| **2** | `ipc_security_broker` | $50\text{ ms}$ *(min inter-arrival)* | $10\text{ ms}$ | $50\text{ ms}$ | **20** (`SCHED_FIFO`) |
| **3** | `telemetry_genai_client` + Host Bridge | $500\text{ ms}$ *(10-sample batch)* | $40\text{ ms}$ | $500\text{ ms}$ | **10** (`SCHED_RR`) |

### 3. Schedulability & Priority Justification
*   **Liu & Layland Rate-Monotonic Utilization Bound ($n = 4$)**:
    $$U_{\text{bound}}(4) = 4\left(2^{1/4} - 1\right) \approx 75.7\%$$
*   **System Total CPU Utilization**:
    $$U = \frac{3}{50} + \frac{8}{50} + \frac{10}{50} + \frac{40}{500} = 0.06 + 0.16 + 0.20 + 0.08 = 50.0\%$$
    This leaves a **25.7% safety margin** below the theoretical utilization bound.
*   **Deadline-Monotonic Priority Assignment**: Priorities `40, 30, 20, 10` sit within the standard QNX user-space range (`10–63`), strictly ordering shorter-deadline tasks higher. The 10-level spacing reserves **`P = 35`** for the CPU stress thread during Priority Inversion testing without altering the production schedule.

<br />

---

<br />

## 🚦 IAQ Threshold Rules & State Machine

All 22 event patterns adapted from Table IV of Rosa-Bilbao et al. (2025) are implemented in `include/common.hpp`:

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

<br />

---

<br />

## 🏗 System Architecture & Component Walkthrough

The system is structured as three MMU-isolated QNX Neutrino processes communicating via native synchronous IPC (`MsgSend`/`MsgReceive`/`MsgReply`) and asynchronous pulses (`MsgSendPulse`/`MsgDeliverEvent`), paired with a Windows Host Dashboard over UDP:

<div align="center">
  <img src="assets/system-architecture.png" alt="QNX IAQ Monitoring Simulation System Architecture" width="100%" />
</div>

### 1. Process 1 — `sensor_node` (`P=30, SCHED_FIFO`)
1.  **Initialization**: Connects to `"iaq_security_broker"` via `name_open()` and arms a periodic `timer_create(CLOCK_MONOTONIC, ...)` with `SIGEV_PULSE_INIT` (50 ms trigger).
2.  **Simulated Sensors & Filtering**: Generates 6-axis readings (`SHT31`, `SCD41`, `SGP30`, `SPS30`) and applies noise/context-aware filtering.
3.  **Parallel Outputs**: **(1) Write Data** into `ring_buffer` under `ring_mutex`, and **(2) Pass Data** to `Threshold Evaluation` (20 active CEP rules).
4.  **State-Flip Pulse & IPC Send**: Sends `MsgSendPulse()` to `actuator_ctrl` **only on state flips** (`last_sent_state != new_state`), then sends the telemetry packet via synchronous `MsgSend()` (**Arrow (5)**) with `CRC-32`, `session_token`, and `seq_num` (releasing `ring_mutex` *before* `MsgSend()` in `resolution` mode).

### 2. Process 1 — `actuator_ctrl` (`P=40, SCHED_FIFO`) + `Watchdog` (`P=40, SCHED_FIFO`)
*   **`actuator_ctrl` (Split into Pulse Receiver + Actuator Executor)**: The receiver blocks on `MsgReceivePulse()`, locks `alert_mutex`, updates `sensor_state` and `effective_state`, signals `pthread_cond_signal()`, and unlocks. The executor wakes from `pthread_cond_wait()`, unlocks `alert_mutex`, drives `Fresh-Air Dampers`, `Exhaust Fans`, and `Local Alarm`, and logs WCET via `ClockCycles()` / `CLOCK_MONOTONIC`.
*   **`Watchdog` (150 ms Timer)**: Locks `ring_mutex`, reads and compares the latest sample against `prev_checked` (**Arrows (1) & (2)**), updates `prev_checked`, unlocks `ring_mutex`, then locks `alert_mutex` (**Arrow (3)**) to set `sensor_fault = true` (fail-safe State 2 on `SensorNotWorking`) or `false` (recover).

### 3. Process 2 — `ipc_security_broker` (`P=20, SCHED_FIFO`)
*   Attaches `"iaq_security_broker"` via `name_attach()` and loops on `MsgReceive()`.
*   **`rcvid == 0`**: Handles `_PULSE_CODE_DISCONNECT` and calls `ConnectDetach()`.
*   **`rcvid > 0`**: Routes `MSG_TYPE_SUBSCRIBE`, `MSG_TYPE_FETCH`, and `MSG_TYPE_TELEMETRY` through `PID Auth` (`_msg_info.pid`) $\rightarrow$ `Session Token Verify` $\rightarrow$ (`seq_num > last_seq` & `CRC-32 Check` for telemetry). Drops invalid packets with `MsgError()`; on valid telemetry, updates `latest_valid_telemetry`, **logs the verified `Stored Data`**, replies to P1 via `MsgReply()`, and notifies P3 via `MsgDeliverEvent()`. On valid `MSG_TYPE_FETCH`, **logs the exact `Sent Data`** returned to P3 via `MsgReply()`.

### 4. Process 3 — `telemetry_genai_client` (`P=10, SCHED_RR`) & Windows Host (`10.0.2.2:9000`)
*   Connects via `name_open()`, opens a UDP socket to `10.0.2.2:9000`, registers its notification pulse with `MsgRegisterEvent()`, and subscribes (`MSG_TYPE_SUBSCRIBE`).
*   On each `MsgDeliverEvent()` pulse, fetches the latest record (`MSG_TYPE_FETCH`), **logs that single round's fetched sensor data alongside its accumulation progress (`Sample 1/10` through `Sample 10/10`, never cumulative sums)**, accumulates `data += newData`, and when `sample_count == 10` (500 ms), computes averages (`aggr_data /= 10`), resets `sample_count` and clears `data`, transmits JSON over UDP to Windows `host_dashboard_genai.exe`, and **logs both the `Sent Data` averages and `Sent JSON` payload**.

### 5. Complete Verbatim Keyword Inventory
Every C++17 module, function, variable, and comment banner maps directly to the labels in [`assets/system-architecture.png`](assets/system-architecture.png):

| Diagram Container / Block | Verbatim Keywords, Sub-Boxes, Decisions & Numbered Arrows |
| :--- | :--- |
| **`Process 1 - sensor_node (P=30, SCHED_FIFO)`** | `Initialization`, `name_open()`, `name_close()`, `If Shut Down`, `timer_create(CLOCK_MONOTONIC)`, `50ms Trigger`, `Simulated Sensors`, `SHT31 (Temp & Humid)`, `SCD41 (CO2)`, `SGP30 (TVOC)`, `SPS30 (PM2.5 & PM10)`, `Noise / Context Aware Filtering`, `(1) Write Data`, `(2) Pass Data`, `Threshold Evaluation`, `Compare`, `last_sent_state (0 / 1 / 2)`, `Update New State`, `If State Flip`, `Anomaly Interrupts (Pass Status)`, `MsgSendPulse()` |
| **`Ring-Buffer (Shared)`** | `pthread_mutex_t (PTHREAD_PRIO_INHERIT)`, `pthread_mutex_lock()`, `ring_buffer`, `pthread_mutex_unlock()`, `(5) MsgSend() with CRC-32 & Token & seq_num`, `(1) MsgReply() Notice Process 1 Data Has Been Wrote` |
| **`Process 1 - actuator_ctrl (P=40, SCHED_FIFO) + Watchdog`** | `MsgReceivePulse()`, `pthread_mutex_t (PTHREAD_PRIO_INHERIT)`, `pthread_mutex_lock()`, `Protected Alert State`, `sensor_state (0 / 1 / 2)`, `effective_state (0 / 1 / 2)`, `sensor_fault (true / false)`, `pthread_cond_signal()`, `pthread_cond_wait()`, `pthread_mutex_unlock()`, `Actuator Execution`, `Fresh-Air Dampers`, `Exhaust Fans`, `Local Alarm`, `WCET Logging`, `Watchdog`, `timer_create(CLOCK_MONOTONIC)`, `150ms Trigger`, `prev_checked`, `(1) Read & Compare Data`, `(2) Update New Data`, `(3) Update Status`, `Fault`, `True (SensorNotWorking)`, `False (Recover)` |
| **`Process 2 - ipc_security_broker (P=20, SCHED_FIFO)`** | `Initiate Channel`, `name_attach()`, `If Shut Down`, `name_detach()`, `MsgReceive()`, `rcvid == 0`, `_PULSE_CODE_DISCONNECT`, `ConnectDetach()`, `rcvid > 0`, `Message Type`, `MSG_TYPE_SUBSCRIBE`, `MSG_TYPE_FETCH`, `MSG_TYPE_TELEMETRY`, `Security Validation`, `PID Auth`, `Session Token Verify`, `seq_num > last_seq`, `CRC-32 Check`, `Valid`, `False`, `True (Write Data)`, `Drop Packet`, `Reply Message`, `MsgError()`, `MsgReply()`, `latest_valid_telemetry`, `(1) Read`, `(2) MsgReply() Pass New Data to Process 3`, `(1) MsgReply() Notice Process 1 Data Has Been Wrote`, `(2) MsgDeliverEvent() Notice Process 3 New Data Arrived` |
| **`Process 3 - telemetry_genai_client (P=10, SCHED_RR)`** | `Initialization`, `name_open()`, `socket() 10.0.2.2`, `MsgSend() Initialize Connection`, `MsgReceivePulse()`, `(1) MsgSend() Request New Data`, `(2) Pass New Data`, `Data Accumulation`, `data += newData`, `Increment`, `sample_count`, `sample_count == 10`, `(1) Reset to 0`, `(2) Clear Data`, `Data Aggregation`, `aggr_data /= 10`, `JSON/UDP Send (10.0.2.2)`, `If Shut Down`, `name_close()` |
| **`Host OS (10.0.2.2)`** | `Fault-Injection Test Harness`, `Dashboard / GenAI Script` |

<br />

---

<br />

## 🧪 Three-Mode Experimental Design

The system supports **three execution modes**—corresponding to the three QNX Momentics IDE Launch Groups (`IAQ_Baseline`, `IAQ_Resolution`, and `IAQ_Security_Faults`)—configured via `--mode baseline`, `--mode resolution`, and `--mode resolution --inject-faults`:

| Dimension | Baseline Mode (`IAQ_Baseline`)<br>`--mode baseline` (120 Cycles) | Resolution Mode (`IAQ_Resolution`)<br>`--mode resolution` (120 Cycles) | Security Fault-Injection Mode (`IAQ_Security_Faults`)<br>`--mode resolution --inject-faults` (40 Cycles) |
| :--- | :--- | :--- | :--- |
| **Stage 1: Data Race (`CP1a`)** | Cycles 1–40: `ring_mutex` **bypassed**. `Watchdog (P=40)` preempts `sensor_node (P=30)` mid-write $\rightarrow$ torn reads (`magic=0xDEADBEEF`). | `ring_mutex` (`PTHREAD_PRIO_INHERIT`) **enforced** $\rightarrow$ **0 torn reads**. | `ring_mutex` (`PTHREAD_PRIO_INHERIT`) **enforced** $\rightarrow$ **0 torn reads**. |
| **Stage 2a: Priority Inversion (`CP1b`)** | Cycles 41–70: `ring_mutex` uses `PTHREAD_PRIO_NONE`; `P=35` CPU stress thread enabled on CPU 0; `ring_mutex` is released before `MsgSend()` $\rightarrow$ pure priority inversion causes `Watchdog` to miss $D_i = 10\text{ ms}$ (`[DEADLINE MISSED!]`). | `PTHREAD_PRIO_INHERIT` boosts `sensor_node` (`P=30` $\rightarrow$ `P=40`) over `P=35` stress; `ring_mutex` released before `MsgSend()`; QNX SyncMP boosts P2 (`P=20` $\rightarrow$ `P=30`) $\rightarrow$ **0 deadline misses**. | Same `PTHREAD_PRIO_INHERIT` and QNX SyncMP guarantees as Resolution mode $\rightarrow$ **0 deadline misses**. |
| **Stage 2b: IPC Blocking (`CP2b`)** | Cycles 71–90: `P=35` stress disabled; P1 holds `ring_mutex` across `MsgSend()` while P2 executes its symmetric `7.5 ms` validation workload (within P2's `10.0 ms` budget) $\rightarrow$ transitive IPC blocking causes `Watchdog` to miss $D_i = 10\text{ ms}$ (`[DEADLINE MISSED!]`). | `ring_mutex` released *before* `MsgSend()` (decoupled from P2's `7.5 ms` validation) $\rightarrow$ **0 deadline misses**. | Same decoupled `MsgSend()` and QNX SyncMP guarantees as Resolution mode $\rightarrow$ **0 deadline misses**. |
| **Stage 3: Circular Deadlock (`CP2a`) & Fail-Safe** | Cycles 91–120: `Watchdog` locks `ring_mutex` $\rightarrow$ `alert_mutex` while `actuator_ctrl` locks `alert_mutex` $\rightarrow$ `ring_mutex` (after a `200 ms` yield). Both freeze in `MUTEX` deadlock for a 1.5 s observation window, then supervisor logs `[DEADLOCK CONFIRMED]` and prints summary. | Strict acyclic lock order (`ring_mutex` always before `alert_mutex`) + non-blocking `MsgSendPulse()` $\rightarrow$ **0 deadlocks**; completes State 0 $\rightarrow$ 1 $\rightarrow$ 2 $\rightarrow$ Watchdog `SensorNotWorking` fail-safe (Cycles 71–86) & recovery sweep. | Preserves strict acyclic lock order (`ring_mutex` $\rightarrow$ `alert_mutex`) and non-blocking `MsgSendPulse()` $\rightarrow$ **0 deadlocks** across its 40-cycle verification run. |
| **IPC Security Probes (`--inject-faults`)** | Inactive. | Inactive. | **Active** on P1 (at Cycle 10) & P3: injects all 4 attack probes into Process 2 (`ipc_security_broker`) and verifies `MsgError()` rejection without disrupting real-time guarantees:<br>1. P3 unauthorized sender PID on `MSG_TYPE_TELEMETRY` (`EACCES`)<br>2. P3 invalid session token `0x0000DEAD` on `MSG_TYPE_FETCH` (`EACCES`)<br>3. P1 replay attack `seq_num <= last_seq` (`EILSEQ`)<br>4. P1 tampered IEEE CRC-32 payload `0xBAD0C0DE` (`EBADMSG`) |

<br />

---

<br />

## 📂 Directory Structure & Diagram Mapping

To keep the repository clean and avoid scattered `.h`/`.hpp` class splits, **only one shared header (`include/common.hpp`)** is used for shared types, IPC structs, 22 CEP rules, CRC-32, and timing/CLI helpers. Each process is self-contained in a single `.cpp` file:

```txt
QNX-IAQ-Monitoring-Simulation/
├── README.md                          # System architecture & technical specification (this file)
├── README_GUIDE.md                    # Windows + Momentics IDE + VirtualBox (NAT 10.0.2.2) guide
├── README_OUTPUT.md                   # Complete planned output formats for all modes & scenarios
├── Makefile                           # QNX Momentics IDE build file (builds p1, p2, p3 into bin/)
├── assets/
│   └── system-architecture.png        # System architecture & IPC dataflow diagram
├── include/
│   └── common.hpp                     # Single shared header: structs, IPC contract, 22 CEP rules,
│                                      #   IEEE CRC-32, CLOCK_MONOTONIC/ClockCycles, RT & CLI helpers
├── src/
│   ├── p1_sensor_actuator.cpp         # Process 1: Edge sensor node, actuator control & Watchdog
│   ├── p2_ipc_security_broker.cpp     # Process 2: QNX native synchronous IPC & security gateway
│   ├── p3_telemetry_genai_client.cpp  # Process 3: Batch telemetry aggregator & UDP offloader
│   └── host_dashboard_genai.cpp       # Windows Host OS Winsock2 dashboard & GenAI advisor
├── bin/                               # Compiled QNX ELF binaries + host_dashboard_genai.exe
└── trace/
    ├── kev/                           # System Profiler .kev traces (baseline.kev, resolution.kev)
    └── logs/                          # Captured console & WCET execution logs
```

| Architecture Diagram Block(s) | C++17 File & Section Tag (`// === [DIAGRAM: ...] ===`) |
| :--- | :--- |
| `sensor_node`, `Simulated Sensors`, `Noise/Filtering`, `Threshold Evaluation`, `Ring-Buffer (Shared)`, `actuator_ctrl`, `Protected Alert State`, `Actuator Execution`, `WCET Logging`, `Watchdog`, `P=35` Stress | `src/p1_sensor_actuator.cpp` |
| `ipc_security_broker`, `name_attach()`, `_PULSE_CODE_DISCONNECT`, `MSG_TYPE_SUBSCRIBE / FETCH / TELEMETRY`, `Security Validation`, `latest_valid_telemetry` | `src/p2_ipc_security_broker.cpp` |
| `telemetry_genai_client`, `name_open()`, `MsgRegisterEvent()`, `Data Accumulation`, `Data Aggregation`, `JSON/UDP Send (10.0.2.2)` | `src/p3_telemetry_genai_client.cpp` |
| `Host OS (10.0.2.2)`: `Dashboard / GenAI Script` + `Fault-Injection Test Harness` | `src/host_dashboard_genai.cpp` + `--inject-faults` in `p1`/`p3` |

<br />

---

<br />

## 📡 Shared IPC & UDP JSON Protocol Contract

*   **QNX Named Channel**: `"iaq_security_broker"` (`/dev/name/local/iaq_security_broker`)
*   **Pulse Codes**:
    *   `kPulseCodeTimerTick` (`_PULSE_CODE_MINAVAIL + 0`): Periodic POSIX timer pulse (`sensor_node` 50 ms, `Watchdog` 150 ms).
    *   `kPulseCodeStateChange` (`_PULSE_CODE_MINAVAIL + 1`): Internal Process 1 state-flip pulse (`sensor_node` $\rightarrow$ `actuator_ctrl`).
    *   `kPulseCodeNewTelemetry` (`_PULSE_CODE_MINAVAIL + 2`): Async notification (`Process 2` $\rightarrow$ `Process 3` via `MsgDeliverEvent`).
    *   `kPulseCodeShutdown` (`_PULSE_CODE_MINAVAIL + 3`): Clean shutdown cascade pulse (`Process 1` $\rightarrow$ `Process 2` $\rightarrow$ `Process 3`).
*   **Trivially Copyable IPC Structs** (`include/common.hpp`):
    ```cpp
    constexpr std::uint32_t kRecordMagicValid = 0x5A415131U; // "ZAQ1"
    constexpr std::uint32_t kRecordMagicTorn  = 0xDEADBEEFU; // Torn-read marker in baseline CP1a

    enum class IaqMsgType : std::uint32_t {
        Subscribe = 1U, // MSG_TYPE_SUBSCRIBE
        Telemetry = 2U, // MSG_TYPE_TELEMETRY
        Fetch     = 3U, // MSG_TYPE_FETCH
        Shutdown  = 4U  // MSG_TYPE_SHUTDOWN (Process 1 -> Process 2 graceful cascade)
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
    ```
*   **Host UDP JSON Schema (`10.0.2.2:9000`)**:
    ```json
    {"batch_id":1,"samples":10,"avg_temp":24.20,"avg_hum":50.0,"avg_co2":775.4,"avg_tvoc":0.178,"avg_pm25":10.45,"avg_pm10":25.90,"max_state":0,"sensor_fault":0}
    ```

<br />

---

<br />

## 📝 Code Comment & Diagram Traceability Standard

Every file in `include/` and `src/` **must** follow this 3-tier comment standard so every block and `main()` step traces directly back to [`assets/system-architecture.png`](assets/system-architecture.png):

1.  **Tier 1 — Section Banner Comments (`// ===...===`)**: Placed above every major class/subsystem/function:
    ```cpp
    // ============================================================================
    // [DIAGRAM: Process 1 - sensor_node | Simulated Sensors -> Noise / Context Aware Filtering]
    // ============================================================================
    ```
2.  **Tier 2 — `main()` Step-by-Step Traceability Comments (`// [MAIN STEP k | DIAGRAM: ...]`)**: Every logical phase inside `main()` **must** declare its step number and exact diagram container, box, and arrow:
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
3.  **Tier 3 — Inline Engineering Comments (`// ...`)**: Explains *why* QNX SDP 8.0 APIs, priorities, lock ordering, or numbered diagram arrows (`(1)`, `(2)`, `(5)`) are used.

<br />

---

<br />

## 🛠 QNX SDP 8.0 Engineering Notes

1.  **Compiler & Linking**: Compile QNX targets with `q++ -Vgcc_ntox86_64 -std=gnu++17 -D_QNX_SOURCE -O2 -Wall -Wextra` (linking `-lsocket` for `p3_telemetry_genai_client`). `host_dashboard_genai.cpp` is excluded from the QNX `Makefile` default `all` target so Momentics IDE QNX builds never encounter Windows `<winsock2.h>`.
2.  **Single-Thread Blocking Trap in `actuator_ctrl`**: A single thread cannot block on both `MsgReceivePulse()` and `pthread_cond_wait()`. Split `actuator_ctrl` into two `P=40, SCHED_FIFO` threads: **Pulse Receiver** and **Actuator Executor**.
3.  **`MsgRegisterEvent()` (QNX SDP 8.0)**: Process 3 must call `MsgRegisterEvent(&event, broker_coid)` before sending `MSG_TYPE_SUBSCRIBE`; otherwise `MsgDeliverEvent()` fails with `EPERM`.
4.  **System Profiler `.kev` Instrumentation**: Embed `<sys/trace.h>` `trace_logf()` user events and run on an instrumented kernel (`procnto-smp-instr` / `procnto-instr`) as `root` so `baseline.kev` and `resolution.kev` capture priority inheritance and mutex contention cleanly.
