#include "services/HyprlandService.hpp"
#include "core/Types.hpp"
#include <logical-core/ProcessRunner.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

using json = nlohmann::json;

namespace lbar {

namespace {
std::string sendHyprCommandPath(const std::string &sockPath,
                                const std::string &cmd) {
  if (sockPath.empty())
    return "";
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    return "";

  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (sockPath.size() >= sizeof(addr.sun_path)) {
    close(fd);
    return "";
  }
  std::strncpy(addr.sun_path, sockPath.c_str(), sizeof(addr.sun_path) - 1);

  timeval tv{};
  tv.tv_sec = 0;
  tv.tv_usec = 500000;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    close(fd);
    return "";
  }

  size_t off = 0;
  while (off < cmd.size()) {
    ssize_t w = write(fd, cmd.data() + off, cmd.size() - off);
    if (w > 0)
      off += static_cast<size_t>(w);
    else if (w < 0 && errno == EINTR)
      continue;
    else
      break;
  }
  std::string resp;
  char buf[8192];
  while (true) {
    ssize_t n = read(fd, buf, sizeof(buf));
    if (n > 0)
      resp.append(buf, static_cast<size_t>(n));
    else if (n < 0 && errno == EINTR)
      continue;
    else
      break;
  }
  close(fd);
  return resp;
}

struct ParsedHyprState {
  bool hasMonitors = false;
  std::vector<HyprMonitorInfo> monitors;
  bool hasWorkspaces = false;
  std::vector<HyprWorkspaceInfo> workspaces;
  bool hasClients = false;
  std::vector<HyprClientInfo> clients;
  bool hasActiveWin = false;
  HyprActiveWindow activeWindow{};
};

ParsedHyprState fetchHyprStateFromSocket(const std::string &sockPath) {
  ParsedHyprState out;
  std::string monitorsJson = sendHyprCommandPath(sockPath, "j/monitors");
  std::string workspacesJson = sendHyprCommandPath(sockPath, "j/workspaces");
  std::string clientsJson = sendHyprCommandPath(sockPath, "j/clients");
  std::string activeWinJson = sendHyprCommandPath(sockPath, "j/activewindow");

  if (!monitorsJson.empty()) {
    try {
      json jm = json::parse(monitorsJson);
      if (jm.is_array()) {
        out.hasMonitors = true;
        for (const auto &it : jm) {
          HyprMonitorInfo m;
          m.id = it.value("id", 0);
          m.name = it.value("name", "");
          m.x = it.value("x", 0);
          m.y = it.value("y", 0);
          m.width = it.value("width", 1920);
          m.height = it.value("height", 1080);
          m.scale = it.value("scale", 1.0);
          if (it.contains("activeWorkspace") &&
              it["activeWorkspace"].is_object()) {
            m.activeWorkspaceId = it["activeWorkspace"].value("id", 1);
          }
          if (it.contains("specialWorkspace") &&
              it["specialWorkspace"].is_object()) {
            int spId = it["specialWorkspace"].value("id", 0);
            std::string sn = it["specialWorkspace"].value("name", "");
            if (sn.rfind("special:", 0) == 0)
              sn = sn.substr(8);
            if (sn.empty() && spId != 0)
              sn = "special";
            m.specialWorkspaceName = sn;
          }
          out.monitors.push_back(std::move(m));
        }
      }
    } catch (...) {
    }
  }

  if (!workspacesJson.empty()) {
    try {
      json jw = json::parse(workspacesJson);
      if (jw.is_array()) {
        out.hasWorkspaces = true;
        for (const auto &it : jw) {
          int id = it.value("id", -1);
          if (id < 1 || id > 100)
            continue;
          HyprWorkspaceInfo w;
          w.id = id;
          w.name = it.value("name", std::to_string(id));
          w.monitor = it.value("monitor", "");
          w.monitorId = it.value("monitorID", -1);
          w.windows = it.value("windows", 0);
          w.hasFullscreen = false;
          out.workspaces.push_back(std::move(w));
        }
      }
    } catch (...) {
    }
  }

  if (!clientsJson.empty()) {
    try {
      json jc = json::parse(clientsJson);
      if (jc.is_array()) {
        out.hasClients = true;
        for (const auto &it : jc) {
          HyprClientInfo c;
          c.address = it.value("address", "");
          c.className = it.value("class", "");
          c.initialClass = it.value("initialClass", "");
          c.title = it.value("title", "");
          c.monitorId = it.value("monitor", -1);
          if (it.contains("fullscreen")) {
            const auto &fs = it["fullscreen"];
            if (fs.is_number_integer())
              c.fullscreen = fs.get<int>();
            else if (fs.is_boolean())
              c.fullscreen = fs.get<bool>() ? 2 : 0;
          }
          c.pid = it.value("pid", -1);
          c.mapped = it.value("mapped", true);
          c.hidden = it.value("hidden", false);
          if (it.contains("workspace") && it["workspace"].is_object()) {
            c.workspaceId = it["workspace"].value("id", -1);
          }
          if (it.contains("size") && it["size"].is_array() &&
              it["size"].size() >= 2) {
            c.width = it["size"][0].get<int>();
            c.height = it["size"][1].get<int>();
          }
          out.clients.push_back(std::move(c));
        }
      }
    } catch (...) {
    }
  }

  if (out.hasClients && out.hasWorkspaces) {
    for (auto &w : out.workspaces) {
      w.hasFullscreen = false;
      for (const auto &c : out.clients) {
        if (c.workspaceId == w.id && c.mapped && !c.hidden &&
            HyprlandService::isTrueFullscreenMode(c.fullscreen)) {
          w.hasFullscreen = true;
          break;
        }
      }
    }
  }

  out.hasActiveWin = true;
  if (!activeWinJson.empty()) {
    try {
      json ja = json::parse(activeWinJson);
      if (ja.is_object() && ja.contains("address")) {
        out.activeWindow.address = ja.value("address", "");
        out.activeWindow.appId = ja.value("class", "");
        out.activeWindow.title = ja.value("title", "");
        out.activeWindow.activated = !out.activeWindow.address.empty() &&
                                     out.activeWindow.address != "0x0";
      }
    } catch (...) {
    }
  }
  return out;
}
} // namespace

HyprlandService::HyprlandService(lcore::ProcessRunner *runner) : runner_(runner) {}

HyprlandService::~HyprlandService() {
  *alive_ = false;
  if (eventSockFd_ >= 0) {
    close(eventSockFd_);
    eventSockFd_ = -1;
  }
}

bool HyprlandService::init() {
  const char *sig = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
  const char *runtime = std::getenv("XDG_RUNTIME_DIR");
  if (!sig || !*sig || !runtime || !*runtime)
    return false;

  std::string base = std::string(runtime) + "/hypr/" + sig;
  sock1Path_ = base + "/.socket.sock";
  sock2Path_ = base + "/.socket2.sock";

  connectEventSocket();
  refreshAll();
  refreshXkbLayouts();
  return true;
}

bool HyprlandService::connectEventSocket() {
  if (eventSockFd_ >= 0) {
    close(eventSockFd_);
    eventSockFd_ = -1;
  }
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0)
    return false;

  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (sock2Path_.size() >= sizeof(addr.sun_path)) {
    close(fd);
    return false;
  }
  std::strncpy(addr.sun_path, sock2Path_.c_str(), sizeof(addr.sun_path) - 1);

  if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    close(fd);
    return false;
  }
  eventSockFd_ = fd;
  return true;
}

std::string HyprlandService::escapeLuaString(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '\\' || c == '"')
      out.push_back('\\');
    out.push_back(c);
  }
  return out;
}

std::string HyprlandService::sendCommand(const std::string &cmd) const {
  return sendHyprCommandPath(sock1Path_, cmd);
}

void HyprlandService::dispatchAsync(const std::string &cmd) const {
  if (runner_ && !sock1Path_.empty()) {
    std::string sock = sock1Path_;
    std::string full = "dispatch " + cmd;
    runner_->runJob([sock = std::move(sock), full = std::move(full)]() {
      sendHyprCommandPath(sock, full);
    }, {});
  } else {
    sendCommand("dispatch " + cmd);
  }
}

void HyprlandService::dispatchLuaOrClassic(
    const std::string &luaCmd, const std::string &classicCmd) const {
  std::string res = trimCopy(sendCommand("dispatch " + luaCmd));
  if (res != "ok" && !classicCmd.empty()) {
    sendCommand("dispatch " + classicCmd);
  }
}

void HyprlandService::switchWorkspace(int wsId) const {
  std::string id = std::to_string(wsId);
  dispatchLuaOrClassic("hl.dsp.focus({workspace = " + id + "})",
                       "workspace " + id);
}

void HyprlandService::stepWorkspace(int delta) const {
  std::string arg = (delta > 0) ? "r+1" : "r-1";
  dispatchLuaOrClassic("hl.dsp.focus({workspace = \"" + arg + "\"})",
                       "workspace " + arg);
}

void HyprlandService::toggleSpecialWorkspace(const std::string &name) const {
  dispatchLuaOrClassic(
      "hl.dsp.workspace.toggle_special(\"" + escapeLuaString(name) + "\")",
      "togglespecialworkspace " + name);
}

void HyprlandService::moveCursor(int x, int y) const {
  std::string sx = std::to_string(x);
  std::string sy = std::to_string(y);
  dispatchLuaOrClassic("hl.dsp.cursor.move({x=" + sx + ",y=" + sy + "})",
                       "movecursor " + sx + " " + sy);
}

std::pair<int, int> HyprlandService::cursorPos() const {
  std::string raw = sendCommand("cursorpos");
  size_t comma = raw.find(',');
  if (comma == std::string::npos)
    return {0, 0};
  try {
    return {std::stoi(trimCopy(raw.substr(0, comma))),
            std::stoi(trimCopy(raw.substr(comma + 1)))};
  } catch (...) {
    return {0, 0};
  }
}

void HyprlandService::reloadHyprland() const { sendCommand("reload"); }

void HyprlandService::processEvents() {
  if (eventSockFd_ < 0)
    return;
  char buf[4096];
  while (true) {
    ssize_t n = read(eventSockFd_, buf, sizeof(buf));
    if (n > 0) {
      eventBuf_.append(buf, static_cast<size_t>(n));
    } else if (n == 0) {
      close(eventSockFd_);
      eventSockFd_ = -1;
      break;
    } else if (errno == EINTR) {
      continue;
    } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
      break;
    } else {
      close(eventSockFd_);
      eventSockFd_ = -1;
      break;
    }
  }

  bool needRefresh = false;
  bool xkbChanged = false;
  size_t start = 0;
  size_t nl = 0;
  while ((nl = eventBuf_.find('\n', start)) != std::string::npos) {
    size_t sep = eventBuf_.find(">>", start);
    if (sep != std::string::npos && sep < nl) {
      std::string_view ev(eventBuf_.data() + start, sep - start);
      std::string_view data(eventBuf_.data() + sep + 2, nl - (sep + 2));
      if (ev == "activelayout") {
        if (needsLayoutRefresh_ || xkb_.layoutCodes.empty()) {
          needsLayoutRefresh_ = false;
          refreshXkbLayouts();
        }
        size_t comma = data.find(',');
        if (comma != std::string_view::npos) {
          std::string kbd(data.substr(0, comma));
          std::string keymap(data.substr(comma + 1));
          if (!mainKeyboardName_.empty() && kbd != mainKeyboardName_) {
            refreshXkbLayouts();
            xkbChanged = true;
          } else {
            xkb_.currentLayoutName = keymap;
            lookupLayoutCode(xkb_.currentLayoutName);
            xkbChanged = true;
          }
        }
      } else if (ev == "configreloaded") {
        needsLayoutRefresh_ = false;
        refreshXkbLayouts();
        xkbChanged = true;
      } else if (ev != "openlayer" && ev != "closelayer" &&
                 ev != "screencast") {
        needRefresh = true;
      }
    }
    start = nl + 1;
  }
  if (start > 0)
    eventBuf_.erase(0, start);
  else if (eventBuf_.size() > 262144)
    eventBuf_.clear();

  if (needRefresh) {
    if (runner_)
      refreshAllAsync();
    else
      refreshAll();
  }
  if ((xkbChanged || (needRefresh && !runner_)) && onStateChanged)
    onStateChanged();
}

void HyprlandService::refreshAllAsync() {
  if (!runner_ || sock1Path_.empty()) {
    refreshAll();
    if (onStateChanged)
      onStateChanged();
    return;
  }
  if (refreshInFlight_) {
    refreshPending_ = true;
    return;
  }
  refreshInFlight_ = true;
  std::string sock = sock1Path_;
  auto parsed = std::make_shared<ParsedHyprState>();
  auto alive = alive_;
  runner_->runJob(
      [sock = std::move(sock), parsed]() {
        *parsed = fetchHyprStateFromSocket(sock);
      },
      [this, alive, parsed]() {
        if (!*alive)
          return;
        refreshInFlight_ = false;
        if (parsed->hasMonitors)
          monitors_ = std::move(parsed->monitors);
        if (parsed->hasWorkspaces)
          workspaces_ = std::move(parsed->workspaces);
        if (parsed->hasClients)
          clients_ = std::move(parsed->clients);
        if (parsed->hasActiveWin)
          activeWindow_ = std::move(parsed->activeWindow);
        if (onStateChanged)
          onStateChanged();
        if (refreshPending_) {
          refreshPending_ = false;
          refreshAllAsync();
        }
      });
}

void HyprlandService::refreshAll() {
  ParsedHyprState parsed = fetchHyprStateFromSocket(sock1Path_);
  if (parsed.hasMonitors)
    monitors_ = std::move(parsed.monitors);
  if (parsed.hasWorkspaces)
    workspaces_ = std::move(parsed.workspaces);
  if (parsed.hasClients)
    clients_ = std::move(parsed.clients);
  if (parsed.hasActiveWin)
    activeWindow_ = std::move(parsed.activeWindow);

  if (xkb_.layoutCodes.empty()) {
    refreshXkbLayouts();
  }
}

void HyprlandService::refreshXkbLayouts() {
  std::string raw = sendCommand("j/devices");
  if (raw.empty())
    return;
  try {
    json j = json::parse(raw);
    if (!j.contains("keyboards") || !j["keyboards"].is_array())
      return;
    const json *mainKb = nullptr;
    const json *multiKb = nullptr;
    for (const auto &kb : j["keyboards"]) {
      std::string lay = kb.value("layout", "");
      if (kb.value("main", false) && !lay.empty()) {
        mainKb = &kb;
        break;
      }
      if (!multiKb && lay.find(',') != std::string::npos) {
        multiKb = &kb;
      }
    }
    const json *chosen = mainKb;
    if (!chosen || chosen->value("layout", "").find(',') == std::string::npos) {
      if (multiKb)
        chosen = multiKb;
    }
    if (!chosen) {
      for (const auto &kb : j["keyboards"]) {
        if (kb.value("main", false)) {
          chosen = &kb;
          break;
        }
      }
    }
    if (!chosen && !j["keyboards"].empty())
      chosen = &j["keyboards"][0];
    if (!chosen)
      return;

    mainKeyboardName_ = chosen->value("name", "");
    std::string layoutStr = chosen->value("layout", "");
    xkb_.layoutCodes.clear();
    size_t start = 0;
    while (start <= layoutStr.size()) {
      size_t comma = layoutStr.find(',', start);
      std::string code = (comma == std::string::npos)
                             ? layoutStr.substr(start)
                             : layoutStr.substr(start, comma - start);
      code = trimCopy(code);
      if (!code.empty())
        xkb_.layoutCodes.push_back(code);
      if (comma == std::string::npos)
        break;
      start = comma + 1;
    }
    xkb_.currentLayoutName = chosen->value("active_keymap", "");
    int activeIdx = chosen->value("active_layout_index", -1);
    if (activeIdx >= 0 &&
        static_cast<size_t>(activeIdx) < xkb_.layoutCodes.size()) {
      xkb_.currentLayoutCode = xkb_.layoutCodes[static_cast<size_t>(activeIdx)];
    } else {
      xkb_.currentLayoutCode.clear();
      lookupLayoutCode(xkb_.currentLayoutName);
    }
    if (xkb_.currentLayoutCode.empty() && !xkb_.layoutCodes.empty()) {
      xkb_.currentLayoutCode = xkb_.layoutCodes.front();
    }
  } catch (...) {
  }
}

void HyprlandService::lookupLayoutCode(const std::string &layoutName) {
  if (layoutName.empty())
    return;
  std::string lowerName = toLowerCopy(trimCopy(layoutName));
  for (const auto &c : xkb_.layoutCodes) {
    if (toLowerCopy(c) == lowerName) {
      xkb_.currentLayoutCode = c;
      return;
    }
  }

  std::ifstream f("/usr/share/X11/xkb/rules/base.lst");
  if (!f.is_open()) {
    xkb_.currentLayoutCode =
        xkb_.layoutCodes.empty()
            ? (lowerName.size() > 2 ? lowerName.substr(0, 2) : lowerName)
            : xkb_.layoutCodes.front();
    return;
  }
  std::string prefixMatch;
  std::string line;
  std::string section;
  while (std::getline(f, line)) {
    std::string t = trimCopy(line);
    if (t.empty())
      continue;
    if (t[0] == '!') {
      section = t;
      continue;
    }
    if (section != "! layout" && section != "! variant")
      continue;
    std::istringstream ss(t);
    if (section == "! layout") {
      std::string code, desc;
      ss >> code;
      std::getline(ss, desc);
      desc = trimCopy(desc);
      if (desc == layoutName) {
        xkb_.currentLayoutCode = code;
        return;
      }
      if (prefixMatch.empty()) {
        std::string lowerDesc = toLowerCopy(desc);
        size_t paren = lowerDesc.find(" (");
        std::string baseDesc =
            (paren != std::string::npos) ? lowerDesc.substr(0, paren) : lowerDesc;
        if (lowerDesc.rfind(lowerName, 0) == 0 ||
            lowerName.rfind(baseDesc, 0) == 0) {
          prefixMatch = code;
        }
      }
    } else {
      std::string variant, key, desc;
      ss >> variant >> key;
      std::getline(ss, desc);
      desc = trimCopy(desc);
      if (desc == layoutName) {
        xkb_.currentLayoutCode = key + variant;
        return;
      }
      if (prefixMatch.empty()) {
        std::string lowerDesc = toLowerCopy(desc);
        size_t paren = lowerDesc.find(" (");
        std::string baseDesc =
            (paren != std::string::npos) ? lowerDesc.substr(0, paren) : lowerDesc;
        if (lowerDesc.rfind(lowerName, 0) == 0 ||
            lowerName.rfind(baseDesc, 0) == 0) {
          prefixMatch = key + variant;
        }
      }
    }
  }
  if (!prefixMatch.empty()) {
    xkb_.currentLayoutCode = prefixMatch;
    return;
  }
  if (xkb_.currentLayoutCode.empty()) {
    if (!xkb_.layoutCodes.empty()) {
      xkb_.currentLayoutCode = xkb_.layoutCodes.front();
    } else {
      xkb_.currentLayoutCode =
          lowerName.size() > 2 ? lowerName.substr(0, 2) : lowerName;
    }
  }
}

const HyprMonitorInfo *
HyprlandService::findMonitor(const std::string &name) const {
  for (const auto &m : monitors_) {
    if (m.name == name)
      return &m;
  }
  return monitors_.empty() ? nullptr : &monitors_.front();
}

const HyprClientInfo *
HyprlandService::biggestWindowForWorkspace(int workspaceId) const {
  const HyprClientInfo *best = nullptr;
  long long bestArea = -1;
  for (const auto &c : clients_) {
    if (c.workspaceId != workspaceId)
      continue;
    long long area =
        static_cast<long long>(c.width) * static_cast<long long>(c.height);
    if (area > bestArea) {
      bestArea = area;
      best = &c;
    }
  }
  return best;
}

bool HyprlandService::workspaceOccupied(int workspaceId) const {
  for (const auto &ws : workspaces_) {
    if (ws.id == workspaceId)
      return true;
  }
  return false;
}

bool HyprlandService::monitorHasFullscreen(
    const std::string &monitorName) const {
  const auto *m = findMonitor(monitorName);
  if (!m)
    return false;
  for (const auto &c : clients_) {
    if (c.workspaceId == m->activeWorkspaceId && c.mapped && !c.hidden &&
        isTrueFullscreenMode(c.fullscreen))
      return true;
  }
  return false;
}

int HyprlandService::activeWorkspaceForMonitor(
    const std::string &monitorName) const {
  const auto *m = findMonitor(monitorName);
  return m ? m->activeWorkspaceId : 1;
}

std::string
HyprlandService::specialWorkspaceName(const std::string &monitorName) const {
  const auto *m = findMonitor(monitorName);
  return m ? m->specialWorkspaceName : "";
}

std::string HyprlandService::activeWorkspaceMonitor() const {
  for (const auto &c : clients_) {
    if (c.address == activeWindow_.address) {
      for (const auto &m : monitors_) {
        if (m.id == c.monitorId)
          return m.name;
      }
    }
  }
  return monitors_.empty() ? "" : monitors_.front().name;
}

void HyprlandService::setSnapshotState(
    std::vector<HyprMonitorInfo> monitors,
    std::vector<HyprWorkspaceInfo> workspaces,
    std::vector<HyprClientInfo> clients, HyprActiveWindow activeWin,
    HyprXkbState xkb) {
  monitors_ = std::move(monitors);
  workspaces_ = std::move(workspaces);
  clients_ = std::move(clients);
  activeWindow_ = std::move(activeWin);
  xkb_ = std::move(xkb);
}

} // namespace lbar
