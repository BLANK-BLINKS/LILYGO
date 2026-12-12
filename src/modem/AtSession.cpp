#include "modem/AtSession.h"

#include "modem/AtParser.h"

AtSession::AtSession(IAtTransport& transport, IAtEventSink* sink, const AtSessionConfig& config)
    : transport_(transport), sink_(sink), config_(config) {}

void AtSession::notify(AtLineType type, const std::string& line) {
  if (sink_) sink_->onAtLine(type, line);
}

bool AtSession::synchronized() const { return synchronized_; }
bool AtSession::hasPendingOperation() const { return pendingOperation_; }

bool AtSession::isRetrySafeCommand(const char* command) const {
  if (!command) return false;
  const std::string value(command);
  return value == "AT" || value == "AT+CPIN?" || value == "AT+CEREG?" ||
         value == "AT+CGATT?" || value == "AT+CGDCONT?" || value == "AT+CGACT?" ||
         value == "AT+CGPADDR=1" || value == "AT+CPSI?" || value == "AT+COPS?" ||
         value == "AT+CSQ" || value == "AT+CGPS?" || value == "AT+CGMM" ||
         value == "AT+CGMR" || value == "AT+CSPN?";
}

AtResult AtSession::runOnce(const char* command, const char* expected, uint32_t timeoutMs,
                            AtResponseParser* parserOut) {
  const uint32_t started = transport_.nowMs();
  AtResponseParser parser(command, expected, config_.maxLineLength, config_.maxResponseLength);
  std::string commandLine(command ? command : "");
  commandLine += "\r\n";
  if (sink_) sink_->onAtCommandSent(command ? command : "");
  transport_.write(commandLine.c_str(), commandLine.size());

  while (transport_.nowMs() - started < timeoutMs && !parser.complete()) {
    char byte = 0;
    if (!transport_.read(byte)) {
      transport_.idle(1);
      continue;
    }
    if (!parser.feed(byte)) continue;
    const AtLineType type = parser.lastLineType();
    notify(type, parser.lastLine());
  }

  AtResult result;
  result.elapsedMs = transport_.nowMs() - started;
  result.timeout = !parser.complete();
  result.response = parser.response();
  result.success = parser.success();
  result.echoSeen = parser.echoSeen();
  if (result.timeout) {
    if (parser.hasPartialLine()) notify(AtLineType::QUARANTINED, "incomplete AT response fragment at timeout");
    result.error = AtError::TIMEOUT;
    synchronized_ = false;
  } else if (parser.modemError()) {
    result.error = AtError::MODEM_ERROR;
  } else if (parser.overflowed()) {
    result.error = AtError::BUFFER_OVERFLOW;
    synchronized_ = false;
  } else if (!result.success) {
    result.error = AtError::UNEXPECTED_RESPONSE;
  }
  if (parser.echoSeen()) echoObserved_ = true;
  if (parserOut) *parserOut = parser;
  return result;
}

AtResult AtSession::pollPendingOperation() {
  AtResult result;
  if (active_.test_and_set(std::memory_order_acquire)) { result.error = AtError::BUSY; return result; }
  struct ActiveGuard { std::atomic_flag& flag; ~ActiveGuard() { flag.clear(std::memory_order_release); } } guard{active_};
  if (!pendingOperation_) { result.error = AtError::UNEXPECTED_RESPONSE; return result; }
  const uint32_t now = transport_.nowMs();
  for (uint16_t count = 0; count < 256 && !pendingParser_.complete(); ++count) {
    char byte = 0;
    if (!transport_.read(byte)) break;
    if (!pendingParser_.feed(byte)) continue;
    const AtLineType type = pendingParser_.lastLineType();
    notify(type, pendingParser_.lastLine());
  }
  result.elapsedMs = now - pendingStartedAt_;
  result.attempts = 1;
  result.lateResponse = true;
  if (pendingParser_.complete()) {
    result.success = pendingParser_.success();
    result.response = pendingParser_.response();
    result.echoSeen = pendingParser_.echoSeen();
    result.error = result.success ? AtError::NONE :
                   pendingParser_.modemError() ? AtError::MODEM_ERROR : AtError::UNEXPECTED_RESPONSE;
    pendingOperation_ = false;
    synchronized_ = true;
    return result;
  }
  if (now - pendingTimedOutAt_ >= config_.lateCompletionWindowMs) {
    pendingOperation_ = false;
    synchronized_ = false;
    requireProbeEcho_ = true;
    result.timeout = true;
    result.error = AtError::TIMEOUT;
    result.operationPending = false;
    return result;
  }
  result.error = AtError::OPERATION_PENDING;
  result.operationPending = true;
  return result;
}

bool AtSession::waitForQuietWindow(bool& sawNonUrcData) {
  const uint32_t start = transport_.nowMs();
  uint32_t lastByteAt = start;
  std::string line;
  bool discarding = false;
  const auto reportPartialLine = [&]() {
    if (discarding) {
      notify(AtLineType::QUARANTINED, "oversized incomplete late response discarded");
      sawNonUrcData = true;
      discarding = false;
      line.clear();
      return;
    }
    const std::string value = AtParser::trim(line);
    line.clear();
    if (value.empty()) return;
    if (AtParser::isUrc(value)) notify(AtLineType::URC, value);
    else {
      notify(AtLineType::QUARANTINED, "incomplete late response discarded");
      sawNonUrcData = true;
    }
  };
  while (transport_.nowMs() - start < config_.maxDrainMs) {
    char byte = 0;
    if (!transport_.read(byte)) {
      if (transport_.nowMs() - lastByteAt >= config_.quietWindowMs) {
        reportPartialLine();
        return true;
      }
      transport_.idle(1);
      continue;
    }
    lastByteAt = transport_.nowMs();
    if (byte == '\r') continue;
    if (byte != '\n') {
      if (line.size() < config_.maxLineLength) line.push_back(byte);
      else discarding = true;
      continue;
    }
    if (discarding) {
      notify(AtLineType::QUARANTINED, "oversized late response discarded");
      sawNonUrcData = true;
      discarding = false;
      line.clear();
      continue;
    }
    const std::string value = AtParser::trim(line);
    line.clear();
    if (value.empty()) continue;
    if (AtParser::isUrc(value)) {
      notify(AtLineType::URC, value);
    } else {
      notify(AtLineType::QUARANTINED, value);
      sawNonUrcData = true;
    }
  }
  reportPartialLine();
  return transport_.nowMs() - lastByteAt >= config_.quietWindowMs;
}

bool AtSession::recoverSynchronization() {
  lastResyncAttempts_ = 0;
  for (uint8_t attempt = 1; attempt <= config_.maxResyncAttempts; ++attempt) {
    ++lastResyncAttempts_;
    bool sawDataWhileDraining = false;
    if (!waitForQuietWindow(sawDataWhileDraining)) continue;

    AtResult probe = runOnce("AT", "OK", config_.resyncTimeoutMs);
    const bool echoMatches = !(echoObserved_ || requireProbeEcho_) || probe.echoSeen;
    if (!probe.success || !probe.response.empty() || !echoMatches) continue;

    bool lateDataAfterProbe = false;
    if (!waitForQuietWindow(lateDataAfterProbe)) continue;
    if (lateDataAfterProbe) continue;
    synchronized_ = true;
    requireProbeEcho_ = false;
    return true;
  }
  synchronized_ = false;
  return false;
}

AtResult AtSession::sendCommand(const char* command, const char* expected, uint32_t timeoutMs,
                                AtRetryPolicy retryPolicy, uint8_t maxRetries) {
  if (active_.test_and_set(std::memory_order_acquire)) {
    AtResult busy;
    busy.error = AtError::BUSY;
    return busy;
  }
  struct ActiveGuard {
    std::atomic_flag& flag;
    ~ActiveGuard() { flag.clear(std::memory_order_release); }
  } guard = {active_};

  if (pendingOperation_) {
    AtResult pending;
    pending.error = AtError::OPERATION_PENDING;
    pending.operationPending = true;
    return pending;
  }

  const uint32_t operationStart = transport_.nowMs();
  bool recoveredDuringOperation = false;
  uint8_t timeoutCount = 0;
  uint8_t resyncAttempts = 0;
  uint32_t timeoutDurationMs = 0;
  const uint8_t retries = (retryPolicy == AtRetryPolicy::READ_ONLY && isRetrySafeCommand(command))
                              ? (maxRetries < config_.maxReadOnlyRetries ? maxRetries : config_.maxReadOnlyRetries)
                              : 0;
  AtResult result;
  const uint8_t attemptLimit = static_cast<uint8_t>(retries + 1);
  for (uint8_t attempt = 1; attempt <= attemptLimit; ++attempt) {
    if (!synchronized_) {
      if (!recoverSynchronization()) {
        result.error = AtError::COMMUNICATION_LOST;
        result.recovered = false;
        result.elapsedMs = transport_.nowMs() - operationStart;
        result.attempts = static_cast<uint8_t>(attempt - 1);
        result.timeoutCount = timeoutCount;
        result.timeoutDurationMs = timeoutDurationMs;
        result.resyncAttempts = resyncAttempts + lastResyncAttempts_;
        return result;
      }
      resyncAttempts += lastResyncAttempts_;
      recoveredDuringOperation = true;
    }

    AtResponseParser timedOutParser("", "OK", config_.maxLineLength, config_.maxResponseLength);
    const bool trackLateWrite = command && std::string(command) == "AT+CGACT=1,1";
    result = runOnce(command, expected, timeoutMs, trackLateWrite ? &timedOutParser : nullptr);
    result.attempts = attempt;
    result.recovered = recoveredDuringOperation;
    if (result.timeout) {
      ++timeoutCount;
      timeoutDurationMs += result.elapsedMs;
    }
    if (result.timeout && trackLateWrite && attempt == attemptLimit) {
      pendingParser_ = timedOutParser;
      pendingOperation_ = true;
      pendingStartedAt_ = operationStart;
      pendingTimedOutAt_ = transport_.nowMs();
      result.operationPending = true;
      result.timeout = true;
      result.error = AtError::TIMEOUT;
      break;
    }
    result.timeoutCount = timeoutCount;
    result.timeoutDurationMs = timeoutDurationMs;
    result.resyncAttempts = resyncAttempts;
    if (result.success || result.error != AtError::TIMEOUT || attempt == attemptLimit) break;

    if (!recoverSynchronization()) {
      result.success = false;
      result.error = AtError::COMMUNICATION_LOST;
      result.recovered = false;
      result.elapsedMs = transport_.nowMs() - operationStart;
      result.resyncAttempts += lastResyncAttempts_;
      return result;
    }
    resyncAttempts += lastResyncAttempts_;
    recoveredDuringOperation = true;
  }
  result.elapsedMs = transport_.nowMs() - operationStart;
  return result;
}
