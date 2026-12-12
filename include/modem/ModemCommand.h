#pragma once

#include "modem/AtResult.h"
#include "modem/AtSession.h"

class IModemCommand {
 public:
  virtual ~IModemCommand() {}
  virtual AtResult sendCommand(const char* command, const char* expected,
                               uint32_t timeoutMs,
                               AtRetryPolicy retryPolicy = AtRetryPolicy::NEVER,
                               uint8_t maxRetries = 0) = 0;
  virtual bool hasPendingOperation() const { return false; }
  virtual AtResult pollPendingOperation() {
    AtResult result; result.error = AtError::OPERATION_PENDING; result.operationPending = true; return result;
  }
};
