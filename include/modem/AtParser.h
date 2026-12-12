#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>

namespace AtParser {
bool isUrc(const std::string& line);
bool parseQuotedValue(const std::string& line, std::string& value);
bool parseFirstInteger(const std::string& line, int& value);
std::string trim(const std::string& value);
std::string maskIdentifier(const std::string& value);
}  // namespace AtParser
