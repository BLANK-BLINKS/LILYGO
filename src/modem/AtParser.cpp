#include "modem/AtParser.h"
#include <ctype.h>

namespace AtParser {
std::string trim(const std::string& value) {
  size_t first = 0, last = value.size();
  while (first < last && isspace(static_cast<unsigned char>(value[first]))) ++first;
  while (last > first && isspace(static_cast<unsigned char>(value[last - 1]))) --last;
  return value.substr(first, last - first);
}

bool isUrc(const std::string& line) {
  return line.rfind("+CMTI:", 0) == 0 || line.rfind("+CMT:", 0) == 0 ||
         line.rfind("+CEREG:", 0) == 0 || line.rfind("+CREG:", 0) == 0 ||
         line.rfind("+CGREG:", 0) == 0 || line.rfind("+CGEV:", 0) == 0 ||
         line.rfind("RING", 0) == 0 || line.rfind("NO CARRIER", 0) == 0;
}

bool parseQuotedValue(const std::string& line, std::string& value) {
  const size_t first = line.find('"');
  if (first == std::string::npos) return false;
  const size_t last = line.find('"', first + 1);
  if (last == std::string::npos) return false;
  value = line.substr(first + 1, last - first - 1);
  return true;
}

bool parseFirstInteger(const std::string& line, int& value) {
  size_t i = 0;
  while (i < line.size() && !isdigit(static_cast<unsigned char>(line[i])) && line[i] != '-') ++i;
  if (i == line.size()) return false;
  char* end = nullptr;
  const long parsed = strtol(line.c_str() + i, &end, 10);
  if (end == line.c_str() + i) return false;
  value = static_cast<int>(parsed);
  return true;
}

std::string maskIdentifier(const std::string& value) {
  if (value.size() <= 4) return std::string(value.size(), '*');
  return std::string(value.size() - 4, '*') + value.substr(value.size() - 4);
}
}  // namespace AtParser
