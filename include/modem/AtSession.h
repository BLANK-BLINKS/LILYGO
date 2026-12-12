#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>
#include <string>

#include "modem/AtResponseParser.h"
#include "modem/AtResult.h"

class IAtTransport {
 public:
  virtual ~IAtTransport() {}
  virtual void write(const char* data, size_t length) = 0;
  virtual bool read(char& byte) = 0;
  virtual uint32_t nowMs() const = 0;
  virtual void idle(uint16_t durationMs) = 0;
};

class IAtEventSink {
 public:
  virtual ~IAtEventSink() {}
  virtual void onAtLine(AtLineType type, const std::string& line) = 0;
  virtual void onAtCommandSent(const std::string& command) { (void)command; }
};

enum class AtRetryPolicy { NEVER, READ_ONLY };

struct AtSessionConfig {
  AtSessionConfig(uint16_t lineLength = 256, uint16_t responseLength = 1024,
                  uint16_t quietWindow = 250, uint16_t drainMaximum = 1500,
                  uint16_t probeTimeout = 1000, uint8_t resyncAttempts = 2,
                  uint8_t safeRetries = 1, uint32_t pendingWindow = 60000)
      : maxLineLength(lineLength), maxResponseLength(responseLength),
        quietWindowMs(quietWindow), maxDrainMs(drainMaximum),
        resyncTimeoutMs(probeTimeout), maxResyncAttempts(resyncAttempts),
        maxReadOnlyRetries(safeRetries), lateCompletionWindowMs(pendingWindow) {}
  uint16_t maxLineLength;
  uint16_t maxResponseLength;
  uint16_t quietWindowMs;
  uint16_t maxDrainMs;
  uint16_t resyncTimeoutMs;
  uint8_t maxResyncAttempts;
  uint8_t maxReadOnlyRetries;
  uint32_t lateCompletionWindowMs;
};

class AtSession {
 public:
  explicit AtSession(IAtTransport& transport, IAtEventSink* sink = nullptr,
                     const AtSessionConfig& config = AtSessionConfig());

  AtResult sendCommand(const char* command, const char* expected, uint32_t timeoutMs,
                       AtRetryPolicy retryPolicy = AtRetryPolicy::NEVER,
                       uint8_t maxRetries = 0);
  bool synchronized() const;
  bool hasPendingOperation() const;
  AtResult pollPendingOperation();

 private:
  IAtTransport& transport_;
  IAtEventSink* sink_;
  AtSessionConfig config_;
  std::atomic_flag active_ = ATOMIC_FLAG_INIT;
  bool synchronized_ = true;
  bool requireProbeEcho_ = false;
  bool echoObserved_ = false;
  uint8_t lastResyncAttempts_ = 0;
  bool pendingOperation_ = false;
  uint32_t pendingStartedAt_ = 0;
  uint32_t pendingTimedOutAt_ = 0;
  AtResponseParser pendingParser_{"", "OK", 256, 1024};

  AtResult runOnce(const char* command, const char* expected, uint32_t timeoutMs,
                   AtResponseParser* parserOut = nullptr);
  bool recoverSynchronization();
  bool waitForQuietWindow(bool& sawNonUrcData);
  bool isRetrySafeCommand(const char* command) const;
  void notify(AtLineType type, const std::string& line);
};
