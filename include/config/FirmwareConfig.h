#pragma once

#include <stdint.h>

namespace FirmwareConfig {
constexpr uint32_t AT_TIMEOUT_MS = 2500;
constexpr uint32_t AT_PROBE_TIMEOUT_MS = 700;
constexpr uint32_t MODEM_BOOT_WAIT_MS = 12000;
constexpr uint32_t MODEM_POWERKEY_PULSE_MS = 1200;
constexpr uint32_t RETRY_DELAY_MS = 1000;
constexpr uint8_t MODEM_INIT_ATTEMPTS = 3;
constexpr uint16_t MAX_AT_LINE_LENGTH = 256;
constexpr uint16_t MAX_AT_RESPONSE_LENGTH = 1024;
constexpr uint16_t AT_RESYNC_QUIET_MS = 250;
constexpr uint16_t AT_RESYNC_MAX_DRAIN_MS = 1800;
constexpr uint16_t AT_RESYNC_PROBE_TIMEOUT_MS = 900;
constexpr uint8_t AT_RESYNC_ATTEMPTS = 2;
constexpr uint8_t AT_SAFE_RETRIES = 1;
constexpr const char* APN = "internet.itelcel.com";

constexpr uint16_t AT_QUERY_TIMEOUT_MS = 2500;
constexpr uint16_t AT_COPS_TIMEOUT_MS = 3500;
constexpr uint16_t AT_PDP_ACTIVATION_TIMEOUT_MS = 10000;
constexpr uint32_t AT_PDP_LATE_COMPLETION_WINDOW_MS = 60000;
constexpr uint16_t AT_PACKET_ATTACH_TIMEOUT_MS = 12000;
constexpr uint16_t NETWORK_STATE_POLL_MS = 30000;
constexpr uint32_t NETWORK_TELEMETRY_INTERVAL_MS = 120000;
constexpr uint32_t NETWORK_PDP_STATE_MAX_AGE_MS = 120000;
constexpr uint16_t PDP_ACTIVATION_PENDING_POLL_MS = 250;
constexpr uint16_t NETWORK_RETRY_BASE_MS = 2000;
constexpr uint32_t NETWORK_RETRY_MAX_MS = 60000;
constexpr uint32_t DIAGNOSTICS_INTERVAL_MS = 300000;
}  // namespace FirmwareConfig
