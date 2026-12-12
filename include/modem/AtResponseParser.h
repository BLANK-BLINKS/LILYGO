#pragma once

#include <stddef.h>
#include <string>

enum class AtLineType { NONE, EMPTY, ECHO, URC, OK, ERROR, DATA, OVERFLOW, QUARANTINED };

class AtResponseParser {
 public:
  AtResponseParser(const char* command, const char* expected = "OK",
                   size_t maxLineLength = 256, size_t maxResponseLength = 1024);

  // Returns true when a complete line was classified.
  bool feed(char byte);
  bool complete() const;
  bool success() const;
  bool modemError() const;
  bool overflowed() const;
  bool echoSeen() const;
  bool hasPartialLine() const;
  size_t urcCount() const;
  size_t unexpectedCount() const;
  AtLineType lastLineType() const;
  const std::string& lastLine() const;
  const std::string& response() const;

 private:
  std::string command_;
  std::string expected_;
  size_t maxLineLength_;
  size_t maxResponseLength_;
  std::string line_;
  std::string response_;
  std::string lastLine_;
  AtLineType lastLineType_ = AtLineType::NONE;
  bool discardingLine_ = false;
  bool complete_ = false;
  bool modemError_ = false;
  bool overflowed_ = false;
  bool expectedSeen_ = false;
  bool echoSeen_ = false;
  size_t urcCount_ = 0;
  size_t unexpectedCount_ = 0;

  void classifyLine();
};
