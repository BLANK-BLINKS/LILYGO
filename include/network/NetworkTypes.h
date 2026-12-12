#pragma once

#include <stdint.h>
#include <string>

enum class NetworkState {
  INITIALIZING,
  CHECKING_SIM,
  SIM_UNAVAILABLE,
  REGISTERING,
  NO_COVERAGE,
  CHECKING_PDP,
  ACTIVATING_PDP,
  ONLINE,
  DISCONNECTED,
  RECOVERING
};

enum class SimState { UNKNOWN, READY, NOT_INSERTED, PIN_REQUIRED, PUK_REQUIRED, BLOCKED };
enum class RegistrationState { UNKNOWN, NOT_REGISTERED, HOME, SEARCHING, DENIED, ROAMING, EMERGENCY_ONLY };
enum class PdpAvailability { UNKNOWN, AVAILABLE, UNAVAILABLE };
enum class VerificationState { IDLE, IN_PROGRESS, SUCCEEDED, FAILED, STALE };
enum class InternetReachability { NOT_TESTED, REACHABLE, UNREACHABLE };

struct NetworkCounters {
  uint32_t atTimeouts = 0;
  uint32_t communicationRecoveries = 0;
  uint32_t pdpActivationAttempts = 0;
  uint32_t pdpActivationLateCompletions = 0;
};

struct SignalInfo {
  bool known = false;
  int csq = -1;
  int dbm = 0;
};

struct NetworkStatus {
  SimState sim = SimState::UNKNOWN;
  RegistrationState registration = RegistrationState::UNKNOWN;
  bool packetAttached = false;
  bool contextDefined = false;
  bool pdpActive = false;
  std::string apn;
  std::string ipAddress;
  SignalInfo signal;
  std::string operatorName;
  std::string simServiceProvider;
  std::string radioTechnology;
  std::string serviceState;
  bool pdpReady = false;
  PdpAvailability pdpAvailability = PdpAvailability::UNKNOWN;
  VerificationState verification = VerificationState::IDLE;
  InternetReachability internet = InternetReachability::NOT_TESTED;
  bool hasPdpStateTimestamp = false;
  uint32_t pdpStateUpdatedAtMs = 0;
  uint32_t pdpStateAgeMs = 0;
  bool hasSuccessfulPdpVerification = false;
  uint32_t lastSuccessfulPdpVerificationMs = 0;
  NetworkCounters counters;
};

const char* networkStateName(NetworkState state);
const char* simStateName(SimState state);
const char* registrationStateName(RegistrationState state);
