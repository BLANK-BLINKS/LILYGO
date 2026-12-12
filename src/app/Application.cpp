#include "app/Application.h"
#include "config/FirmwareConfig.h"
#include "logging/Logger.h"
#include <stdio.h>
#include <string.h>
#include <string>

Application::Application()
    : modem_(Serial1), diagnostics_(modem_),
      network_(modem_, this, NetworkServiceConfig(
          FirmwareConfig::NETWORK_STATE_POLL_MS,
          FirmwareConfig::NETWORK_TELEMETRY_INTERVAL_MS,
          FirmwareConfig::NETWORK_RETRY_BASE_MS,
          FirmwareConfig::NETWORK_RETRY_MAX_MS,
          FirmwareConfig::AT_QUERY_TIMEOUT_MS,
          FirmwareConfig::AT_COPS_TIMEOUT_MS,
          FirmwareConfig::AT_PDP_ACTIVATION_TIMEOUT_MS,
          FirmwareConfig::AT_PACKET_ATTACH_TIMEOUT_MS,
          FirmwareConfig::NETWORK_PDP_STATE_MAX_AGE_MS)) {}

void Application::setup() {
  Logger::begin(Serial);
  Logger::setLevel(LogLevel::DEBUG);
  Serial.begin(115200);
  delay(50);
  Logger::log(LogLevel::INFO, "APP", "Firmware startup");
  Logger::logf(LogLevel::INFO, "APP", "Free heap: %u", ESP.getFreeHeap());
  const bool modemReady = modem_.initialize();
  network_.begin(millis(), modemReady);
  nextDiagnosticsMs_ = millis() + FirmwareConfig::DIAGNOSTICS_INTERVAL_MS;
}

void Application::loop() {
  const uint32_t now = millis();
  network_.loop(now);
  if (static_cast<int32_t>(now - nextDiagnosticsMs_) >= 0) {
    diagnostics_.run();
    nextDiagnosticsMs_ = millis() + FirmwareConfig::DIAGNOSTICS_INTERVAL_MS;
  }
  delay(10);
}

void Application::onNetworkStateChanged(NetworkState previous, NetworkState current, const char* reason) {
  Logger::logf(LogLevel::INFO, "NET", "State %s -> %s (%s)", networkStateName(previous),
               networkStateName(current), reason);
}

void Application::onNetworkCommandResult(const char* command, const AtResult& result) {
  const LogLevel resultLevel = result.operationPending ? LogLevel::DEBUG :
                               result.success ? LogLevel::DEBUG : LogLevel::WARN;
  Logger::logf(resultLevel, "NET",
               "%s: error=%s elapsed=%lu ms attempts=%u timeouts=%u timeout-ms=%lu resync-attempts=%u recovered=%s late=%s pending=%s",
               command, atErrorName(result.error),
               static_cast<unsigned long>(result.elapsedMs), static_cast<unsigned>(result.attempts),
               static_cast<unsigned>(result.timeoutCount), static_cast<unsigned long>(result.timeoutDurationMs),
               static_cast<unsigned>(result.resyncAttempts),
               result.recovered ? "yes" : "no", result.lateResponse ? "yes" : "no",
               result.operationPending ? "yes" : "no");
  if (result.operationPending)
    Logger::logf(LogLevel::WARN, "NET", "%s remains unresolved; no new AT transaction will be sent", command);
}

void Application::onNetworkStatus(const NetworkStatus& status) {
  static std::string previousSnapshot;
  char snapshot[512];
  if (status.signal.known) {
    snprintf(snapshot, sizeof(snapshot), "SIM=%s LTE=%s packet=%s PDP-defined=%s PDP-active=%s IP=%s RSSI=%d dBm",
                 simStateName(status.sim), registrationStateName(status.registration),
                 status.packetAttached ? "attached" : "detached",
                 status.contextDefined ? "yes" : "no", status.pdpActive ? "yes" : "no",
                 status.ipAddress.c_str(), status.signal.dbm);
  } else {
    snprintf(snapshot, sizeof(snapshot), "SIM=%s LTE=%s packet=%s PDP-defined=%s PDP-active=%s IP=%s RSSI=unknown (CSQ=%d)",
                 simStateName(status.sim), registrationStateName(status.registration),
                 status.packetAttached ? "attached" : "detached",
                 status.contextDefined ? "yes" : "no", status.pdpActive ? "yes" : "no",
                 status.ipAddress.c_str(), status.signal.csq);
  }
  const char* availability = status.pdpAvailability == PdpAvailability::AVAILABLE ? "available" :
                             status.pdpAvailability == PdpAvailability::UNAVAILABLE ? "unavailable" : "unknown";
  const int used = strlen(snapshot);
  snprintf(snapshot + used, sizeof(snapshot) - static_cast<size_t>(used),
           " PDP=%s verification=%u APN=%s serving=%s SIM-SPN=%s", availability,
           static_cast<unsigned>(status.verification), status.apn.c_str(),
           status.operatorName.empty() ? "unknown" : status.operatorName.c_str(),
           status.simServiceProvider.empty() ? "unknown" : status.simServiceProvider.c_str());
  const bool changed = previousSnapshot != snapshot;
  Logger::log(changed ? LogLevel::INFO : LogLevel::DEBUG, "NET", snapshot);
  Logger::logf(changed ? LogLevel::INFO : LogLevel::DEBUG, "NET",
               "APN=%s serving-operator=%s SIM-SPN=%s PDP=%s verification=%u age=%lu ms internet=not-tested heap=%u timeouts=%lu recoveries=%lu activations=%lu late-activations=%lu",
               status.apn.c_str(), status.operatorName.empty() ? "unknown" : status.operatorName.c_str(),
               status.simServiceProvider.empty() ? "unknown" : status.simServiceProvider.c_str(), availability,
               static_cast<unsigned>(status.verification), static_cast<unsigned long>(status.pdpStateAgeMs),
               ESP.getFreeHeap(), static_cast<unsigned long>(status.counters.atTimeouts),
               static_cast<unsigned long>(status.counters.communicationRecoveries),
               static_cast<unsigned long>(status.counters.pdpActivationAttempts),
               static_cast<unsigned long>(status.counters.pdpActivationLateCompletions));
  previousSnapshot = snapshot;
}
