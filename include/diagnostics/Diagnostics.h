#pragma once
#include "modem/ModemDriver.h"

class Diagnostics {
 public:
  explicit Diagnostics(ModemDriver& modem);
  void run();
 private:
  ModemDriver& modem_;
  void query(const char* label, const char* command, const char* expected = "OK");
};
