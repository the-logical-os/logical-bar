#pragma once

#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace lbar {

struct BatteryState {
  bool available = false;
  double percentage = 1.0; // 0..1
  int chargeState = 0;     // 1=Charging, 2=Discharging, 3=Empty, 4=Full
  bool isCharging = false;
  bool isPluggedIn = false;
  double energyRate = 0.0; // Watts
  double timeToEmpty = 0.0; // seconds
  double timeToFull = 0.0;  // seconds
  double health = 100.0;    // percent
};

class BatteryService {
public:
  explicit BatteryService(ProcessRunner &runner);
  ~BatteryService();

  void init();
  void pollNow();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  const BatteryState &state() const { return state_; }
  void setSnapshotState(const BatteryState &s) { state_ = s; }

  std::function<void()> onChanged;

private:
  static bool pollSysfsInto(BatteryState &out);
  static bool pollUPowerInto(BatteryState &out);

  ProcessRunner &runner_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  bool inFlight_ = false;
  BatteryState state_{};
  uint64_t nextPollMs_ = 0;
};

} // namespace lbar
