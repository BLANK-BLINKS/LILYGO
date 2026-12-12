#pragma once
#include "diagnostics/Diagnostics.h"
#include "modem/ModemDriver.h"
#include "network/NetworkService.h"

class Application : public INetworkObserver {
 public:
  Application();
  void setup();
  void loop();
  void onNetworkStateChanged(NetworkState previous, NetworkState current, const char* reason) override;
  void onNetworkCommandResult(const char* command, const AtResult& result) override;
  void onNetworkStatus(const NetworkStatus& status) override;
 private:
  ModemDriver modem_;
  Diagnostics diagnostics_;
  NetworkService network_;
  uint32_t nextDiagnosticsMs_ = 0;
};
