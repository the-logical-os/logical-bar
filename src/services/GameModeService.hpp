#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

struct sd_bus;
struct sd_bus_slot;

namespace lbar {

class HyprlandService;

// Game Mode = manual toggle || gamemoded (Feral) client present.
// Applies/restores Hyprland options and reports effective-state changes.
class GameModeService {
public:
  ~GameModeService();

  void init(HyprlandService *hypr = nullptr);
  int busFd() const;
  void processBusEvents();

  bool active() const { return manual_ || (auto_ && !autoSuppressed_); }
  bool manual() const { return manual_; }
  void setManual(bool v);
  void setAuto(bool v);
  void shutdown(); // restores Hyprland options if applied

  std::function<void(bool)> onChanged; // effective state changed

private:
  void update();
  void recountClients();
  void applyHypr();
  void restoreHypr();
  bool evalLua(const std::string &lua) const;
  void freezeProcs();
  void thawProcs();

  bool manual_ = false;
  bool auto_ = false;
  bool applied_ = false;
  bool autoSuppressed_ = false; // user turned off while gamemoded active
  HyprlandService *hypr_ = nullptr;
  std::vector<std::pair<int, std::string>> frozen_; // pid, starttime
  std::vector<std::pair<std::string, std::string>> saved_;
  sd_bus *bus_ = nullptr;
  sd_bus_slot *slots_[3] = {nullptr, nullptr, nullptr};
};

} // namespace lbar
