#pragma once

#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }
#include "services/QuickTileManifest.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lbar {

struct BarServices;

enum class RightDialogKind {
  None,
  Wifi,
  Bluetooth,
  AudioOutput,
  AudioInput,
  NightLight,
  KdeConnect,
};

struct QuickToggleModel {
  std::string type;
  std::string name;
  std::string statusText;
  std::string icon;
  bool available = true;
  bool toggled = false;
  bool hasMenu = false;
  bool hasStatusText = false;
  std::string tooltipText;
};

struct KdeConnectState {
  bool available = false;
  bool hasDevice = false;
  std::string primaryDeviceName;
  std::string primaryDeviceType = "phone";
  int primaryBatteryCharge = -1;
  bool primaryBatteryCharging = false;
  bool mprisIsPlaying = false;
  std::string mprisPlayer;
  std::string mprisTitle;
  std::string mprisArtist;
};

struct ExtraToggleState {
  bool idleInhibitor = false;
  bool easyEffectsAvailable = false;
  bool easyEffectsActive = false;
  bool cloudflareWarpAvailable = false;
  bool cloudflareWarpActive = false;
  bool gameMode = false;
  bool musicRecognitionAvailable = false;
  bool musicRecognitionActive = false;
  bool antiFlashbangShader = false;
  KdeConnectState kdeConnect{};
};

class QuickToggleService {
public:
  explicit QuickToggleService(ProcessRunner &runner);
  ~QuickToggleService();

  static const std::vector<std::string> &builtinTypes();
  static const std::vector<std::string> &builtinClassicTypes();
  static RightDialogKind dialogForType(const std::string &type);

  const std::vector<std::string> &availableTypes() const {
    return availableTypes_;
  }
  const std::vector<std::string> &classicTypes() const { return classicTypes_; }
  bool hasManifest(const std::string &type) const;
  int defaultSizeFor(const std::string &type) const;
  bool hasSecondaryAction(const std::string &type) const;

  void init();
  void reloadManifests();
  void loadManifestsFromDirs(const std::vector<std::string> &dirs);
  void refreshExternal();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  int inotifyFd() const { return inotifyFd_; }
  void processInotifyEvents();

  bool isToggled(const std::string &type, const BarServices &svc) const;
  QuickToggleModel modelFor(const std::string &type,
                            const BarServices &svc) const;
  void triggerMain(const std::string &type, BarServices &svc);
  void triggerSecondary(const std::string &type, BarServices &svc);

  const ExtraToggleState &extraState() const { return extra_; }
  void setSnapshotExtraState(const ExtraToggleState &s) { extra_ = s; }

  std::function<void()> onChanged;
  std::function<void()> onToggleGameMode;
  void setGameMode(bool on) {
    extra_.gameMode = on;
    notify();
  }
  std::function<void()> onRequestCloseSidebar;

private:
  struct ManifestRuntimeState {
    bool available = true;
    bool toggled = false;
    std::string statusText;
    std::string iconOverride;
    uint64_t refreshAtMs = 0;
    uint64_t nextPollMs = 0;
  };

  void rebuildTypeLists();
  void setupWatches();
  void closeWatches();
  void refreshManifestTile(const QuickTileManifest &m, uint64_t nowMs);
  void notify() {
    if (onChanged)
      onChanged();
  }

  ProcessRunner &runner_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  ExtraToggleState extra_{};
  std::vector<std::string> manifestDirs_;
  QuickTileManifestSet manifests_{};
  std::unordered_map<std::string, ManifestRuntimeState> manifestState_;
  std::vector<std::string> availableTypes_;
  std::vector<std::string> classicTypes_;

  int inotifyFd_ = -1;
  std::vector<int> watchDescs_;
  bool reloadPending_ = false;
  uint64_t reloadAtMs_ = 0;
};

} // namespace lbar
