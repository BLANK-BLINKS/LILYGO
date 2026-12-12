#pragma once

#include <stdint.h>

namespace BoardConfig {
constexpr uint8_t MODEM_RX_PIN = 26;
constexpr uint8_t MODEM_TX_PIN = 27;
constexpr uint8_t MODEM_PWRKEY_PIN = 4;
constexpr uint8_t MODEM_FLIGHT_PIN = 25;
constexpr uint8_t MODEM_DTR_PIN = 32;
constexpr uint8_t MODEM_STATUS_PIN = 34;
constexpr uint32_t MODEM_BAUD = 115200;
constexpr uint32_t CONSOLE_BAUD = 115200;
}  // namespace BoardConfig
