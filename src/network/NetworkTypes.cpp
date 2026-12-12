#include "network/NetworkTypes.h"

const char* networkStateName(NetworkState state) {
  switch (state) {
    case NetworkState::INITIALIZING: return "INITIALIZING";
    case NetworkState::CHECKING_SIM: return "CHECKING_SIM";
    case NetworkState::SIM_UNAVAILABLE: return "SIM_UNAVAILABLE";
    case NetworkState::REGISTERING: return "REGISTERING";
    case NetworkState::NO_COVERAGE: return "NO_COVERAGE";
    case NetworkState::CHECKING_PDP: return "CHECKING_PDP";
    case NetworkState::ACTIVATING_PDP: return "ACTIVATING_PDP";
    case NetworkState::ONLINE: return "ONLINE";
    case NetworkState::DISCONNECTED: return "DISCONNECTED";
    case NetworkState::RECOVERING: return "RECOVERING";
  }
  return "UNKNOWN";
}

const char* simStateName(SimState state) {
  switch (state) {
    case SimState::READY: return "READY";
    case SimState::NOT_INSERTED: return "NOT_INSERTED";
    case SimState::PIN_REQUIRED: return "PIN_REQUIRED";
    case SimState::PUK_REQUIRED: return "PUK_REQUIRED";
    case SimState::BLOCKED: return "BLOCKED";
    case SimState::UNKNOWN: return "UNKNOWN";
  }
  return "UNKNOWN";
}

const char* registrationStateName(RegistrationState state) {
  switch (state) {
    case RegistrationState::NOT_REGISTERED: return "NOT_REGISTERED";
    case RegistrationState::HOME: return "HOME";
    case RegistrationState::SEARCHING: return "SEARCHING";
    case RegistrationState::DENIED: return "DENIED";
    case RegistrationState::ROAMING: return "ROAMING";
    case RegistrationState::EMERGENCY_ONLY: return "EMERGENCY_ONLY";
    case RegistrationState::UNKNOWN: return "UNKNOWN";
  }
  return "UNKNOWN";
}
