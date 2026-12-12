#pragma once
#include <Arduino.h>
#include "modem/ModemCommand.h"

class ModemDriver : public IModemCommand, public IAtEventSink {
 private:
  class SerialTransport : public IAtTransport {
   public:
    explicit SerialTransport(HardwareSerial& serial) : serial_(serial) {}
    void write(const char* data, size_t length) override { serial_.write(reinterpret_cast<const uint8_t*>(data), length); }
    bool read(char& byte) override {
      if (!serial_.available()) return false;
      byte = static_cast<char>(serial_.read());
      return true;
    }
    uint32_t nowMs() const override { return millis(); }
    void idle(uint16_t durationMs) override { delay(durationMs); yield(); }
   private:
    HardwareSerial& serial_;
  };

 public:
  explicit ModemDriver(HardwareSerial& serial);
  void begin();
  bool initialize();
  AtResult sendCommand(const char* command, const char* expected = "OK", uint32_t timeoutMs = 2500,
                       AtRetryPolicy retryPolicy = AtRetryPolicy::NEVER,
                       uint8_t maxRetries = 0) override;
  void onAtLine(AtLineType type, const std::string& line) override;
  void onAtCommandSent(const std::string& command) override;
  bool ready() const;
  bool hasPendingOperation() const override;
  AtResult pollPendingOperation() override;
 private:
  HardwareSerial& serial_;
  SerialTransport transport_;
  AtSession session_;
  bool ready_ = false;
};
