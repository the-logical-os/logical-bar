#pragma once

#include <logical-core/ConfigWatcher.hpp>
#include "core/Types.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lbar {

struct QuickToggleEntry {
  std::string type;
  int size = 1;
};

struct BarLayoutConfig {
  std::vector<std::string> left = {"sidebarLeft", "activeWindow"};
  std::vector<std::string> centerLeft = {"resources", "media"};
  std::vector<std::string> center = {"workspaces"};
  std::vector<std::string> centerRight = {"clock", "utilButtons", "battery"};
  std::vector<std::string> right = {"weather", "spacer", "tray", "recording",
                                    "sidebarRight"};
};

struct BarConfig {
  // policies
  int policyAi = 1;
  int policyWeeb = 1;

  // appearance
  bool extraBackgroundTint = true;
  bool transparencyEnable = false;
  bool transparencyAutomatic = true;
  double backgroundTransparency = 0.11;
  double contentTransparency = 0.57;
  std::string fontMain = "Google Sans Flex";
  std::string fontNumbers = "Google Sans Flex";
  std::string fontTitle = "Google Sans Flex";
  std::string fontIconNerd = "JetBrains Mono NF";
  std::string fontMonospace = "JetBrains Mono NF";
  std::string fontReading = "Readex Pro";
  std::string fontExpressive = "Space Grotesk";

  // bar
  bool autoHideEnable = false;
  int autoHideHoverRegionWidth = 2;
  bool autoHidePushWindows = false;
  bool autoHideShowOnSuper = false;
  int autoHideShowOnSuperDelay = 140;
  bool bottom = false;
  int cornerStyle = 0; // 0: Hug, 1: Float, 2: Plain rectangle
  bool floatStyleShadow = true;
  bool borderless = false;
  bool hideWhenFullscreen = true;
  std::string topLeftIcon = "spark";
  bool showBackground = true;
  bool verbose = true;
  bool vertical = false;
  std::vector<std::string> screenList;
  BarLayoutConfig barLayout{};

  bool resourcesAlwaysShowSwap = true;
  bool resourcesAlwaysShowCpu = true;
  int memoryWarningThreshold = 95;
  int swapWarningThreshold = 85;
  int cpuWarningThreshold = 90;

  bool showScreenSnip = true;
  bool showColorPicker = false;
  bool showMicToggle = false;
  bool showKeyboardToggle = true;
  bool showDarkModeToggle = true;
  bool showPerformanceProfileToggle = false;

  bool wsMonochromeIcons = true;
  int wsShown = 10;
  bool wsShowAppIcons = true;
  bool wsAlwaysShowNumbers = false;
  int wsShowNumberDelay = 300;
  std::vector<std::string> wsNumberMap;
  bool wsUseNerdFont = false;

  bool weatherEnable = false;
  bool weatherEnableGps = true;
  std::string weatherCity;
  bool weatherUseUscs = false;
  int weatherFetchInterval = 10;

  bool notificationsShowUnreadCount = false;
  bool tooltipsClickToShow = false;

  // battery
  int batteryLow = 20;
  int batteryCritical = 5;
  int batteryFull = 101;
  bool batteryAutomaticSuspend = true;
  int batterySuspend = 3;

  // audio
  bool audioProtectionEnable = false;
  double audioMaxAllowedIncrease = 10.0;
  double audioMaxAllowed = 99.0;

  // apps
  std::string appBluetooth = "kcmshell6 kcm_bluetooth";
  std::string appNetwork = "kcmshell6 kcm_networkmanagement";
  std::string appNetworkEthernet = "kcmshell6 kcm_networkmanagement";
  std::string appTaskManager = "plasma-systemmonitor --page-name Processes";
  std::string appTerminal = "kitty -1";
  std::string appVolumeMixer = "pavucontrol";

  // resources
  int resourcesUpdateInterval = 3000;
  int resourcesHistoryLength = 60;

  // tray
  bool trayMonochromeIcons = true;
  bool trayShowItemId = false;
  bool trayInvertPinnedItems = true;
  std::vector<std::string> trayPinnedItems = {"Fcitx"};
  std::vector<std::string> trayOrder;
  bool trayFilterPassive = true;

  // time
  std::string timeFormat = "hh:mm";
  std::string shortDateFormat = "dd/MM";
  std::string dateWithYearFormat = "dd/MM/yyyy";
  std::string dateFormat = "ddd, dd/MM";
  bool timeSecondPrecision = false;
  int pomodoroFocus = 1500;
  int pomodoroBreak = 300;
  int pomodoroLongBreak = 900;
  int pomodoroCyclesBeforeLongBreak = 4;

  // light
  bool nightLightAutomatic = true;
  std::string nightLightFrom = "19:00";
  std::string nightLightTo = "06:30";
  int nightLightColorTemp = 5000;
  bool antiFlashbangEnable = false;

  // sidebar
  bool keepRightSidebarLoaded = true;
  bool translatorEnable = false;
  int translatorDelay = 300;
  std::string translatorSourceLang = "auto";
  std::string translatorTargetLang = "auto";
  std::string quickTogglesStyle = "android";
  int androidToggleColumns = 5;
  std::vector<QuickToggleEntry> androidToggles = {
      {"network", 2}, {"bluetooth", 2}, {"idleInhibitor", 1},
      {"mic", 1},     {"audio", 2},     {"nightLight", 2},
  };
  bool quickSlidersEnable = false;
  bool quickSlidersShowMic = false;
  bool quickSlidersShowVolume = true;
  bool quickSlidersShowBrightness = true;

  // media / search
  bool mediaFilterDuplicatePlayers = true;
  std::string searchEngineBaseUrl = "https://www.google.com/search?q=";
  std::vector<std::string> searchExcludedSites = {"quora.com", "facebook.com"};

  // interactions / osd
  bool deadPixelWorkaround = false;
  int notificationsTimeout = 7000;
  int osdTimeout = 1000;
  std::string uiLanguage = "auto";
  std::string soundsTheme = "freedesktop";
  bool soundsBattery = false;
  bool soundsPomodoro = false;
};

class ConfigManager {
public:
  ConfigManager();
  ~ConfigManager();

  bool init();
  void reloadAll();
  void reloadConfig();
  void reloadTheme();
  void recomputeAppearance(double vibrancy = 0.3);

  // Partial persistence into ~/.config/logical/bar.json
  void setPinnedTrayItems(const std::vector<std::string> &items);
  void setTrayOrder(const std::vector<std::string> &order);
  void setTrayState(const std::vector<std::string> &pinnedItems,
                    const std::vector<std::string> &order);
  void setAndroidToggles(const std::vector<QuickToggleEntry> &toggles);
  void setBarLayout(const BarLayoutConfig &layout);
  void setNightLight(bool automatic, int colorTemp, bool persist = true);
  void setAntiFlashbang(bool enable);
  void setTranslatorLanguages(const std::string &source,
                              const std::string &target);

  int inotifyFd() const { return watcher_.fd(); }
  void processInotifyEvents();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  const BarConfig &config() const { return config_; }
  BarConfig &mutableConfig() { return config_; }
  const AppearancePalette &appearance() const { return appearance_; }
  AppearancePalette &mutableAppearance() { return appearance_; }
  const lui::Theme &theme() const { return appearance_.luiTheme; }

  const std::string &configFilePath() const { return userConfigFilePath_; }
  const std::string &colorsFilePath() const { return colorsFilePath_; }

  std::function<void()> onConfigChanged;
  std::function<void()> onThemeChanged;

private:
  void setupWatches();
  void applyConfigJsonFile(const std::string &path);
  void updateThemeColor(const std::string &key, const std::string &hex);
  void patchJsonFile(const std::function<void(void *)> &patcher);

  BarConfig config_{};
  AppearancePalette appearance_{};

  std::string systemConfigFilePath_;
  std::string logicalConfigDirPath_;
  std::string sharedSystemFilePath_;
  std::string userConfigFilePath_;
  std::string colorsDirPath_;
  std::string colorsFilePath_;

  lcore::ConfigWatcher watcher_;
  int wdLogicalDir_ = -1;
  int wdSysConfigDir_ = -1;
  int wdColorsDir_ = -1;

  int themeRetryCount_ = 0;
};

} // namespace lbar
