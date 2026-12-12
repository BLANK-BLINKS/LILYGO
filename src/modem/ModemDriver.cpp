#include "modem/ModemDriver.h"
#include "config/BoardConfig.h"
#include "config/FirmwareConfig.h"
#include "logging/Logger.h"

ModemDriver::ModemDriver(HardwareSerial& serial)
    : serial_(serial), transport_(serial), session_(transport_, this, AtSessionConfig{
          FirmwareConfig::MAX_AT_LINE_LENGTH,
          FirmwareConfig::MAX_AT_RESPONSE_LENGTH,
          FirmwareConfig::AT_RESYNC_QUIET_MS,
          FirmwareConfig::AT_RESYNC_MAX_DRAIN_MS,
          FirmwareConfig::AT_RESYNC_PROBE_TIMEOUT_MS,
          FirmwareConfig::AT_RESYNC_ATTEMPTS,
          FirmwareConfig::AT_SAFE_RETRIES,
          FirmwareConfig::AT_PDP_LATE_COMPLETION_WINDOW_MS}) {}

void ModemDriver::begin() {
  pinMode(BoardConfig::MODEM_PWRKEY_PIN, OUTPUT);
  digitalWrite(BoardConfig::MODEM_PWRKEY_PIN, HIGH);
  pinMode(BoardConfig::MODEM_FLIGHT_PIN, OUTPUT);
  digitalWrite(BoardConfig::MODEM_FLIGHT_PIN, HIGH);
  pinMode(BoardConfig::MODEM_DTR_PIN, OUTPUT);
  digitalWrite(BoardConfig::MODEM_DTR_PIN, LOW);
  pinMode(BoardConfig::MODEM_STATUS_PIN, INPUT);
  serial_.begin(BoardConfig::MODEM_BAUD, SERIAL_8N1, BoardConfig::MODEM_RX_PIN, BoardConfig::MODEM_TX_PIN);
}

bool ModemDriver::ready() const { return ready_; }
bool ModemDriver::hasPendingOperation() const { return session_.hasPendingOperation(); }
AtResult ModemDriver::pollPendingOperation() {
  const AtResult result = session_.pollPendingOperation();
  if (result.lateResponse && !result.operationPending)
    Logger::logf(result.success ? LogLevel::INFO : LogLevel::WARN, "MODEM",
                 "Late operation terminal response: error=%s total-duration=%lu ms",
                 atErrorName(result.error), static_cast<unsigned long>(result.elapsedMs));
  if (result.operationPending)
    Logger::logf(LogLevel::DEBUG, "MODEM", "Write operation still pending (%lu ms)",
                 static_cast<unsigned long>(result.elapsedMs));
  return result;
}

void ModemDriver::onAtLine(AtLineType type, const std::string& line) {
  switch (type) {
    case AtLineType::OK:
      Logger::log(LogLevel::DEBUG, "MODEM", "RX: OK");
      break;
    case AtLineType::ERROR:
      Logger::logf(LogLevel::ERROR, "MODEM", "RX error: %s", line.c_str());
      break;
    case AtLineType::URC: {
      const size_t separator = line.find(':');
      const std::string typeName = separator == std::string::npos ? line : line.substr(0, separator);
      Logger::logf(LogLevel::INFO, "MODEM", "URC received (%s; payload omitted)", typeName.c_str());
      break;
    }
    case AtLineType::QUARANTINED:
      Logger::log(LogLevel::WARN, "MODEM", "Late/stale AT response discarded (payload omitted)");
      break;
    case AtLineType::OVERFLOW:
      Logger::log(LogLevel::ERROR, "MODEM", "AT response exceeded configured buffer limit");
      break;
    case AtLineType::EMPTY:
      break;
    default:
      if (line.find("+CEREG:") == 0 || line.find("+CPSI:") == 0) {
        Logger::logf(LogLevel::DEBUG, "MODEM", "RX: %s <location fields omitted>",
                     line.substr(0, line.find(':') + 1).c_str());
        break;
      }
      Logger::logf(LogLevel::DEBUG, "MODEM", "RX: %s", line.c_str());
      break;
  }
}

void ModemDriver::onAtCommandSent(const std::string& command) {
  Logger::logf(LogLevel::DEBUG, "MODEM", "TX: %s", command.c_str());
}

AtResult ModemDriver::sendCommand(const char* command, const char* expected, uint32_t timeoutMs,
                                  AtRetryPolicy retryPolicy, uint8_t maxRetries) {
  Logger::logf(LogLevel::DEBUG, "MODEM", "AT operation start: %s timeout=%lu ms", command,
               static_cast<unsigned long>(timeoutMs));
  const AtResult result = session_.sendCommand(command, expected, timeoutMs, retryPolicy, maxRetries);
  if (result.timeout)
    Logger::logf(LogLevel::WARN, "MODEM", "AT command timed out; total-operation=%lu ms cumulative-timeout=%lu ms",
                 static_cast<unsigned long>(result.elapsedMs), static_cast<unsigned long>(result.timeoutDurationMs));
  if (result.timeoutCount)
    Logger::logf(LogLevel::WARN, "MODEM", "%u AT attempt(s) timed out; cumulative timeout=%lu ms",
                 static_cast<unsigned>(result.timeoutCount), static_cast<unsigned long>(result.timeoutDurationMs));
  if (result.error == AtError::COMMUNICATION_LOST)
    Logger::log(LogLevel::ERROR, "MODEM", "Communication synchronization could not be recovered");
  if (result.error == AtError::BUSY)
    Logger::log(LogLevel::ERROR, "MODEM", "AT transaction rejected: another transaction is active");
  if (result.error == AtError::MODEM_ERROR)
    Logger::log(LogLevel::ERROR, "MODEM", "Modem returned a terminal error");
  if (result.error == AtError::UNEXPECTED_RESPONSE)
    Logger::log(LogLevel::WARN, "MODEM", "AT response did not match the expected format");
  if (result.error == AtError::BUFFER_OVERFLOW)
    Logger::log(LogLevel::ERROR, "MODEM", "AT response buffer overflow");
  if (result.recovered)
    Logger::logf(LogLevel::INFO, "MODEM", "AT synchronization recovered after %u probe attempt(s)",
                 static_cast<unsigned>(result.resyncAttempts));
  Logger::logf(result.success ? LogLevel::DEBUG : LogLevel::WARN, "MODEM",
               "AT operation end (%lu ms, attempts=%u)", static_cast<unsigned long>(result.elapsedMs),
               static_cast<unsigned>(result.attempts));
  return result;
}

bool ModemDriver::initialize() {
  Logger::log(LogLevel::INFO, "MODEM", "Initialization start");
  begin();
  for (uint8_t attempt = 1; attempt <= FirmwareConfig::MODEM_INIT_ATTEMPTS; ++attempt) {
    Logger::logf(LogLevel::INFO, "MODEM", "AT probe attempt %u", attempt);
    if (sendCommand("AT", "OK", FirmwareConfig::AT_PROBE_TIMEOUT_MS, AtRetryPolicy::READ_ONLY, 1).success) {
      ready_ = true;
      Logger::log(LogLevel::INFO, "MODEM", "Already powered; PWRKEY not touched");
      return true;
    }
    if (attempt == 1) {
      Logger::log(LogLevel::INFO, "MODEM", "No AT response; requesting modem power-on");
      digitalWrite(BoardConfig::MODEM_PWRKEY_PIN, LOW);
      delay(FirmwareConfig::MODEM_POWERKEY_PULSE_MS);
      digitalWrite(BoardConfig::MODEM_PWRKEY_PIN, HIGH);
      const uint32_t waitStart = millis();
      while (millis() - waitStart < FirmwareConfig::MODEM_BOOT_WAIT_MS) delay(50);
    } else if (attempt < FirmwareConfig::MODEM_INIT_ATTEMPTS) delay(FirmwareConfig::RETRY_DELAY_MS);
  }
  ready_ = false;
  Logger::log(LogLevel::ERROR, "MODEM", "Initialization failed after bounded retries");
  return false;
}
