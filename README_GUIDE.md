# User Guide: Windows + QNX Momentics IDE + Oracle VirtualBox (`NAT 10.0.2.2`)

This guide provides step-by-step instructions for installing, building, running, and profiling the **QNX IAQ Monitoring Simulation** (100% C++17 QNX Neutrino RTOS SIL System) on **Windows 10/11** using **QNX Momentics IDE**, **QNX® SDP 8.0**, and **Oracle VirtualBox (`x86_64`)**.

---

## 1. Prerequisites & Windows Installation

### 1.1 QNX

- **License:**

  1. Register or sign in at `https://www.qnx.com/account/login.html`.
  2. Go to the **QNX account portal** after signing in.
  3. Open **QNX License Management** and request/activate a free **Non-Commercial Academic License**.

- **QNX Software Center (QSC):**

  1. Download, install, open **QNX Software Center (QSC)** for Windows, and log in with your QNX credentials.
  2. Click **+ Add Installation** and install:
     - **QNX® Software Development Platform 8.0**
     - **QNX Momentics IDE 8.0.3**

### 1.2 Oracle VirtualBox

1. Download and install **Oracle VirtualBox** for Windows.
2. Press `Win + S` and open **Edit the system environment variables**.
3. Stay on the **Advanced** tab and click **Environment Variables...**.
4. Go to the **System variables** panel in the bottom half of the window.
5. Select **`Path`** and click **Edit...**.
6. In the **Edit environment variable** window, click **New**.
7. Add your VirtualBox installation folder (e.g., `C:\Program Files\Oracle\VirtualBox` or `D:\Oracle\VirtualBox`).
8. Click **OK** on each dialog to save.
9. Restart **QNX Momentics IDE** if it was already open.

### 1.3 Windows C++17 Compiler

Ensure **MinGW-w64 (`g++`)** or **Visual Studio (`cl.exe`)** is available in Windows PowerShell to compile `src/host_dashboard_genai.cpp`.

*(Note: If `bin/host_dashboard_genai.exe` already exists in `bin/`, you can skip this section.)*

---

## 2. Environment Setup

### 2.1 QNX

1. Open **QNX Momentics IDE** and select a workspace folder.
2. Go to the **top toolbar** (the Launch Bar, next to the **"on:"** word).
3. Open the **Launch Target** dropdown and click **New Launch Target...**.
4. Select **QNX Virtual Machine Target**.
5. Set:
   - **Target Name:** `vm1`
   - **VM Platform:** `vbox`
   - **CPU Architecture:** `x86_64`
6. Click **Finish** and wait for generation to complete.

### 2.2 VirtualBox

1. Power off `vm1` if it is running and open **Oracle VirtualBox Manager**.
2. Go to the **left Machines list** and select **`vm1`**.
3. Go to the **top toolbar** and click **Settings**.
4. Go to the **left sidebar** and select **Network**.
5. Open the **Adapter 1** tab, check **Enable Network Adapter**, set **Attached to:** **`Host-Only Adapter`** (`VirtualBox Host-Only Ethernet Adapter`), and set **Advanced $\rightarrow$ Adapter Type:** **`Paravirtualized Network (virtio-net)`**.
6. Open the **Adapter 2** tab, check **Enable Network Adapter**, set **Attached to:** **`NAT`**, set **Advanced $\rightarrow$ Adapter Type:** **`Paravirtualized Network (virtio-net)`**, and check **Cable Connected**.
7. Click **OK** at the bottom-right.
8. While `vm1` is powered off, open **Windows PowerShell (Administrator)** and run these two one-time commands:

   ```powershell
   VBoxManage modifyvm vm1 --nat-net2="10.0.2.0/24" --nat-localhostreachable2=on
   New-NetFirewallRule -DisplayName "QNX IAQ UDP 9000" -Direction Inbound -Protocol UDP -LocalPort 9000 -Action Allow
   ```

---

## 3. Building the Project in QNX Momentics IDE

### 3.1 Build QNX Targets in Momentics IDE

1. Clone or extract the repository to a local folder on your PC.
2. Open **QNX Momentics IDE** and go to the **top menu bar**.
3. Click **File $\rightarrow$ Import...**.
4. Expand **C/C++**, select **Existing Code as Makefile Project**, and click **Next**.
5. Configure:
   - **Project Name:** `QNX-IAQ-Monitoring-Simulation`
   - **Existing Code Location:** Your project location
   - **Languages:** check **C** and **C++**
   - **Toolchain for Indexer Settings:** **`QNX QCC`**
6. Click **Finish**.
7. Go to the **Project Explorer** panel on the left.
8. Right-click **`QNX-IAQ-Monitoring-Simulation`** and click **Properties**.
9. Go to the **left sidebar** of the **Properties** dialog, expand **C/C++ Build**, and select **Tool Chain Editor**.
10. Set **Current builder** to **`Gnu Make Builder`** and click **Apply**.
11. In the **left sidebar**, click **C/C++ Build**, then open the **Builder Settings** tab.
12. Uncheck **Generate Makefiles automatically** under **Makefile generation**.
13. Set **Build directory** to **`${workspace_loc:/QNX-IAQ-Monitoring-Simulation}`** (remove any trailing `/Default`).
14. Click **Apply and Close**.
15. Go to the **top menu bar** of QNX Momentics IDE.
16. Click **Project $\rightarrow$ Clean...**, select **`QNX-IAQ-Monitoring-Simulation`**, and click **Clean**.
17. Click **Project $\rightarrow$ Build All**.

    *(Note: If `bin/` already has up-to-date binaries, `make: Nothing to be done for 'all'` is expected; run **Clean** first to force a full rebuild.)*

18. Go to the **Console** panel at the bottom (**CDT Build Console**).
19. Verify **0 errors, 0 warnings** and confirm these 3 QNX ELF (`x86_64`) binaries are generated in `bin/`:
    - `bin/p1_sensor_actuator`
    - `bin/p2_ipc_security_broker`
    - `bin/p3_telemetry_genai_client`

### 3.2 Build Windows Host Dashboard (`bin\host_dashboard_genai.exe`)

Open **Windows PowerShell** in the project root folder and compile with MinGW-w64 `g++` (or MSVC `cl`):

```powershell
g++ -std=c++17 -O2 -Iinclude src/host_dashboard_genai.cpp -o bin/host_dashboard_genai.exe -lws2_32
```

*(Note: If `bin/host_dashboard_genai.exe` already exists in `bin/`, you can skip this section.)*

---

## 4. Running & Profiling the System (QNX Momentics IDE)

There are **3 execution scenarios** you can launch from Momentics IDE:
- **`IAQ_Resolution` (`--mode resolution`):** Normal QNX real-time mode with `PTHREAD_PRIO_INHERIT`, strict lock ordering, and Watchdog fail-safe/recovery (**0 deadline misses, 0 data races, 0 deadlocks**).
- **`IAQ_Baseline` (`--mode baseline`):** 3-stage concurrency fault benchmark demonstrating an unsynchronized Ring-Buffer data race, priority inversion + IPC blocking (`[DEADLINE MISSED!]`), and a circular mutex deadlock (`[DEADLOCK CONFIRMED]`).
- **`IAQ_Security_Faults` (`--mode resolution --inject-faults`):** Verifies Process 2's IPC security gateway rejecting all 4 attack probes (unauthorized PID, invalid session token, replay `seq_num`, and tampered CRC-32) with `MsgError()`.

### 4.1 Create the 9 Run Configurations

1. Go to the **top menu bar** in **QNX Momentics IDE**.
2. Click **Run $\rightarrow$ Run Configurations...**.
3. Go to the **left sidebar** of the **Run Configurations** dialog.
4. Double-click **C/C++ QNX Application** — a new **`New_configuration`** entry appears underneath it.
5. Select the new **`New_configuration`** entry.
6. Go to the **right pane** of the dialog.
7. Change **Name** at the top to the corresponding **Name** in the table below.
8. Open the **Main** tab.
9. Next to **Project**, click **Browse...**, select **`QNX-IAQ-Monitoring-Simulation`**, and click **OK**.
10. Next to **C/C++ Application**, click **Search Project...**, select the corresponding binary from the table below, and click **OK**.
11. Confirm **Target** is set to **`vm1`** (if displayed).
12. Switch to the **Arguments** tab.
13. Replace **C/C++ Program Arguments** with the corresponding arguments from the table below.
14. Switch to the **Common** tab.
15. Under **Standard Input and Output**, check **Output File** and paste the corresponding **Output File** path from the table below (keep **Allocate console** checked so output still appears in the Console panel).
16. Click **Apply** at the bottom-right.
17. Repeat Steps 3–16 until all **9** configurations in the table below are created.

| Name | C/C++ Application | C/C++ Program Arguments | Output File |
| :--- | :--- | :--- | :--- |
| `p2_resolution` | `bin/p2_ipc_security_broker` | `--mode resolution` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/resolution_p2_${current_date:yyyyMMdd-HHmmss}.log` |
| `p2_baseline` | `bin/p2_ipc_security_broker` | `--mode baseline` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/baseline_p2_${current_date:yyyyMMdd-HHmmss}.log` |
| `p2_faults` | `bin/p2_ipc_security_broker` | `--mode resolution` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/faults_p2_${current_date:yyyyMMdd-HHmmss}.log` |
| `p3_resolution` | `bin/p3_telemetry_genai_client` | `--mode resolution --host 10.0.2.2 --port 9000` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/resolution_p3_${current_date:yyyyMMdd-HHmmss}.log` |
| `p3_baseline` | `bin/p3_telemetry_genai_client` | `--mode baseline --host 10.0.2.2 --port 9000` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/baseline_p3_${current_date:yyyyMMdd-HHmmss}.log` |
| `p3_faults` | `bin/p3_telemetry_genai_client` | `--mode resolution --host 10.0.2.2 --port 9000 --inject-faults` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/faults_p3_${current_date:yyyyMMdd-HHmmss}.log` |
| `p1_resolution` | `bin/p1_sensor_actuator` | `--mode resolution --cycles 120` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/resolution_p1_${current_date:yyyyMMdd-HHmmss}.log` |
| `p1_baseline` | `bin/p1_sensor_actuator` | `--mode baseline --cycles 120` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/baseline_p1_${current_date:yyyyMMdd-HHmmss}.log` |
| `p1_faults` | `bin/p1_sensor_actuator` | `--mode resolution --cycles 40 --inject-faults` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation/trace/logs}/faults_p1_${current_date:yyyyMMdd-HHmmss}.log` |

### 4.2 Create the 3 Kernel Event Trace (`.kev`) Configurations

1. Go to the **top-left search bar** in **QNX Momentics IDE** and search for **`Target Navigator`** to open it.
2. In **Target Navigator**, right-click **`vm1`** and click **Log With $\rightarrow$ Log Configuration**.
3. Go to the **left sidebar** of the dialog.
4. Double-click **Kernel Event Trace** — a new **`New_configuration`** entry appears underneath it.
5. Select the new **`New_configuration`** entry.
6. Go to the **right pane** of the dialog.
7. Open the **Main** tab.
8. Change **Name** to the corresponding **Name** in the table below.
9. Set **Save Log in** to **`${workspace_loc:/QNX-IAQ-Monitoring-Simulation}/trace/kev`**.
10. Switch to the **Trace Settings** tab.
11. Under **Tracing duration**, set **Period of time (in seconds)** to the value in the table below.
12. Click **Apply** at the bottom-right.
13. Repeat Steps 4–12 until all **3** trace configurations in the table below are created.
14. Click **Close** at the bottom-right.

| Name | Save Log in | Period of time (in seconds) |
| :--- | :--- | :--- |
| `trace_resolution` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation}/trace/kev` | `8` |
| `trace_baseline` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation}/trace/kev` | `8` |
| `trace_faults` | `${workspace_loc:/QNX-IAQ-Monitoring-Simulation}/trace/kev` | `8` |

### 4.3 Create the 3 Launch Groups

1. Open the **Run Configurations** dialog if it is not already open (go to the **top menu bar** and click **Run $\rightarrow$ Run Configurations...**).
2. Go to the **left sidebar** of the dialog.
3. Double-click **Launch Group** — a new **`New_configuration`** entry appears underneath it.
4. Select the new **`New_configuration`** entry.
5. Go to the **right pane** of the dialog.
6. Change **Name** at the top to the Launch Group name in the table below (`IAQ_Resolution`, `IAQ_Baseline`, or `IAQ_Security_Faults`).
7. Open the **Launches** tab.
8. Click **Add...** to open the **Add Launch Configuration** dialog, then add the **4** entries for that Launch Group in order (select the **Configuration**, set **Launch Mode** and **Post launch action**, and click **OK**).
9. Click **Apply** at the bottom-right.
10. Repeat Steps 3–9 until all **3** Launch Groups in the table below are created.
11. Click **Close** at the bottom-right.

| Launch Group (`Name`) | Order | Configuration | Launch Mode | Post launch action |
| :--- | :---: | :--- | :---: | :--- |
| **`IAQ_Resolution`** | 1 | `p2_resolution` | `Run` | `Delay` (`1` second) |
| | 2 | `p3_resolution` | `Run` | `Delay` (`1` second) |
| | 3 | `trace_resolution` | `Log` | `Delay` (`1` second) |
| | 4 | `p1_resolution` | `Run` | `None` |
| **`IAQ_Baseline`** | 1 | `p2_baseline` | `Run` | `Delay` (`1` second) |
| | 2 | `p3_baseline` | `Run` | `Delay` (`1` second) |
| | 3 | `trace_baseline` | `Log` | `Delay` (`1` second) |
| | 4 | `p1_baseline` | `Run` | `None` |
| **`IAQ_Security_Faults`** | 1 | `p2_faults` | `Run` | `Delay` (`1` second) |
| | 2 | `p3_faults` | `Run` | `Delay` (`1` second) |
| | 3 | `trace_faults` | `Log` | `Delay` (`1` second) |
| | 4 | `p1_faults` | `Run` | `None` |

### 4.4 Launch the System

1. Open **Windows PowerShell** in the project root folder and start `.\bin\host_dashboard_genai.exe 9000` (see [`README_OUTPUT.md`](README_OUTPUT.md) for expected outputs).
2. Go to the **top toolbar** in **QNX Momentics IDE**.
3. Click the dropdown arrow next to the green **Run** icon, select **`IAQ_Resolution`**, **`IAQ_Baseline`**, or **`IAQ_Security_Faults`**, and click **Run** (this automatically starts **P2**, **P3**, begins recording the `.kev` trace, and runs **P1** in fixed order).

### 4.5 View Each Process's Console Output

1. After launching a Launch Group, go to the **Console** panel at the bottom of **QNX Momentics IDE**.
2. Look at the **top-right toolbar** inside the **Console** panel.
3. Click **Display Selected Console** to switch between `p2_ipc_security_broker`, `p3_telemetry_genai_client`, and `p1_sensor_actuator` and view each process's output.
4. Click **Pin Console** directly to the left of **Display Selected Console** if you want to pin the current console and stop Momentics IDE from auto-switching when another process prints output.

> **Note:** Once **P1** finishes its run, it automatically notifies **P2** and **P3** to shut down cleanly. Only if you need to stop a Launch Group early before switching, go to the **Console** panel at the bottom and click the red **Terminate** button to stop any remaining processes.

---

## 5. Output Files (`.log` & `.kev`)

### 5.1 Console Log Files (`trace/logs/`)

After running any Launch Group in **QNX Momentics IDE**, the console outputs for **P1**, **P2**, and **P3** are automatically generated and saved inside **`trace/logs/`** (named `<mode>_<process>_<yyyyMMdd-HHmmss>.log`).

1. Go to the **Project Explorer** panel on the left in **QNX Momentics IDE**.
2. Expand **`QNX-IAQ-Monitoring-Simulation`** and open the **`trace/logs/`** folder (if newly generated `.log` files are not visible yet, right-click **`trace/logs/`** and click **Refresh**).
3. Double-click any `.log` file to view the saved output for **P1**, **P2**, or **P3**.

> **Note:** The Windows Host Dashboard (`host_dashboard_genai.exe`) runs in **Windows PowerShell** and does **not** automatically generate a `.log` file. If you need to save its output, manually copy it from the PowerShell window.

### 5.2 Kernel Event Trace Files (`trace/kev/`)

After running any Launch Group, **QNX Momentics IDE** automatically generates and saves the recorded `.kev` trace file inside **`trace/kev/`** (named `vm1-trace-<yyMMdd>-<HHmmss>.kev`).

1. Go to the **Project Explorer** panel on the left in **QNX Momentics IDE**.
2. Expand **`QNX-IAQ-Monitoring-Simulation`** and open the **`trace/kev/`** folder (if a newly recorded `.kev` file is not visible yet, right-click **`trace/kev/`** and click **Refresh**).
3. Drag and drop the corresponding `.kev` file from **`trace/kev/`** into the **center editor area** of **QNX Momentics IDE** to open its timeline graph.
4. Inspect the trace timeline (you can search for the embedded user events `SENSOR_CYCLE`, `WD_OK` / `WD_MISS`, and `ACTUATOR_OK` / `ACTUATOR_MISS` to locate active cycles):
   - **Baseline `.kev`:** Shows the `P=35` stress thread preempting `sensor_node (P=30)` while `Watchdog (P=40)` is blocked on `ring_mutex`, followed by `MUTEX` deadlock in Stage 3.
   - **Resolution `.kev`:** Shows `PTHREAD_PRIO_INHERIT` boosting `sensor_node` from `P=30` to `P=40` over `P=35` stress, keeping `Watchdog` & `actuator_ctrl` under $D_i = 10\text{ ms}$.
