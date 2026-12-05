SHELL := sh

# ============================================================================
# QNX IAQ Monitoring Simulation (QNX Neutrino RTOS SDP 8.0) — Root Makefile
# Designed for QNX Momentics IDE ("Existing Code as Makefile Project" / QNX QCC).
# Default `all` builds ONLY QNX ELF binaries so Momentics IDE never touches <winsock2.h>.
# ============================================================================

CXX      := q++
QNX_ARCH ?= gcc_ntox86_64
CXXFLAGS := -V$(QNX_ARCH) -std=gnu++17 -D_QNX_SOURCE -O2 -Wall -Wextra -Iinclude

BIN_DIR  := bin
INC_DIR  := include
SRC_DIR  := src

P1_BIN   := $(BIN_DIR)/p1_sensor_actuator
P2_BIN   := $(BIN_DIR)/p2_ipc_security_broker
P3_BIN   := $(BIN_DIR)/p3_telemetry_genai_client
HOST_BIN := $(BIN_DIR)/host_dashboard_genai.exe

.PHONY: all host clean

all: $(BIN_DIR) $(P1_BIN) $(P2_BIN) $(P3_BIN)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(P1_BIN): $(SRC_DIR)/p1_sensor_actuator.cpp $(INC_DIR)/common.hpp | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $< -o $@

$(P2_BIN): $(SRC_DIR)/p2_ipc_security_broker.cpp $(INC_DIR)/common.hpp | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $< -o $@

$(P3_BIN): $(SRC_DIR)/p3_telemetry_genai_client.cpp $(INC_DIR)/common.hpp | $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $< -o $@ -lsocket

# Optional Windows Host Dashboard target (compile on Windows PowerShell with MinGW-w64 g++).
host: $(BIN_DIR)
	g++ -std=c++17 -O2 -Wall -Wextra -I$(INC_DIR) $(SRC_DIR)/host_dashboard_genai.cpp -o $(HOST_BIN) -lws2_32

clean:
	rm -f $(P1_BIN) $(P2_BIN) $(P3_BIN)
