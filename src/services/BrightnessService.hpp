#pragma once

#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace lbar {

struct BrightnessState {
  double brightness = 1.0; // 0..1
  int rawMax = 100;
  bool available = false;
  bool isDdc = false;
  std::string ddcBus;
  int gamma = 100; // 20..100 (Hyprsunset)
  int colorTemp = 5000;
  bool tempActive = false;
};

class BrightnessService {
public:
  explicit BrightnessService(ProcessRunner &runner);
  ~BrightnessService();

  void init();
  void refresh();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  void increaseBrightness();
  void decreaseBrightness();
  void setBrightness(double v);
  void setGamma(int gamma, bool emitOsd = true);
  void toggleTemperature(bool enable, int tempK);
  void setTemperature(int tempK);

  const BrightnessState &state() const { return state_; }
  void setSnapshotState(const BrightnessState &s) { state_ = s; }

  std::function<void()> onChanged;
  std::function<void()> onBrightnessAdjusted;
  std::function<void()> onGammaAdjusted;

private:
  void detectSysfsBacklight();
  void detectDdcMonitor();
  void readSysfsBrightness(bool allowOsd);
  void refreshDdcBrightness(bool allowOsd);
  void flushDdcWrite();
  void flushBacklightWrite();
  void flushGammaWrite();
  void flushTempWrite();

  ProcessRunner &runner_;
  BrightnessState state_{};
  bool initialized_ = false;
  std::string sysfsActualPath_;
  std::string sysfsMaxPath_;
  uint64_t nextSysfsPollMs_ = 0;
  bool ddcWritePending_ = false;
  uint64_t ddcWriteAtMs_ = 0;
  int ddcPendingRaw_ = 0;
  bool ddcDetectRunning_ = false;
  bool ddcReadRunning_ = false;
  bool backlightInFlight_ = false;
  bool hasPendingBacklight_ = false;
  int pendingBacklightPct_ = 0;
  bool gammaInFlight_ = false;
  bool hasPendingGamma_ = false;
  int pendingGamma_ = 100;
  bool tempInFlight_ = false;
  bool hasPendingTemp_ = false;
  bool pendingTempEnable_ = false;
  int pendingTempK_ = 5000;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace lbar
