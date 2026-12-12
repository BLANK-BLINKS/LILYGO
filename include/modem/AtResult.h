#pragma once

#include <stdint.h>
#include <string>

enum class AtError {
  NONE,
  MODEM_ERROR,
  TIMEOUT,
  UNEXPECTED_RESPONSE,
  BUFFER_OVERFLOW,
  COMMUNICATION_LOST,
  BUSY,
  OPERATION_PENDING
};

inline const char* atErrorName(AtError error) {
  switch (error) {
    case AtError::NONE: return "NONE";
    case AtError::MODEM_ERROR: return "MODEM_ERROR";
    case AtError::TIMEOUT: return "TIMEOUT";
    case AtError::UNEXPECTED_RESPONSE: return "UNEXPECTED_RESPONSE";
    case AtError::BUFFER_OVERFLOW: return "BUFFER_OVERFLOW";
    case AtError::COMMUNICATION_LOST: return "COMMUNICATION_LOST";
    case AtError::BUSY: return "BUSY";
    case AtError::OPERATION_PENDING: return "OPERATION_PENDING";
  }
  return "UNKNOWN";
}

struct AtResult {
  bool success = false;
  bool timeout = false;
  std::string response;
  uint32_t elapsedMs = 0;
  uint8_t attempts = 0;
  uint8_t timeoutCount = 0;
  uint8_t resyncAttempts = 0;
  uint32_t timeoutDurationMs = 0;
  bool recovered = false;
  bool operationPending = false;
  bool lateResponse = false;
  bool echoSeen = false;
  AtError error = AtError::NONE;
};
