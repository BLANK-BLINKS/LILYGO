#pragma once

#include <stdint.h>
#include <string>

#include "network/NetworkTypes.h"

namespace NetworkParser {
bool parseSimState(const std::string& response, SimState& state);
bool parseRegistration(const std::string& response, RegistrationState& state);
bool parsePacketAttachment(const std::string& response, bool& attached);
bool parsePdpContext(const std::string& response, int cid, bool& defined, std::string& apn);
bool parsePdpActivation(const std::string& response, int cid, bool& active);
bool parsePdpAddress(const std::string& response, int cid, std::string& address);
bool parseSignal(const std::string& response, SignalInfo& signal);
bool parseOperator(const std::string& response, std::string& operatorName);
bool parseSimServiceProvider(const std::string& response, std::string& provider);
bool parseSystemInfo(const std::string& response, std::string& radioTechnology, std::string& serviceState);
bool isValidIpAddress(const std::string& address);
}  // namespace NetworkParser
