#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lcore {
class ProcessRunner;
}

namespace lbar {

using ProcessRunner = lcore::ProcessRunner;

struct HyprClientInfo {
  std::string address;
  std::string className;
  std::string initialClass;
  std::string title;
  int workspaceId = 0;
  int monitorId = -1;
  int width = 0;
  int height = 0;
  int fullscreen = 0;
  int pid = -1;
  bool mapped = true;
  bool hidden = false;
};

struct HyprWorkspaceInfo {
  int id = -1;
  std::string name;
  std::string monitor;
  int monitorId = -1;
  int windows = 0;
  bool hasFullscreen = false;
};

struct HyprMonitorInfo {
  int id = 0;
  std::string name;
  int activeWorkspaceId = 1;
  std::string specialWorkspaceName;
  int x = 0;
  int y = 0;
  int width = 1920;
  int height = 1080;
  double scale = 1.0;
};

struct HyprActiveWindow {
  std::string address;
  std::string appId;
  std::string title;
  bool activated = false;
};

struct HyprXkbState {
  std::vector<std::string> layoutCodes;
  std::string currentLayoutName;
  std::string currentLayoutCode;
};

class HyprlandService {
public:
  explicit HyprlandService(ProcessRunner *runner = nullptr);
  ~HyprlandService();

  bool init();
  int eventFd() const { return eventSockFd_; }
  void processEvents();
  void refreshAll();
  void refreshAllAsync();
  void dispatchAsync(const std::string &cmd) const;

  const std::vector<HyprClientInfo> &clients() const { return clients_; }
  const std::vector<HyprWorkspaceInfo> &workspaces() const {
    return workspaces_;
  }
  const std::vector<HyprMonitorInfo> &monitors() const { return monitors_; }
  const HyprActiveWindow &activeWindow() const { return activeWindow_; }
  const HyprXkbState &xkb() const { return xkb_; }

  const HyprMonitorInfo *findMonitor(const std::string &name) const;
  const HyprClientInfo *biggestWindowForWorkspace(int workspaceId) const;
  bool workspaceOccupied(int workspaceId) const;
  static constexpr bool isTrueFullscreenMode(int mode) {
    return (mode & 2) != 0;
  }
  bool monitorHasFullscreen(const std::string &monitorName) const;
  int activeWorkspaceForMonitor(const std::string &monitorName) const;
  std::string specialWorkspaceName(const std::string &monitorName) const;
  std::string activeWorkspaceMonitor() const;

  std::string sendCommand(const std::string &cmd) const;
  static std::string escapeLuaString(const std::string &s);
  void switchWorkspace(int wsId) const;
  void stepWorkspace(int delta) const;
  void toggleSpecialWorkspace(const std::string &name = "special") const;
  void moveCursor(int x, int y) const;
  std::pair<int, int> cursorPos() const;
  void reloadHyprland() const;

  // Snapshot overrides for headless screenshot tests
  void setSnapshotState(std::vector<HyprMonitorInfo> monitors,
                        std::vector<HyprWorkspaceInfo> workspaces,
                        std::vector<HyprClientInfo> clients,
                        HyprActiveWindow activeWin, HyprXkbState xkb);

  std::function<void()> onStateChanged;

private:
  bool connectEventSocket();
  void refreshXkbLayouts();
  void lookupLayoutCode(const std::string &layoutName);
  void dispatchLuaOrClassic(const std::string &luaCmd,
                            const std::string &classicCmd) const;

  std::string sock1Path_;
  std::string sock2Path_;
  int eventSockFd_ = -1;
  std::string eventBuf_;
  bool needsLayoutRefresh_ = false;
  std::string mainKeyboardName_;
  ProcessRunner *runner_ = nullptr;
  bool refreshInFlight_ = false;
  bool refreshPending_ = false;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

  std::vector<HyprClientInfo> clients_;
  std::vector<HyprWorkspaceInfo> workspaces_;
  std::vector<HyprMonitorInfo> monitors_;
  HyprActiveWindow activeWindow_{};
  HyprXkbState xkb_{};
};

} // namespace lbar
