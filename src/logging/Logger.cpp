#include "logging/Logger.h"
#include <stdarg.h>

Stream* Logger::output_ = nullptr;
LogLevel Logger::level_ = LogLevel::INFO;

void Logger::begin(Stream& output) { output_ = &output; }
void Logger::setLevel(LogLevel level) { level_ = level; }

void Logger::log(LogLevel level, const char* component, const char* message) {
  if (!output_ || static_cast<uint8_t>(level) < static_cast<uint8_t>(level_)) return;
  static const char* names[] = {"DEBUG", "INFO", "WARN", "ERROR"};
  output_->printf("[%10lu ms][%s][%s] %s\r\n", static_cast<unsigned long>(millis()),
                  names[static_cast<uint8_t>(level)], component, message);
}

void Logger::logf(LogLevel level, const char* component, const char* format, ...) {
  char buffer[256];
  va_list args;
  va_start(args, format);
  vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  log(level, component, buffer);
}
