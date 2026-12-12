#include "network/NetworkParser.h"

#include <ctype.h>
#include <stdlib.h>
#include <vector>

#include "modem/AtParser.h"

namespace {
std::vector<std::string> splitCsv(const std::string& text) {
  std::vector<std::string> fields;
  std::string field;
  bool quoted = false;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '"') quoted = !quoted;
    else if (c == ',' && !quoted) {
      fields.push_back(AtParser::trim(field));
      field.clear();
    } else field.push_back(c);
  }
  fields.push_back(AtParser::trim(field));
  return fields;
}

bool parseDecimal(const std::string& value, int& number) {
  if (value.empty()) return false;
  char* end = nullptr;
  const long parsed = strtol(value.c_str(), &end, 10);
  if (end == value.c_str() || *end != '\0') return false;
  number = static_cast<int>(parsed);
  return true;
}

std::string afterColon(const std::string& line, const char* prefix) {
  if (line.find(prefix) != 0) return std::string();
  const size_t colon = line.find(':');
  if (colon == std::string::npos) return std::string();
  return AtParser::trim(line.substr(colon + 1));
}

bool parseIpv4(const std::string& value) {
  int octets = 0;
  size_t pos = 0;
  while (pos < value.size()) {
    if (octets == 4) return false;
    size_t end = value.find('.', pos);
    if (end == std::string::npos) end = value.size();
    if (end == pos || end - pos > 3) return false;
    int number = 0;
    for (size_t i = pos; i < end; ++i) {
      if (!isdigit(static_cast<unsigned char>(value[i]))) return false;
      number = number * 10 + (value[i] - '0');
    }
    if (number > 255) return false;
    ++octets;
    pos = end + 1;
  }
  return octets == 4 && value != "0.0.0.0";
}

bool parseIpv6(const std::string& value) {
  if (value.find(':') == std::string::npos) return false;
  if (value.find(":::") != std::string::npos) return false;
  const size_t compression = value.find("::");
  if (compression != std::string::npos && value.find("::", compression + 2) != std::string::npos) return false;
  if (compression == std::string::npos && (value[0] == ':' || value[value.size() - 1] == ':')) return false;
  if (compression != std::string::npos && value[0] == ':' && compression != 0) return false;
  if (compression != std::string::npos && value[value.size() - 1] == ':' && compression != value.size() - 2) return false;
  int groups = 0;
  size_t pos = 0;
  while (pos < value.size()) {
    if (value[pos] == ':') { ++pos; continue; }
    size_t end = value.find(':', pos);
    if (end == std::string::npos) end = value.size();
    const std::string token = value.substr(pos, end - pos);
    if (token.find('.') != std::string::npos) {
      if (!parseIpv4(token) || end != value.size()) return false;
      groups += 2;
    } else {
      if (token.empty() || token.size() > 4) return false;
      for (size_t i = 0; i < token.size(); ++i)
        if (!isxdigit(static_cast<unsigned char>(token[i]))) return false;
      ++groups;
    }
    pos = end + 1;
  }
  const bool validGroups = compression == std::string::npos ? groups == 8 : groups < 8;
  return validGroups && value != "::" && value != "::0";
}

bool parsePrefixedInteger(const std::string& response, const char* prefix, int& value) {
  size_t lineStart = 0;
  while (lineStart < response.size()) {
    size_t lineEnd = response.find('\n', lineStart);
    if (lineEnd == std::string::npos) lineEnd = response.size();
    const std::string line = AtParser::trim(response.substr(lineStart, lineEnd - lineStart));
    const std::string payload = afterColon(line, prefix);
    if (!payload.empty()) {
      const std::vector<std::string> fields = splitCsv(payload);
      return !fields.empty() && parseDecimal(fields[0], value);
    }
    lineStart = lineEnd + 1;
  }
  return false;
}
}  // namespace

namespace NetworkParser {
bool parseSimState(const std::string& response, SimState& state) {
  const size_t marker = response.find("+CPIN:");
  if (marker == std::string::npos) return false;
  const size_t end = response.find('\n', marker);
  std::string value = AtParser::trim(response.substr(marker + 6, end == std::string::npos ? std::string::npos : end - marker - 6));
  if (value.size() >= 2 && value[0] == '"' && value[value.size() - 1] == '"') value = value.substr(1, value.size() - 2);
  if (value == "READY") state = SimState::READY;
  else if (value == "NOT INSERTED" || value == "NOT INSERT") state = SimState::NOT_INSERTED;
  else if (value == "SIM PIN") state = SimState::PIN_REQUIRED;
  else if (value == "SIM PUK") state = SimState::PUK_REQUIRED;
  else state = SimState::BLOCKED;
  return true;
}

bool parseRegistration(const std::string& response, RegistrationState& state) {
  const size_t marker = response.find("+CEREG:");
  if (marker == std::string::npos) return false;
  const size_t end = response.find('\n', marker);
  const std::string payload = AtParser::trim(response.substr(marker + 7, end == std::string::npos ? std::string::npos : end - marker - 7));
  const std::vector<std::string> fields = splitCsv(payload);
  int stat = -1;
  if (fields.empty() || !parseDecimal(fields[fields.size() > 1 ? 1 : 0], stat)) return false;
  switch (stat) {
    case 0: state = RegistrationState::NOT_REGISTERED; break;
    case 1: state = RegistrationState::HOME; break;
    case 2: state = RegistrationState::SEARCHING; break;
    case 3: state = RegistrationState::DENIED; break;
    case 4: state = RegistrationState::UNKNOWN; break;
    case 5: state = RegistrationState::ROAMING; break;
    case 8: state = RegistrationState::EMERGENCY_ONLY; break;
    default: state = RegistrationState::UNKNOWN; break;
  }
  return true;
}

bool parsePacketAttachment(const std::string& response, bool& attached) {
  int value = -1;
  if (!parsePrefixedInteger(response, "+CGATT:", value) || (value != 0 && value != 1)) return false;
  attached = value == 1;
  return true;
}

bool parsePdpContext(const std::string& response, int cid, bool& defined, std::string& apn) {
  size_t pos = 0;
  while (pos < response.size()) {
    size_t end = response.find('\n', pos);
    if (end == std::string::npos) end = response.size();
    const std::string line = AtParser::trim(response.substr(pos, end - pos));
    const std::string payload = afterColon(line, "+CGDCONT:");
    if (!payload.empty()) {
      const std::vector<std::string> fields = splitCsv(payload);
      int foundCid = -1;
      if (fields.size() >= 3 && parseDecimal(fields[0], foundCid) && foundCid == cid) {
        defined = true;
        apn = fields[2];
        return true;
      }
    }
    pos = end + 1;
  }
  defined = false;
  apn.clear();
  return true;
}

bool parsePdpActivation(const std::string& response, int cid, bool& active) {
  active = false;
  bool foundLine = false;
  size_t pos = 0;
  while (pos < response.size()) {
    size_t end = response.find('\n', pos);
    if (end == std::string::npos) end = response.size();
    const std::string line = AtParser::trim(response.substr(pos, end - pos));
    const std::string payload = afterColon(line, "+CGACT:");
    if (!payload.empty()) {
      foundLine = true;
      const std::vector<std::string> fields = splitCsv(payload);
      int foundCid = -1, state = -1;
      if (fields.size() < 2 || !parseDecimal(fields[0], foundCid) || !parseDecimal(fields[1], state) ||
          (state != 0 && state != 1)) return false;
      if (foundCid == cid) active = state == 1;
    }
    pos = end + 1;
  }
  if (!foundLine) active = false;
  return true;
}

bool isValidIpAddress(const std::string& address) {
  return parseIpv4(address) || parseIpv6(address);
}

bool parsePdpAddress(const std::string& response, int cid, std::string& address) {
  size_t pos = 0;
  while (pos < response.size()) {
    size_t end = response.find('\n', pos);
    if (end == std::string::npos) end = response.size();
    const std::string line = AtParser::trim(response.substr(pos, end - pos));
    const std::string payload = afterColon(line, "+CGPADDR:");
    if (!payload.empty()) {
      const std::vector<std::string> fields = splitCsv(payload);
      int foundCid = -1;
      if (fields.size() >= 2 && parseDecimal(fields[0], foundCid) && foundCid == cid) {
        for (size_t i = 1; i < fields.size(); ++i) {
          std::string candidate = fields[i];
          if (candidate.size() >= 2 && candidate[0] == '"' && candidate[candidate.size() - 1] == '"')
            candidate = candidate.substr(1, candidate.size() - 2);
          if (isValidIpAddress(candidate)) { address = candidate; return true; }
        }
        return false;
      }
    }
    pos = end + 1;
  }
  return false;
}

bool parseSignal(const std::string& response, SignalInfo& signal) {
  const size_t marker = response.find("+CSQ:");
  if (marker == std::string::npos) return false;
  const size_t end = response.find('\n', marker);
  const std::string payload = AtParser::trim(response.substr(marker + 5, end == std::string::npos ? std::string::npos : end - marker - 5));
  const std::vector<std::string> fields = splitCsv(payload);
  int csq = -1;
  if (fields.empty() || !parseDecimal(fields[0], csq)) return false;
  signal.csq = csq;
  signal.known = false;
  if (csq >= 0 && csq <= 31) {
    signal.known = true;
    signal.dbm = -113 + (2 * csq);
  } else if (csq >= 100 && csq <= 191) {
    signal.known = true;
    signal.dbm = csq - 216;
  }
  return true;
}

bool parseOperator(const std::string& response, std::string& operatorName) {
  const size_t marker = response.find("+COPS:");
  if (marker == std::string::npos) return false;
  const size_t end = response.find('\n', marker);
  const std::string payload = AtParser::trim(response.substr(marker + 6, end == std::string::npos ? std::string::npos : end - marker - 6));
  const std::vector<std::string> fields = splitCsv(payload);
  if (fields.size() < 3) return false;
  operatorName = fields[2];
  if (operatorName.size() >= 2 && operatorName[0] == '"' && operatorName[operatorName.size() - 1] == '"')
    operatorName = operatorName.substr(1, operatorName.size() - 2);
  return !operatorName.empty();
}

bool parseSimServiceProvider(const std::string& response, std::string& provider) {
  const size_t marker = response.find("+CSPN:");
  if (marker == std::string::npos) return false;
  const size_t end = response.find('\n', marker);
  const std::string payload = AtParser::trim(response.substr(marker + 6, end == std::string::npos ? std::string::npos : end - marker - 6));
  const std::vector<std::string> fields = splitCsv(payload);
  if (fields.empty()) return false;
  provider = fields[0];
  if (provider.size() >= 2 && provider.front() == '"' && provider.back() == '"')
    provider = provider.substr(1, provider.size() - 2);
  return !provider.empty();
}

bool parseSystemInfo(const std::string& response, std::string& radioTechnology, std::string& serviceState) {
  const size_t marker = response.find("+CPSI:");
  if (marker == std::string::npos) return false;
  const size_t end = response.find('\n', marker);
  const std::string payload = AtParser::trim(response.substr(marker + 6, end == std::string::npos ? std::string::npos : end - marker - 6));
  const std::vector<std::string> fields = splitCsv(payload);
  if (fields.size() < 2) return false;
  radioTechnology = fields[0];
  serviceState = fields[1];
  return true;
}
}  // namespace NetworkParser
