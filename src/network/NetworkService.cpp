#include "network/NetworkService.h"

#include "config/FirmwareConfig.h"
#include "network/NetworkParser.h"

NetworkService::NetworkService(IModemCommand& modem, INetworkObserver* observer,
                               const NetworkServiceConfig& config)
    : modem_(modem), observer_(observer), config_(config),
      simBackoff_(config.retryBaseMs, config.retryMaxMs),
      networkBackoff_(config.retryBaseMs, config.retryMaxMs) {}

bool NetworkService::due(uint32_t nowMs, uint32_t deadline) const {
  return static_cast<int32_t>(nowMs - deadline) >= 0;
}

void NetworkService::transition(NetworkState next, const char* reason, uint32_t nowMs, uint32_t delayMs) {
  if (state_ != next) {
    const NetworkState previous = state_;
    state_ = next;
    if (observer_) observer_->onNetworkStateChanged(previous, next, reason);
  }
  nextActionAt_ = nowMs + delayMs;
}

void NetworkService::publishStatus() {
  if (observer_) observer_->onNetworkStatus(status_);
}

void NetworkService::confirmPdp(PdpAvailability availability, uint32_t nowMs, VerificationState verification) {
  status_.pdpAvailability = availability;
  status_.pdpReady = availability == PdpAvailability::AVAILABLE;
  status_.verification = verification;
  if (availability != PdpAvailability::UNKNOWN) {
    status_.hasPdpStateTimestamp = true;
    status_.pdpStateUpdatedAtMs = nowMs;
    status_.pdpStateAgeMs = 0;
  } else if (status_.hasPdpStateTimestamp) {
    status_.pdpStateAgeMs = nowMs - status_.pdpStateUpdatedAtMs;
  }
  if (verification == VerificationState::SUCCEEDED) {
    status_.hasSuccessfulPdpVerification = true;
    status_.lastSuccessfulPdpVerificationMs = nowMs;
  }
}

AtResult NetworkService::query(const char* command, const char* expected, uint32_t timeoutMs,
                               AtRetryPolicy retryPolicy) {
  const uint8_t safeRetries = retryPolicy == AtRetryPolicy::READ_ONLY ? FirmwareConfig::AT_SAFE_RETRIES : 0;
  const AtResult result = modem_.sendCommand(command, expected, timeoutMs, retryPolicy, safeRetries);
  status_.counters.atTimeouts += result.timeoutCount;
  if (result.recovered) ++status_.counters.communicationRecoveries;
  if (observer_) observer_->onNetworkCommandResult(command, result);
  return result;
}

void NetworkService::startRecovery(const char* reason, NetworkState returnTo, uint32_t nowMs, bool attach) {
  recoveryReturnState_ = returnTo;
  recoveryAttach_ = attach;
  transition(NetworkState::RECOVERING, reason, nowMs, networkBackoff_.next());
}

void NetworkService::handleQueryFailure(const AtResult& result, const char* reason,
                                        NetworkState returnTo, uint32_t nowMs,
                                        bool tolerateModemError) {
  if (result.error == AtError::COMMUNICATION_LOST) {
    confirmPdp(PdpAvailability::UNKNOWN, nowMs, VerificationState::FAILED);
    publishStatus();
  }
  if (result.error == AtError::MODEM_ERROR && tolerateModemError) return;
  if (result.error == AtError::MODEM_ERROR) {
    transition(NetworkState::DISCONNECTED, reason, nowMs, networkBackoff_.next());
    return;
  }
  startRecovery(reason, returnTo, nowMs);
}

void NetworkService::begin(uint32_t nowMs, bool modemReady) {
  begun_ = true;
  state_ = NetworkState::INITIALIZING;
  transition(modemReady ? NetworkState::CHECKING_SIM : NetworkState::RECOVERING,
             modemReady ? "Modem initialized" : "Modem not responding", nowMs);
  recoveryReturnState_ = NetworkState::CHECKING_SIM;
}

NetworkState NetworkService::state() const { return state_; }
const NetworkStatus& NetworkService::status() const { return status_; }

void NetworkService::loop(uint32_t nowMs) {
  if (!begun_) return;
  if (status_.hasPdpStateTimestamp) {
    status_.pdpStateAgeMs = nowMs - status_.pdpStateUpdatedAtMs;
    if (status_.pdpAvailability == PdpAvailability::AVAILABLE &&
        status_.pdpStateAgeMs > config_.pdpStateMaxAgeMs) {
      confirmPdp(PdpAvailability::UNKNOWN, nowMs, VerificationState::STALE);
      publishStatus();
    }
  }
  if (!due(nowMs, nextActionAt_)) return;

  switch (state_) {
    case NetworkState::INITIALIZING:
      transition(NetworkState::CHECKING_SIM, "Starting LTE state checks", nowMs);
      return;

    case NetworkState::CHECKING_SIM: {
      const AtResult result = query("AT+CPIN?", "+CPIN:", config_.queryTimeoutMs);
      if (!result.success) {
        if (result.error == AtError::MODEM_ERROR) {
          status_.sim = SimState::NOT_INSERTED;
          confirmPdp(PdpAvailability::UNAVAILABLE, nowMs, VerificationState::FAILED);
          status_.ipAddress.clear();
          publishStatus();
          transition(NetworkState::SIM_UNAVAILABLE, "SIM query returned terminal error", nowMs, simBackoff_.next());
        } else handleQueryFailure(result, "SIM status query failed", NetworkState::CHECKING_SIM, nowMs);
        return;
      }
      if (!NetworkParser::parseSimState(result.response, status_.sim)) {
        handleQueryFailure(AtResult(), "SIM response was malformed", NetworkState::CHECKING_SIM, nowMs);
        return;
      }
      publishStatus();
      status_.verification = VerificationState::IN_PROGRESS;
      if (status_.sim == SimState::READY) {
        simBackoff_.reset();
        transition(NetworkState::REGISTERING, "SIM ready", nowMs);
      } else {
        confirmPdp(PdpAvailability::UNAVAILABLE, nowMs, VerificationState::FAILED);
        status_.ipAddress.clear();
        transition(NetworkState::SIM_UNAVAILABLE, simStateName(status_.sim), nowMs, simBackoff_.next());
        publishStatus();
      }
      return;
    }

    case NetworkState::SIM_UNAVAILABLE:
      transition(NetworkState::CHECKING_SIM, "Retrying SIM check", nowMs);
      return;

    case NetworkState::REGISTERING: {
      const AtResult result = query("AT+CEREG?", "+CEREG:", config_.queryTimeoutMs);
      if (!result.success) {
        handleQueryFailure(result, "LTE registration query failed", NetworkState::REGISTERING, nowMs);
        return;
      }
      if (!NetworkParser::parseRegistration(result.response, status_.registration)) {
        handleQueryFailure(AtResult(), "LTE registration response was malformed", NetworkState::REGISTERING, nowMs);
        return;
      }
      publishStatus();
      if (status_.registration == RegistrationState::HOME || status_.registration == RegistrationState::ROAMING) {
        networkBackoff_.reset();
        pdpStep_ = 0;
        transition(NetworkState::CHECKING_PDP, "Registered on home or roaming network", nowMs);
      } else {
        confirmPdp(PdpAvailability::UNAVAILABLE, nowMs, VerificationState::FAILED);
        status_.ipAddress.clear();
        transition(NetworkState::NO_COVERAGE, registrationStateName(status_.registration), nowMs, networkBackoff_.next());
        publishStatus();
      }
      return;
    }

    case NetworkState::NO_COVERAGE:
      transition(NetworkState::REGISTERING, "Retrying LTE registration", nowMs);
      return;

    case NetworkState::CHECKING_PDP: {
      if (pdpStep_ == 0) {
        const AtResult result = query("AT+CGATT?", "+CGATT:", config_.queryTimeoutMs);
        if (!result.success || !NetworkParser::parsePacketAttachment(result.response, status_.packetAttached)) {
          handleQueryFailure(result, "Packet-domain attachment check failed", NetworkState::CHECKING_PDP, nowMs);
          return;
        }
        publishStatus();
        if (!status_.packetAttached) {
          confirmPdp(PdpAvailability::UNAVAILABLE, nowMs, VerificationState::FAILED);
          status_.ipAddress.clear();
          startRecovery("Packet domain detached", NetworkState::REGISTERING, nowMs, true);
          publishStatus();
          return;
        }
        pdpStep_ = 1;
        nextActionAt_ = nowMs;
        return;
      }
      if (pdpStep_ == 1) {
        const AtResult result = query("AT+CGDCONT?", "OK", config_.queryTimeoutMs);
        if (!result.success || !NetworkParser::parsePdpContext(result.response, 1, status_.contextDefined, status_.apn)) {
          handleQueryFailure(result, "PDP context query failed", NetworkState::CHECKING_PDP, nowMs);
          return;
        }
        publishStatus();
        if (!status_.contextDefined) {
          confirmPdp(PdpAvailability::UNAVAILABLE, nowMs, VerificationState::FAILED);
          status_.ipAddress.clear();
          transition(NetworkState::DISCONNECTED, "PDP context 1 is undefined; APN left unchanged", nowMs, networkBackoff_.next());
          publishStatus();
          return;
        }
        pdpStep_ = 2;
        nextActionAt_ = nowMs;
        return;
      }
      if (pdpStep_ == 2) {
        const AtResult result = query("AT+CGACT?", "OK", config_.queryTimeoutMs);
        if (!result.success || !NetworkParser::parsePdpActivation(result.response, 1, status_.pdpActive)) {
          handleQueryFailure(result, "PDP activation status query failed", NetworkState::CHECKING_PDP, nowMs);
          return;
        }
        publishStatus();
        if (!status_.pdpActive) {
          confirmPdp(PdpAvailability::UNAVAILABLE, nowMs, VerificationState::FAILED);
          status_.ipAddress.clear();
          if (activationNeedsBackoff_) {
            activationNeedsBackoff_ = false;
            transition(NetworkState::DISCONNECTED, "PDP activation attempt ended inactive; backing off before retry", nowMs,
                       networkBackoff_.next());
            publishStatus();
            return;
          }
          transition(NetworkState::ACTIVATING_PDP, "PDP context 1 is inactive", nowMs);
          return;
        }
        activationNeedsBackoff_ = false;
        pdpStep_ = 3;
        nextActionAt_ = nowMs;
        return;
      }
      if (pdpStep_ == 3) {
        const AtResult result = query("AT+CGPADDR=1", "+CGPADDR:", config_.queryTimeoutMs);
        if (!result.success) {
          handleQueryFailure(result, "PDP address missing or invalid", NetworkState::CHECKING_PDP, nowMs);
          return;
        }
        if (!NetworkParser::parsePdpAddress(result.response, 1, status_.ipAddress)) {
          confirmPdp(PdpAvailability::UNAVAILABLE, nowMs, VerificationState::FAILED);
          status_.ipAddress.clear();
          publishStatus();
          transition(NetworkState::DISCONNECTED, "PDP address missing or invalid", nowMs, networkBackoff_.next());
          return;
        }
        confirmPdp(PdpAvailability::AVAILABLE, nowMs, VerificationState::SUCCEEDED);
        publishStatus();
        pdpStep_ = 4;
        if (!due(nowMs, nextTelemetryAt_)) {
          transition(NetworkState::ONLINE, "LTE, PDP context, and IP are ready", nowMs, config_.pollIntervalMs);
          nextPollAt_ = nowMs + config_.pollIntervalMs;
          return;
        }
        nextActionAt_ = nowMs;
        return;
      }
      if (pdpStep_ >= 4 && pdpStep_ <= 7) {
        const char* command = pdpStep_ == 4 ? "AT+CSQ" : pdpStep_ == 5 ? "AT+CPSI?" :
                              pdpStep_ == 6 ? "AT+COPS?" : "AT+CSPN?";
        const char* expected = pdpStep_ == 4 ? "+CSQ:" : pdpStep_ == 5 ? "+CPSI:" :
                               pdpStep_ == 6 ? "+COPS:" : "+CSPN:";
        const uint32_t timeout = pdpStep_ >= 6 ? config_.operatorTimeoutMs : config_.queryTimeoutMs;
        const AtResult result = query(command, expected, timeout);
        if (result.success) {
          if (pdpStep_ == 4) NetworkParser::parseSignal(result.response, status_.signal);
          else if (pdpStep_ == 5) NetworkParser::parseSystemInfo(result.response, status_.radioTechnology, status_.serviceState);
          else if (pdpStep_ == 6) NetworkParser::parseOperator(result.response, status_.operatorName);
          else NetworkParser::parseSimServiceProvider(result.response, status_.simServiceProvider);
        } else if (pdpStep_ >= 6 && result.error == AtError::MODEM_ERROR) {
          if (pdpStep_ == 6) status_.operatorName.clear();
          else status_.simServiceProvider.clear();  // Both labels are diagnostic only.
        } else if (result.error != AtError::MODEM_ERROR) {
          startRecovery("Network telemetry AT transaction failed", NetworkState::CHECKING_PDP, nowMs);
          return;
        }
        publishStatus();
        ++pdpStep_;
        if (pdpStep_ <= 7) { nextActionAt_ = nowMs; return; }
        nextTelemetryAt_ = nowMs + config_.telemetryIntervalMs;
        networkBackoff_.reset();
        transition(NetworkState::ONLINE, "LTE, PDP context, and IP are ready", nowMs, config_.pollIntervalMs);
        nextPollAt_ = nowMs + config_.pollIntervalMs;
        return;
      }
      pdpStep_ = 0;
      transition(NetworkState::RECOVERING, "Invalid PDP checker step", nowMs);
      return;
    }

    case NetworkState::ACTIVATING_PDP: {
      if (modem_.hasPendingOperation()) {
        const AtResult pending = modem_.pollPendingOperation();
        if (observer_) observer_->onNetworkCommandResult("AT+CGACT=1,1 (pending)", pending);
        if (pending.operationPending) {
          nextActionAt_ = nowMs + FirmwareConfig::PDP_ACTIVATION_PENDING_POLL_MS;
          return;
        }
        if (pending.lateResponse && pending.success) ++status_.counters.pdpActivationLateCompletions;
        activationNeedsBackoff_ = true;
        pdpStep_ = 2;  // Always inspect CGACT? before considering another write.
        activationCommandSent_ = false;
        transition(NetworkState::CHECKING_PDP, pending.lateResponse ?
                   "PDP activation completed after initial timeout; checking modem state" :
                   "PDP activation pending window ended; checking modem state", nowMs, 250);
        publishStatus();
        return;
      }
      if (!activationCommandSent_) {
        activationCommandSent_ = true;
        activationStartedAt_ = nowMs;
        ++status_.counters.pdpActivationAttempts;
      }
      const AtResult result = query("AT+CGACT=1,1", "OK", config_.activationTimeoutMs, AtRetryPolicy::NEVER);
      if (result.operationPending) {
        activationNeedsBackoff_ = true;
        nextActionAt_ = nowMs + FirmwareConfig::PDP_ACTIVATION_PENDING_POLL_MS;
        publishStatus();
        return;
      }
      activationCommandSent_ = false;
      if (!result.success) {
        activationNeedsBackoff_ = true;
        pdpStep_ = 2;
        transition(NetworkState::CHECKING_PDP, "PDP activation result requires state query", nowMs, 250);
        return;
      }
      status_.pdpActive = true;
      activationNeedsBackoff_ = true;
      pdpStep_ = 2;
      transition(NetworkState::CHECKING_PDP, "PDP activation command accepted; verifying state", nowMs, 250);
      publishStatus();
      return;
    }

    case NetworkState::ONLINE:
      if (due(nowMs, nextPollAt_)) {
        status_.verification = VerificationState::IN_PROGRESS;
        pdpStep_ = 0;
        transition(NetworkState::CHECKING_SIM, "Periodic connectivity verification", nowMs);
        publishStatus();
      }
      return;

    case NetworkState::DISCONNECTED:
      confirmPdp(PdpAvailability::UNAVAILABLE, nowMs, VerificationState::FAILED);
      transition(NetworkState::CHECKING_SIM, "Retrying connectivity after backoff", nowMs);
      return;

    case NetworkState::RECOVERING: {
      const AtResult probe = query("AT", "OK", FirmwareConfig::AT_PROBE_TIMEOUT_MS,
                                   AtRetryPolicy::READ_ONLY);
      if (!probe.success) {
        nextActionAt_ = nowMs + networkBackoff_.next();
        return;
      }
      if (recoveryAttach_) {
        recoveryAttach_ = false;
        const AtResult attach = query("AT+CGATT=1", "OK", config_.attachTimeoutMs, AtRetryPolicy::NEVER);
        if (!attach.success) {
          recoveryAttach_ = true;
          nextActionAt_ = nowMs + networkBackoff_.next();
          return;
        }
        status_.packetAttached = true;
        publishStatus();
      }
      networkBackoff_.reset();
      if (recoveryReturnState_ == NetworkState::CHECKING_PDP) pdpStep_ = 0;
      transition(recoveryReturnState_, "Modem communication recovered", nowMs, 250);
      return;
    }
  }
}
