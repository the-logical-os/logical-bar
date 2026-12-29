#pragma once

#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lbar {

struct WifiAccessPoint {
  std::string ssid;
  std::string bssid;
  std::string security;
  int strength = 0;
  int frequency = 0;
  bool active = false;
  bool saved = false;
  bool askingPassword = false;
};

struct NetworkState {
  bool wifi = false;
  bool ethernet = false;
  bool wifiEnabled = false;
  bool wifiScanning = false;
  std::string wifiStatus = "disconnected"; // connected, disconnected, connecting, disabled, limited
  std::string networkName;
  std::string connectingSsid;
  std::string lastErrorSsid;
  std::string lastErrorMsg;
  int networkStrength = 0;
  std::vector<WifiAccessPoint> wifiNetworks;

  std::string materialSymbol() const;
};

class NetworkService {
public:
  explicit NetworkService(ProcessRunner &runner);
  ~NetworkService();

  void init();
  void refresh();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  void enableWifi(bool enable);
  void toggleWifi();
  void rescanWifi();
  void connectToWifi(const std::string &ssid, const std::string &password = "");
  void disconnectWifi(const std::string &ssid);
  void forgetWifi(const std::string &ssid);
  void clearError();

  const NetworkState &state() const { return state_; }
  void setSnapshotState(const NetworkState &s) { state_ = s; }

  std::function<void()> onChanged;

private:
  ProcessRunner &runner_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  NetworkState state_{};
  uint64_t nextPollMs_ = 0;
  bool polling_ = false;
};

} // namespace lbar
