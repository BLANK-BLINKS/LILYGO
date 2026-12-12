#include "diagnostics/Diagnostics.h"
#include "config/FirmwareConfig.h"
#include "logging/Logger.h"

Diagnostics::Diagnostics(ModemDriver& modem) : modem_(modem) {}

void Diagnostics::query(const char* label, const char* command, const char* expected) {
  Logger::logf(LogLevel::INFO, "DIAG", "%s start", label);
  const AtResult result = modem_.sendCommand(command, expected, FirmwareConfig::AT_TIMEOUT_MS,
                                             AtRetryPolicy::READ_ONLY, FirmwareConfig::AT_SAFE_RETRIES);
  if (!result.response.empty()) Logger::logf(result.success ? LogLevel::INFO : LogLevel::WARN, "DIAG", "%s: %s", label, result.response.c_str());
  else if (!result.success) Logger::logf(LogLevel::WARN, "DIAG", "%s unavailable", label);
}

void Diagnostics::run() {
  Logger::log(LogLevel::INFO, "DIAG", "Diagnostics start");
  Logger::logf(LogLevel::INFO, "ESP32", "Chip: %s, revision: %u, cores: %u", ESP.getChipModel(), ESP.getChipRevision(), ESP.getChipCores());
  Logger::logf(LogLevel::INFO, "ESP32", "Heap free: %u, min: %u, max block: %u", ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
  Logger::logf(LogLevel::INFO, "ESP32", "Flash: %u bytes", ESP.getFlashChipSize());
  query("Modem model", "AT+CGMM");
  query("Modem firmware", "AT+CGMR");
  query("SIM state", "AT+CPIN?", "+CPIN:");
  query("Signal quality", "AT+CSQ", "+CSQ:");
  query("LTE registration", "AT+CEREG?", "+CEREG:");
  Logger::logf(LogLevel::INFO, "DIAG", "APN reference from firmware config: %s", FirmwareConfig::APN);
  query("Modem PDP/APN contexts (read-only)", "AT+CGDCONT?", "+CGDCONT:");
  query("PDP address", "AT+CGPADDR=1", "+CGPADDR:");
  query("GPS state", "AT+CGPS?", "+CGPS:");
  Logger::log(LogLevel::INFO, "DIAG", "Diagnostics end");
}
