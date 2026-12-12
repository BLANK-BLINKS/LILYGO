#pragma once

#include <Arduino.h>

enum class LogLevel : uint8_t { DEBUG, INFO, WARN, ERROR };

class Logger {
 public:
  static void begin(Stream& output);
  static void setLevel(LogLevel level);
  static void log(LogLevel level, const char* component, const char* message);
  static void logf(LogLevel level, const char* component, const char* format, ...);
 private:
  static Stream* output_;
  static LogLevel level_;
};
