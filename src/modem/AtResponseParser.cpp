#include "modem/AtResponseParser.h"
#include "modem/AtParser.h"

AtResponseParser::AtResponseParser(const char* command, const char* expected,
                                   size_t maxLineLength, size_t maxResponseLength)
    : command_(command ? command : ""), expected_(expected ? expected : ""),
      maxLineLength_(maxLineLength), maxResponseLength_(maxResponseLength) {}

bool AtResponseParser::feed(char byte) {
  if (complete_) return false;
  if (byte == '\r') return false;
  if (byte != '\n') {
    if (discardingLine_) return false;
    if (line_.size() >= maxLineLength_) {
      discardingLine_ = true;
      overflowed_ = true;
      return false;
    }
    line_.push_back(byte);
    return false;
  }
  classifyLine();
  return true;
}

void AtResponseParser::classifyLine() {
  lastLine_ = line_;
  line_.clear();
  if (discardingLine_) {
    discardingLine_ = false;
    lastLineType_ = AtLineType::OVERFLOW;
    complete_ = true;
    return;
  }
  lastLine_ = AtParser::trim(lastLine_);
  if (lastLine_.empty()) { lastLineType_ = AtLineType::EMPTY; return; }
  if (lastLine_ == command_) { lastLineType_ = AtLineType::ECHO; echoSeen_ = true; return; }
  if (lastLine_ == "OK") { lastLineType_ = AtLineType::OK; complete_ = true; return; }
  if (lastLine_ == "ERROR" || lastLine_.rfind("+CME ERROR:", 0) == 0 ||
      lastLine_.rfind("+CMS ERROR:", 0) == 0) {
    lastLineType_ = AtLineType::ERROR;
    modemError_ = true;
    complete_ = true;
    if (response_.size() + lastLine_.size() + 1 <= maxResponseLength_) response_ += lastLine_ + "\n";
    else overflowed_ = true;
    return;
  }
  if (AtParser::isUrc(lastLine_) &&
      (expected_.empty() || lastLine_.find(expected_) == std::string::npos)) {
    lastLineType_ = AtLineType::URC;
    ++urcCount_;
    return;
  }
  lastLineType_ = AtLineType::DATA;
  if (!expected_.empty() && expected_ != "OK" && lastLine_.find(expected_) != std::string::npos)
    expectedSeen_ = true;
  else if (!expected_.empty() && expected_ != "OK")
    ++unexpectedCount_;
  if (response_.size() + lastLine_.size() + 1 > maxResponseLength_) {
    overflowed_ = true;
    lastLineType_ = AtLineType::OVERFLOW;
    complete_ = true;
    return;
  }
  response_ += lastLine_ + "\n";
}

bool AtResponseParser::complete() const { return complete_; }
bool AtResponseParser::success() const {
  const bool expectationSatisfied = expected_.empty() || expected_ == "OK" || expectedSeen_;
  return complete_ && !modemError_ && !overflowed_ && expectationSatisfied && lastLineType_ == AtLineType::OK;
}
bool AtResponseParser::modemError() const { return modemError_; }
bool AtResponseParser::overflowed() const { return overflowed_; }
bool AtResponseParser::echoSeen() const { return echoSeen_; }
bool AtResponseParser::hasPartialLine() const { return !line_.empty() || discardingLine_; }
size_t AtResponseParser::urcCount() const { return urcCount_; }
size_t AtResponseParser::unexpectedCount() const { return unexpectedCount_; }
AtLineType AtResponseParser::lastLineType() const { return lastLineType_; }
const std::string& AtResponseParser::lastLine() const { return lastLine_; }
const std::string& AtResponseParser::response() const { return response_; }
