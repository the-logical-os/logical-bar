#include "services/QuickToggleService.hpp"

#include "bar/BarState.hpp"
#include "core/Types.hpp"

#include <logical-core/IpcServer.hpp>
#include <logical-core/ProcessRunner.hpp>
#include <logical-core/ThemeTransition.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <sys/inotify.h>
#include <unistd.h>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace lbar {

namespace {

std::string firstLineTrimmed(const std::string &s) {
  size_t nl = s.find('\n');
  return trimCopy(nl == std::string::npos ? s : s.substr(0, nl));
}

bool isSimpleExecutableName(const std::string &s) {
  if (s.empty())
    return false;
  for (char c : s) {
    if (c == ' ' || c == '\t' || c == ';' || c == '|' || c == '&' || c == '$' ||
        c == '"' || c == '\'' || c == '(' || c == ')' || c == '`' || c == '<' ||
        c == '>') {
      return false;
    }
  }
  return true;
}

bool executableExistsSync(const std::string &cmd) {
  if (cmd.empty())
    return true;
  if (!isSimpleExecutableName(cmd))
    return true; // Evaluated asynchronously via shell
  if (cmd.find('/') != std::string::npos) {
    return access(cmd.c_str(), X_OK) == 0;
  }
  const char *pathEnv = std::getenv("PATH");
  if (!pathEnv || !*pathEnv)
    return false;
  std::string pathStr(pathEnv);
  size_t start = 0;
  while (start <= pathStr.size()) {
    size_t colon = pathStr.find(':', start);
    std::string dir = (colon == std::string::npos)
                          ? pathStr.substr(start)
                          : pathStr.substr(start, colon - start);
    if (!dir.empty()) {
      std::string cand = dir + "/" + cmd;
      if (access(cand.c_str(), X_OK) == 0)
        return true;
    }
    if (colon == std::string::npos)
      break;
    start = colon + 1;
  }
  return false;
}

} // namespace

QuickToggleService::QuickToggleService(ProcessRunner &runner)
    : runner_(runner), manifestDirs_(defaultTileManifestDirs()) {
  rebuildTypeLists();
}

QuickToggleService::~QuickToggleService() {
  *alive_ = false;
  closeWatches();
}

const std::vector<std::string> &QuickToggleService::builtinTypes() {
  static const std::vector<std::string> kTypes = {
      "network",          "bluetooth",      "idleInhibitor",
      "easyEffects",      "nightLight",     "darkMode",
      "cloudflareWarp",   "gameMode",       "screenSnip",
      "colorPicker",      "onScreenKeyboard", "mic",
      "audio",            "notifications",  "powerProfile",
      "musicRecognition", "antiFlashbang",  "kdeConnect",
  };
  return kTypes;
}

const std::vector<std::string> &QuickToggleService::builtinClassicTypes() {
  static const std::vector<std::string> kClassic = {
      "network",       "bluetooth",     "nightLight", "gameMode",
      "idleInhibitor", "easyEffects",   "cloudflareWarp",
  };
  return kClassic;
}

RightDialogKind QuickToggleService::dialogForType(const std::string &type) {
  if (type == "network")
    return RightDialogKind::Wifi;
  if (type == "bluetooth")
    return RightDialogKind::Bluetooth;
  if (type == "audio")
    return RightDialogKind::AudioOutput;
  if (type == "mic")
    return RightDialogKind::AudioInput;
  if (type == "nightLight")
    return RightDialogKind::NightLight;
  if (type == "kdeConnect")
    return RightDialogKind::KdeConnect;
  return RightDialogKind::None;
}

bool QuickToggleService::hasManifest(const std::string &type) const {
  return manifests_.indexById.find(type) != manifests_.indexById.end();
}

int QuickToggleService::defaultSizeFor(const std::string &type) const {
  auto it = manifests_.indexById.find(type);
  if (it != manifests_.indexById.end())
    return std::clamp(manifests_.tiles[it->second].defaultSize, 1, 2);
  return 1;
}

bool QuickToggleService::hasSecondaryAction(const std::string &type) const {
  if (dialogForType(type) != RightDialogKind::None)
    return true;
  auto it = manifests_.indexById.find(type);
  if (it != manifests_.indexById.end())
    return !manifests_.tiles[it->second].menuCommand.empty();
  return false;
}

void QuickToggleService::rebuildTypeLists() {
  availableTypes_.clear();
  for (const auto &t : builtinTypes()) {
    if (manifests_.disabledIds.count(t) == 0)
      availableTypes_.push_back(t);
  }
  classicTypes_.clear();
  for (const auto &t : builtinClassicTypes()) {
    if (manifests_.disabledIds.count(t) == 0)
      classicTypes_.push_back(t);
  }
  for (const auto &m : manifests_.tiles) {
    if (std::find(availableTypes_.begin(), availableTypes_.end(), m.id) ==
        availableTypes_.end()) {
      availableTypes_.push_back(m.id);
    }
    if (m.showInClassic &&
        std::find(classicTypes_.begin(), classicTypes_.end(), m.id) ==
            classicTypes_.end()) {
      classicTypes_.push_back(m.id);
    }
  }
}

void QuickToggleService::closeWatches() {
  if (inotifyFd_ >= 0) {
    close(inotifyFd_);
    inotifyFd_ = -1;
  }
  watchDescs_.clear();
}

void QuickToggleService::setupWatches() {
  closeWatches();
  inotifyFd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (inotifyFd_ < 0)
    return;
  for (const auto &dir : manifestDirs_) {
    std::error_code ec;
    if (fs::exists(dir, ec) && fs::is_directory(dir, ec)) {
      int wd = inotify_add_watch(inotifyFd_, dir.c_str(),
                                 IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM |
                                     IN_CREATE | IN_DELETE);
      if (wd >= 0)
        watchDescs_.push_back(wd);
    }
  }
}

void QuickToggleService::processInotifyEvents() {
  if (inotifyFd_ < 0)
    return;
  alignas(struct inotify_event) char buf[4096];
  bool sawJson = false;
  while (true) {
    ssize_t len = read(inotifyFd_, buf, sizeof(buf));
    if (len <= 0)
      break;
    size_t ulen = static_cast<size_t>(len);
    for (size_t off = 0; off + sizeof(struct inotify_event) <= ulen;) {
      auto *ev = reinterpret_cast<struct inotify_event *>(buf + off);
      size_t step = sizeof(struct inotify_event) + ev->len;
      if (step > ulen - off)
        break;
      if (ev->len > 0) {
        std::string_view name(ev->name, strnlen(ev->name, ev->len));
        if (name.size() >= 5 && name.substr(name.size() - 5) == ".json") {
          sawJson = true;
        }
      }
      off += step;
    }
  }
  if (sawJson) {
    reloadPending_ = true;
    reloadAtMs_ = steadyNowMs() + 100;
  }
}

void QuickToggleService::loadManifestsFromDirs(
    const std::vector<std::string> &dirs) {
  manifestDirs_ = dirs;
  manifests_ = loadTileManifestsFromDirs(dirs);
  std::unordered_map<std::string, ManifestRuntimeState> nextStates;
  uint64_t now = steadyNowMs();
  for (const auto &m : manifests_.tiles) {
    ManifestRuntimeState st;
    auto old = manifestState_.find(m.id);
    if (old != manifestState_.end())
      st = old->second;
    if (!m.checkAvailable.empty() && isSimpleExecutableName(m.checkAvailable)) {
      st.available = executableExistsSync(m.checkAvailable);
    } else {
      st.available = true;
    }
    st.nextPollMs =
        (m.pollIntervalMs > 0) ? (now + static_cast<uint64_t>(m.pollIntervalMs))
                               : 0;
    nextStates.emplace(m.id, std::move(st));
  }
  manifestState_ = std::move(nextStates);
  rebuildTypeLists();
  notify();
}

void QuickToggleService::reloadManifests() {
  loadManifestsFromDirs(defaultTileManifestDirs());
  setupWatches();
  refreshExternal();
}

void QuickToggleService::init() {
  extra_.easyEffectsAvailable = executableExistsSync("easyeffects");
  extra_.cloudflareWarpAvailable = executableExistsSync("warp-cli");
  extra_.musicRecognitionAvailable = executableExistsSync("songrec");
  extra_.kdeConnect.available = executableExistsSync("kdeconnect-cli");
  loadManifestsFromDirs(defaultTileManifestDirs());
  setupWatches();
  refreshExternal();
}

void QuickToggleService::refreshManifestTile(const QuickTileManifest &m,
                                             uint64_t nowMs) {
  auto &rt = manifestState_[m.id];
  if (m.pollIntervalMs > 0) {
    rt.nextPollMs = nowMs + static_cast<uint64_t>(m.pollIntervalMs);
  }
  auto alive = alive_;
  std::string id = m.id;

  if (!m.checkAvailable.empty()) {
    if (isSimpleExecutableName(m.checkAvailable)) {
      bool av = executableExistsSync(m.checkAvailable);
      if (rt.available != av) {
        rt.available = av;
        notify();
      }
    } else {
      runner_.runAsync({"sh", "-c", m.checkAvailable},
                       [this, alive, id](int code, std::string) {
                         if (!*alive)
                           return;
                         auto it = manifestState_.find(id);
                         if (it == manifestState_.end())
                           return;
                         bool av = (code == 0);
                         if (it->second.available != av) {
                           it->second.available = av;
                           notify();
                         }
                       });
    }
  }

  if (!m.statusCommand.empty()) {
    runner_.runAsync(
        {"sh", "-c", m.statusCommand},
        [this, alive, id](int code, std::string out) {
          if (!*alive)
            return;
          auto it = manifestState_.find(id);
          if (it == manifestState_.end())
            return;
          bool act = (code == 0);
          std::string line = firstLineTrimmed(out);
          std::string nextText;
          std::string nextIcon;
          bool parsedJson = false;
          if (!line.empty() && line.front() == '{') {
            try {
              json j = json::parse(out);
              if (j.is_object()) {
                parsedJson = true;
                if (j.contains("active") && j["active"].is_boolean())
                  act = j["active"].get<bool>();
                if (j.contains("text") && j["text"].is_string())
                  nextText = j["text"].get<std::string>();
                if (j.contains("icon") && j["icon"].is_string())
                  nextIcon = j["icon"].get<std::string>();
              }
            } catch (...) {
            }
          }
          if (!parsedJson && !line.empty()) {
            nextText = line;
          }
          bool changed = (it->second.toggled != act ||
                          (!nextText.empty() &&
                           it->second.statusText != nextText) ||
                          (parsedJson && it->second.iconOverride != nextIcon));
          it->second.toggled = act;
          if (parsedJson) {
            it->second.statusText = nextText;
            it->second.iconOverride = nextIcon;
          } else if (!nextText.empty()) {
            it->second.statusText = nextText;
          }
          if (changed)
            notify();
        });
  } else if (!m.process.empty()) {
    runner_.runAsync({"pgrep", "-x", m.process},
                     [this, alive, id](int code, std::string) {
                       if (!*alive)
                         return;
                       auto it = manifestState_.find(id);
                       if (it == manifestState_.end())
                         return;
                       bool act = (code == 0);
                       if (it->second.toggled != act) {
                         it->second.toggled = act;
                         notify();
                       }
                     });
  }

  if (!m.statusTextCommand.empty()) {
    runner_.runAsync({"sh", "-c", m.statusTextCommand},
                     [this, alive, id](int code, std::string out) {
                       if (!*alive || code != 0)
                         return;
                       auto it = manifestState_.find(id);
                       if (it == manifestState_.end())
                         return;
                       std::string line = firstLineTrimmed(out);
                       if (it->second.statusText != line) {
                         it->second.statusText = line;
                         notify();
                       }
                     });
  }
}

void QuickToggleService::refreshExternal() {
  auto alive = alive_;
  if (extra_.easyEffectsAvailable) {
    runner_.runAsync({"pgrep", "-x", "easyeffects"},
                     [this, alive](int code, std::string) {
                       if (!*alive)
                         return;
                       bool act = (code == 0);
                       if (extra_.easyEffectsActive != act) {
                         extra_.easyEffectsActive = act;
                         notify();
                       }
                     });
  }
  if (extra_.cloudflareWarpAvailable) {
    runner_.runAsync({"warp-cli", "status"},
                     [this, alive](int code, std::string out) {
                       if (!*alive)
                         return;
                       bool act = (code == 0 &&
                                   out.find("Connected") != std::string::npos);
                       if (extra_.cloudflareWarpActive != act) {
                         extra_.cloudflareWarpActive = act;
                         notify();
                       }
                     });
  }
  if (extra_.kdeConnect.available) {
    runner_.runAsync(
        {"kdeconnect-cli", "-a", "--name-only"},
        [this, alive](int code, std::string out) {
          if (!*alive)
            return;
          std::string name = firstLineTrimmed(out);
          bool has = (code == 0 && !name.empty());
          if (extra_.kdeConnect.hasDevice != has ||
              extra_.kdeConnect.primaryDeviceName != name) {
            extra_.kdeConnect.hasDevice = has;
            extra_.kdeConnect.primaryDeviceName = name;
            notify();
          }
        });
  }

  uint64_t now = steadyNowMs();
  for (const auto &m : manifests_.tiles) {
    refreshManifestTile(m, now);
  }
}

void QuickToggleService::tick(uint64_t nowMs) {
  if (reloadPending_) {
    if (reloadAtMs_ == 0) {
      reloadAtMs_ = nowMs + 100;
    } else if (nowMs >= reloadAtMs_) {
      reloadPending_ = false;
      reloadAtMs_ = 0;
      reloadManifests();
    }
  }

  for (const auto &m : manifests_.tiles) {
    auto it = manifestState_.find(m.id);
    if (it == manifestState_.end())
      continue;
    bool dueRefresh =
        (it->second.refreshAtMs > 0 && nowMs >= it->second.refreshAtMs);
    bool duePoll = (m.pollIntervalMs > 0 && it->second.nextPollMs > 0 &&
                    nowMs >= it->second.nextPollMs);
    if (dueRefresh || duePoll) {
      it->second.refreshAtMs = 0;
      refreshManifestTile(m, nowMs);
    }
  }
}

uint64_t QuickToggleService::nextWakeupMs(uint64_t nowMs) const {
  uint64_t best = std::numeric_limits<uint64_t>::max();
  auto consider = [&](uint64_t at) {
    if (at == 0)
      return;
    best = std::min(best, at <= nowMs ? 0 : (at - nowMs));
  };
  if (reloadPending_) {
    if (reloadAtMs_ == 0)
      return 0;
    consider(reloadAtMs_);
  }
  for (const auto &[id, rt] : manifestState_) {
    consider(rt.refreshAtMs);
    consider(rt.nextPollMs);
  }
  return best;
}

bool QuickToggleService::isToggled(const std::string &type,
                                   const BarServices &svc) const {
  if (type == "network") {
    const auto &net = svc.network.state();
    return net.ethernet || net.wifiEnabled;
  }
  if (type == "bluetooth")
    return svc.bluetooth.state().enabled;
  if (type == "idleInhibitor")
    return extra_.idleInhibitor;
  if (type == "easyEffects")
    return extra_.easyEffectsActive;
  if (type == "nightLight")
    return svc.brightness.state().tempActive;
  if (type == "darkMode")
    return svc.cfg.appearance().m3.darkmode;
  if (type == "cloudflareWarp")
    return extra_.cloudflareWarpActive;
  if (type == "gameMode")
    return extra_.gameMode;
  if (type == "onScreenKeyboard")
    return svc.state.oskOpen;
  if (type == "mic")
    return !svc.audio.state().sourceMuted;
  if (type == "audio")
    return !svc.audio.state().sinkMuted;
  if (type == "notifications")
    return svc.notifications.silent();
  if (type == "powerProfile")
    return svc.state.powerProfile != PowerProfileKind::PowerSaver;
  if (type == "musicRecognition")
    return extra_.musicRecognitionActive;
  if (type == "antiFlashbang")
    return extra_.antiFlashbangShader;
  if (type == "kdeConnect")
    return extra_.kdeConnect.hasDevice;
  if (auto it = manifests_.indexById.find(type);
      it != manifests_.indexById.end()) {
    const auto &mf = manifests_.tiles[it->second];
    if (mf.kind != "toggle")
      return false;
    if (auto sit = manifestState_.find(type); sit != manifestState_.end())
      return sit->second.toggled;
  }
  return false;
}

QuickToggleModel QuickToggleService::modelFor(const std::string &type,
                                              const BarServices &svc) const {
  QuickToggleModel m;
  m.type = type;

  if (type == "network") {
    const auto &net = svc.network.state();
    m.name = net.ethernet ? "Ethernet" : "Internet";
    m.icon = net.materialSymbol();
    m.toggled = net.ethernet || net.wifiEnabled;
    m.hasMenu = true;
    m.hasStatusText = true;
    if (net.ethernet)
      m.statusText = "Connected";
    else if (!net.wifiEnabled)
      m.statusText = "Off";
    else if (!net.networkName.empty())
      m.statusText = net.networkName;
    else
      m.statusText = "Disconnected";
    m.tooltipText = "Network | Right-click for networks";
  } else if (type == "bluetooth") {
    const auto &bt = svc.bluetooth.state();
    m.name = "Bluetooth";
    m.available = bt.available;
    m.toggled = bt.enabled;
    m.hasMenu = true;
    m.hasStatusText = true;
    m.icon = bt.connected ? "bluetooth_connected"
                          : (bt.enabled ? "bluetooth" : "bluetooth_disabled");
    if (!bt.enabled)
      m.statusText = "Off";
    else if (bt.connected && !bt.firstActiveDeviceName.empty())
      m.statusText = bt.firstActiveDeviceName;
    else if (bt.connected)
      m.statusText = "Connected";
    else
      m.statusText = "On";
    m.tooltipText = "Bluetooth | Right-click for devices";
  } else if (type == "idleInhibitor") {
    m.name = "Keep awake";
    m.icon = "coffee";
    m.toggled = extra_.idleInhibitor;
    m.hasStatusText = true;
    m.statusText = extra_.idleInhibitor ? "On" : "Off";
    m.tooltipText = "Prevent screen from sleeping";
  } else if (type == "easyEffects") {
    m.name = "EasyEffects";
    m.icon = "graphic_eq";
    m.available = extra_.easyEffectsAvailable;
    m.toggled = extra_.easyEffectsActive;
    m.hasStatusText = true;
    m.statusText = extra_.easyEffectsActive ? "On" : "Off";
    m.tooltipText = "Audio effects";
  } else if (type == "nightLight") {
    const auto &br = svc.brightness.state();
    m.name = "Night Light";
    m.icon = "nightlight";
    m.toggled = br.tempActive;
    m.hasMenu = true;
    m.hasStatusText = true;
    m.statusText =
        br.tempActive ? (std::to_string(br.colorTemp) + "K") : "Off";
    m.tooltipText = "Eye protection & Night Light";
  } else if (type == "darkMode") {
    bool dark = svc.cfg.appearance().m3.darkmode;
    m.name = dark ? "Dark mode" : "Light mode";
    m.icon = dark ? "dark_mode" : "light_mode";
    m.toggled = dark;
    m.hasStatusText = true;
    m.statusText = dark ? "Dark" : "Light";
    m.tooltipText = "Toggle dark/light theme";
  } else if (type == "cloudflareWarp") {
    m.name = "WARP";
    m.icon = "cloud";
    m.available = extra_.cloudflareWarpAvailable;
    m.toggled = extra_.cloudflareWarpActive;
    m.hasStatusText = true;
    m.statusText = extra_.cloudflareWarpActive ? "Connected" : "Off";
    m.tooltipText = "Cloudflare WARP";
  } else if (type == "gameMode") {
    m.name = "Game mode";
    m.icon = "sports_esports";
    m.toggled = extra_.gameMode;
    m.hasStatusText = true;
    m.statusText = extra_.gameMode ? "On" : "Off";
    m.tooltipText = "Disable animations & blur for gaming";
  } else if (type == "screenSnip") {
    m.name = "Screen snip";
    m.icon = "screenshot_region";
    m.tooltipText = "Capture a region of the screen";
  } else if (type == "colorPicker") {
    m.name = "Color picker";
    m.icon = "colorize";
    m.tooltipText = "Pick a color from the screen";
  } else if (type == "onScreenKeyboard") {
    m.name = "Keyboard";
    m.icon = "keyboard";
    m.toggled = svc.state.oskOpen;
    m.tooltipText = "Toggle on-screen keyboard";
  } else if (type == "mic") {
    const auto &au = svc.audio.state();
    m.name = "Mic";
    m.icon = au.sourceMuted ? "mic_off" : "mic";
    m.toggled = !au.sourceMuted;
    m.hasMenu = true;
    m.hasStatusText = true;
    m.statusText = au.sourceMuted
                       ? "Muted"
                       : (std::to_string(
                              static_cast<int>(au.sourceVolume * 100.0 + 0.5)) +
                          "%");
    m.tooltipText = "Microphone | Right-click for mixer";
  } else if (type == "audio") {
    const auto &au = svc.audio.state();
    m.name = "Audio";
    m.icon = au.sinkMuted ? "volume_off" : "volume_up";
    m.toggled = !au.sinkMuted;
    m.hasMenu = true;
    m.hasStatusText = true;
    m.statusText = au.sinkMuted
                       ? "Muted"
                       : (std::to_string(
                              static_cast<int>(au.sinkVolume * 100.0 + 0.5)) +
                          "%");
    m.tooltipText = "Audio output | Right-click for mixer";
  } else if (type == "notifications") {
    bool sil = svc.notifications.silent();
    m.name = "DND";
    m.icon = sil ? "notifications_off" : "notifications";
    m.toggled = sil;
    m.hasStatusText = true;
    m.statusText = sil ? "Silent" : "On";
    m.tooltipText = "Do Not Disturb";
  } else if (type == "powerProfile") {
    m.name = "Power";
    m.hasStatusText = true;
    if (svc.state.powerProfile == PowerProfileKind::PowerSaver) {
      m.icon = "energy_savings_leaf";
      m.statusText = "Saver";
      m.toggled = false;
    } else if (svc.state.powerProfile == PowerProfileKind::Performance) {
      m.icon = "local_fire_department";
      m.statusText = "Perf";
      m.toggled = true;
    } else {
      m.icon = "airwave";
      m.statusText = "Balanced";
      m.toggled = true;
    }
    m.tooltipText = "Cycle power profile";
  } else if (type == "musicRecognition") {
    m.name = "Recognize";
    m.icon = "music_cast";
    m.available = extra_.musicRecognitionAvailable;
    m.toggled = extra_.musicRecognitionActive;
    m.tooltipText = "Identify playing music";
  } else if (type == "antiFlashbang") {
    m.name = "Dim flash";
    m.icon = "contrast";
    m.toggled = extra_.antiFlashbangShader;
    m.hasStatusText = true;
    m.statusText = extra_.antiFlashbangShader ? "On" : "Off";
    m.tooltipText = "Anti-flashbang content dimming";
  } else if (type == "kdeConnect") {
    m.name = "KDE Connect";
    m.icon = extra_.kdeConnect.hasDevice ? "smartphone" : "phonelink_off";
    m.available = extra_.kdeConnect.available || extra_.kdeConnect.hasDevice;
    m.toggled = extra_.kdeConnect.hasDevice;
    m.hasMenu = true;
    m.hasStatusText = true;
    m.statusText = extra_.kdeConnect.hasDevice
                       ? extra_.kdeConnect.primaryDeviceName
                       : "Disconnected";
    m.tooltipText = "KDE Connect devices";
  } else if (auto it = manifests_.indexById.find(type);
             it != manifests_.indexById.end()) {
    const auto &mf = manifests_.tiles[it->second];
    ManifestRuntimeState rt{};
    if (auto sit = manifestState_.find(type); sit != manifestState_.end())
      rt = sit->second;
    bool isToggle = (mf.kind == "toggle");
    m.name = mf.name.empty() ? toTitleCase(mf.id) : mf.name;
    m.available = rt.available;
    m.toggled = isToggle ? rt.toggled : false;
    if (!rt.iconOverride.empty())
      m.icon = rt.iconOverride;
    else if (!m.toggled && !mf.iconOff.empty())
      m.icon = mf.iconOff;
    else
      m.icon = mf.icon;
    m.hasMenu = !mf.menuCommand.empty();
    if (!rt.statusText.empty()) {
      m.hasStatusText = true;
      m.statusText = rt.statusText;
    } else if (isToggle) {
      m.hasStatusText = true;
      m.statusText = m.toggled ? mf.statusOn : mf.statusOff;
    }
    m.tooltipText = mf.tooltip.empty() ? m.name : mf.tooltip;
  } else {
    m.name = type;
    m.icon = "tune";
  }
  return m;
}

void QuickToggleService::triggerMain(const std::string &type,
                                     BarServices &svc) {
  if (type == "network") {
    svc.network.toggleWifi();
  } else if (type == "bluetooth") {
    svc.bluetooth.toggleEnabled();
  } else if (type == "idleInhibitor") {
    extra_.idleInhibitor = !extra_.idleInhibitor;
    notify();
  } else if (type == "easyEffects") {
    if (extra_.easyEffectsActive) {
      runner_.spawnDetachedAsync({"pkill", "-x", "easyeffects"});
      extra_.easyEffectsActive = false;
    } else {
      runner_.spawnDetachedAsync({"easyeffects", "--gapplication-service"});
      extra_.easyEffectsActive = true;
    }
    notify();
  } else if (type == "nightLight") {
    bool next = !svc.brightness.state().tempActive;
    svc.brightness.toggleTemperature(next, svc.cfg.config().nightLightColorTemp);
  } else if (type == "darkMode") {
    bool nextDark = !svc.cfg.appearance().m3.darkmode;
    std::string mode = nextDark ? "dark" : "light";
    lcore::CursorOrigin origin;
    lcore::queryHyprlandCursorOrigin(origin);
    std::string cmd = origin.valid
                          ? ("mode " + mode + " " +
                             lcore::serializeCursorOrigin(origin))
                          : ("mode " + mode);
    std::string reply;
    if (!lcore::IpcServer::sendCommand("logical-wallpaper", cmd, &reply, 150) ||
        reply.rfind("ok", 0) != 0) {
      if (!lcore::ProcessRunner::spawnDetached(
              {"logical-wallpaper", "--mode", mode})) {
        svc.cfg.mutableAppearance().applyBaselineScheme(nextDark);
        svc.cfg.recomputeAppearance();
        if (svc.cfg.onThemeChanged)
          svc.cfg.onThemeChanged();
      }
    }
    notify();
  } else if (type == "cloudflareWarp") {
    const char *sub = extra_.cloudflareWarpActive ? "disconnect" : "connect";
    runner_.spawnDetachedAsync({"warp-cli", sub});
    extra_.cloudflareWarpActive = !extra_.cloudflareWarpActive;
    notify();
  } else if (type == "gameMode") {
    if (onToggleGameMode)
      onToggleGameMode();
  } else if (type == "screenSnip") {
    if (onRequestCloseSidebar)
      onRequestCloseSidebar();
    runner_.spawnDetachedAsync({"bash", "-c",
                         "sleep 0.15; hyprshot -m region || grim -g \"$(slurp)\" - | wl-copy"});
  } else if (type == "colorPicker") {
    if (onRequestCloseSidebar)
      onRequestCloseSidebar();
    runner_.spawnDetachedAsync({"bash", "-c", "sleep 0.15; hyprpicker -a"});
  } else if (type == "onScreenKeyboard") {
    svc.state.oskOpen = !svc.state.oskOpen;
    notify();
  } else if (type == "mic") {
    svc.audio.toggleSourceMute();
  } else if (type == "audio") {
    svc.audio.toggleSinkMute();
  } else if (type == "notifications") {
    svc.notifications.setSilent(!svc.notifications.silent());
  } else if (type == "powerProfile") {
    std::string p = svc.state.cyclePowerProfile();
    runner_.spawnDetachedAsync({"powerprofilesctl", "set", p});
    notify();
  } else if (type == "musicRecognition") {
    extra_.musicRecognitionActive = !extra_.musicRecognitionActive;
    if (extra_.musicRecognitionActive && extra_.musicRecognitionAvailable) {
      auto alive = alive_;
      runner_.runAsync({"songrec", "recognize", "-d"},
                       [this, alive](int, std::string) {
                         if (!*alive)
                           return;
                         extra_.musicRecognitionActive = false;
                         notify();
                       });
    }
    notify();
  } else if (type == "antiFlashbang") {
    extra_.antiFlashbangShader = !extra_.antiFlashbangShader;
    notify();
  } else if (type == "kdeConnect") {
    refreshExternal();
  } else if (auto it = manifests_.indexById.find(type);
             it != manifests_.indexById.end()) {
    const auto &mf = manifests_.tiles[it->second];
    auto &rt = manifestState_[type];
    if (mf.closeSidebarOnClick && onRequestCloseSidebar)
      onRequestCloseSidebar();

    std::string cmd;
    if (mf.kind == "toggle") {
      bool nextOn = !rt.toggled;
      if (nextOn && !mf.onCommand.empty())
        cmd = mf.onCommand;
      else if (!nextOn && !mf.offCommand.empty())
        cmd = mf.offCommand;
      else if (!mf.toggleCommand.empty())
        cmd = mf.toggleCommand;
      else
        cmd = mf.command;
      rt.toggled = nextOn;
      if (!mf.statusCommand.empty() || !mf.process.empty() ||
          !mf.statusTextCommand.empty()) {
        rt.refreshAtMs = steadyNowMs() + 350;
      }
    } else {
      cmd = !mf.command.empty() ? mf.command : mf.toggleCommand;
    }

    if (!cmd.empty()) {
      runner_.spawnShellDetached(cmd);
    }
    notify();
  }
}

void QuickToggleService::triggerSecondary(const std::string &type,
                                          BarServices &svc) {
  (void)svc;
  auto it = manifests_.indexById.find(type);
  if (it == manifests_.indexById.end())
    return;
  const auto &mf = manifests_.tiles[it->second];
  if (mf.menuCommand.empty())
    return;
  if (mf.closeSidebarOnClick && onRequestCloseSidebar)
    onRequestCloseSidebar();
  runner_.spawnShellDetached(mf.menuCommand);
}

} // namespace lbar
