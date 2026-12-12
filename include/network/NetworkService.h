#pragma once

#include <stdint.h>

#include "modem/ModemCommand.h"
#include "network/Backoff.h"
#include "network/NetworkTypes.h"

class INetworkObserver {
 public:
  virtual ~INetworkObserver() {}
  virtual void onNetworkStateChanged(NetworkState previous, NetworkState current, const char* reason) = 0;
  virtual void onNetworkCommandResult(const char* command, const AtResult& result) = 0;
  virtual void onNetworkStatus(const NetworkStatus& status) = 0;
};

struct NetworkServiceConfig {
  uint32_t pollIntervalMs;
  uint32_t telemetryIntervalMs;
  uint32_t retryBaseMs;
  uint32_t retryMaxMs;
  uint32_t queryTimeoutMs;
  uint32_t operatorTimeoutMs;
  uint32_t activationTimeoutMs;
  uint32_t attachTimeoutMs;
  uint32_t pdpStateMaxAgeMs;
  NetworkServiceConfig(uint32_t pollMs = 30000, uint32_t telemetryMs = 120000,
                       uint32_t retryBase = 2000, uint32_t retryMax = 60000,
                       uint32_t queryMs = 2500, uint32_t operatorMs = 3500,
                       uint32_t activationMs = 10000, uint32_t attachMs = 12000,
                       uint32_t stateMaxAgeMs = 120000)
      : pollIntervalMs(pollMs), telemetryIntervalMs(telemetryMs), retryBaseMs(retryBase),
        retryMaxMs(retryMax), queryTimeoutMs(queryMs), operatorTimeoutMs(operatorMs),
        activationTimeoutMs(activationMs), attachTimeoutMs(attachMs), pdpStateMaxAgeMs(stateMaxAgeMs) {}
};

class NetworkService {
 public:
  explicit NetworkService(IModemCommand& modem, INetworkObserver* observer = nullptr,
                          const NetworkServiceConfig& config = NetworkServiceConfig());
  void begin(uint32_t nowMs, bool modemReady);
  void loop(uint32_t nowMs);
  NetworkState state() const;
  const NetworkStatus& status() const;

 private:
  IModemCommand& modem_;
  INetworkObserver* observer_;
  NetworkServiceConfig config_;
  Backoff simBackoff_;
  Backoff networkBackoff_;
  NetworkState state_ = NetworkState::INITIALIZING;
  NetworkState recoveryReturnState_ = NetworkState::CHECKING_SIM;
  NetworkStatus status_;
  uint32_t nextActionAt_ = 0;
  uint32_t nextPollAt_ = 0;
  uint32_t nextTelemetryAt_ = 0;
  uint8_t pdpStep_ = 0;
  bool recoveryAttach_ = false;
  bool begun_ = false;
  bool activationCommandSent_ = false;
  bool activationNeedsBackoff_ = false;
  uint32_t activationStartedAt_ = 0;

  bool due(uint32_t nowMs, uint32_t deadline) const;
  void transition(NetworkState next, const char* reason, uint32_t nowMs, uint32_t delayMs = 0);
  AtResult query(const char* command, const char* expected, uint32_t timeoutMs,
                 AtRetryPolicy retryPolicy = AtRetryPolicy::READ_ONLY);
  void startRecovery(const char* reason, NetworkState returnTo, uint32_t nowMs, bool attach = false);
  void publishStatus();
  void handleQueryFailure(const AtResult& result, const char* reason,
                          NetworkState returnTo, uint32_t nowMs, bool tolerateModemError = false);
  void confirmPdp(PdpAvailability availability, uint32_t nowMs, VerificationState verification);
};
