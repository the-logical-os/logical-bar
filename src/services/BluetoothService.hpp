#pragma once

#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lbar {

struct BluetoothDeviceInfo {
  std::string path;
  std::string name;
  std::string address;
  std::string icon;
  bool paired = false;
  bool trusted = false;
  bool connected = false;
  int batteryPct = -1;
};

struct BluetoothState {
  bool available = false;
  bool enabled = false;
  bool discovering = false;
  bool connected = false;
  std::string adapterPath;
  std::string firstActiveDeviceName;
  std::string busyDevicePath;
  std::string busyAction;
  std::vector<BluetoothDeviceInfo> devices;
};

class BluetoothService {
public:
  explicit BluetoothService(ProcessRunner &runner);
  ~BluetoothService();

  void init();
  void refresh();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  void setEnabled(bool enabled);
  void toggleEnabled();
  void setDiscovering(bool discovering);
  void setFastPoll(bool fast);
  void toggleConnect(const std::string &devicePath, bool connect);
  void pairAndConnect(const std::string &devicePath);
  void forgetDevice(const std::string &devicePath);
  void setTrusted(const std::string &devicePath, bool trusted);

  const BluetoothState &state() const { return state_; }
  void setSnapshotState(const BluetoothState &s) { state_ = s; }

  std::function<void()> onChanged;

private:
  ProcessRunner &runner_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  bool inFlight_ = false;
  bool fastPoll_ = false;
  BluetoothState state_{};
  uint64_t nextPollMs_ = 0;
};

} // namespace lbar
