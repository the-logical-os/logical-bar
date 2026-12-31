#pragma once

#include "core/ConfigManager.hpp"
#include "services/AudioService.hpp"
#include "services/AudioSpectrumService.hpp"
#include "services/BatteryService.hpp"
#include "services/BluetoothService.hpp"
#include "services/BrightnessService.hpp"
#include "services/DesktopEntries.hpp"
#include "services/HyprlandService.hpp"
#include "services/IconTheme.hpp"
#include "services/MprisService.hpp"
#include "services/NetworkService.hpp"
#include "services/NotificationService.hpp"
#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }
#include "services/QuickToggleService.hpp"
#include "services/RecordingService.hpp"
#include "services/ResourceUsageService.hpp"
#include "services/SysTrayService.hpp"
#include "services/SystemInfoService.hpp"
#include "services/TimerService.hpp"
#include "services/TodoService.hpp"
#include "services/TranslatorService.hpp"
#include "services/WeatherService.hpp"

#include <logical-pkg/LogicalPkg.hpp>

#include <ctime>
#include <functional>
#include <string>

namespace lbar {

enum class PowerProfileKind { PowerSaver, Balanced, Performance };

struct GlobalBarState {
  bool barOpen = true;
  bool sidebarLeftOpen = false;
  bool sidebarRightOpen = false;
  bool oskOpen = false;
  bool overviewOpen = false;
  bool mediaControlsOpen = false;
  bool superDown = false;
  bool superShowBar = false;
  bool externalHidden = false;
  PowerProfileKind powerProfile = PowerProfileKind::Balanced;
  bool hasPowerProfile = false;

  // Deterministic clock override for headless screenshot tests
  bool useFixedTime = false;
  std::tm fixedTime{};

  std::tm currentLocalTime() const;
  std::string cyclePowerProfile();
};

struct BarServices {
  ConfigManager cfg;
  ProcessRunner runner;
  SystemInfoService sysInfo;
  ResourceUsageService resources;
  TodoService todo;
  RecordingService recording;
  HyprlandService hyprland;
  DesktopEntries desktop;
  IconTheme icons;
  AudioService audio;
  AudioSpectrumService spectrum;
  BrightnessService brightness;
  MprisService mpris;
  BatteryService battery;
  NetworkService network;
  BluetoothService bluetooth;
  WeatherService weather;
  SysTrayService tray;
  NotificationService notifications;
  TimerService timers;
  QuickToggleService quickToggles;
  TranslatorService translator;
  lpkg::PackageManager packages;
  GlobalBarState state;

  BarServices();
  void initAll();
  void tickAll(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  std::function<void()> onAnyChanged;
};

} // namespace lbar
