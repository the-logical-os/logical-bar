#include "services/GameModeService.hpp"
#include "services/HyprlandService.hpp"

#include <nlohmann/json.hpp>
#include <systemd/sd-bus.h>

#include <csignal>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#include <iterator>
#include <map>

namespace lbar {

namespace {
constexpr const char *kName = "com.feralinteractive.GameMode";
constexpr const char *kPath = "/com/feralinteractive/GameMode";

struct Opt {
  const char *name; // hyprctl option path
  const char *value; // Lua literal applied in Game Mode
};
constexpr Opt kOpts[] = {
    {"animations:enabled", "false"},      {"decoration:shadow:enabled", "false"},
    {"decoration:blur:enabled", "false"}, {"decoration:rounding", "0"},
    {"general:gaps_in", "0"},             {"general:gaps_out", "0"},
    {"general:border_size", "1"},         {"render:direct_scanout", "1"},
    {"general:allow_tearing", "true"},    {"misc:vfr", "true"},
};

// Parses `j/getoption` JSON (bool / int / custom) into a Lua literal.
bool parseOption(const std::string &rawJson, std::string &out) {
  try {
    auto j = nlohmann::json::parse(rawJson);
    if (!j.is_object())
      return false;
    if (j.contains("bool") && j["bool"].is_boolean()) {
      out = j["bool"].get<bool>() ? "true" : "false";
      return true;
    }
    if (j.contains("custom") && j["custom"].is_string()) {
      std::string v = j["custom"].get<std::string>();
      bool numeric = !v.empty() &&
                     v.find_first_not_of("-0123456789") == std::string::npos;
      out = numeric ? v : "\"" + HyprlandService::escapeLuaString(v) + "\"";
      return true;
    }
    if (j.contains("int") && j["int"].is_number_integer()) {
      out = std::to_string(j["int"].get<int64_t>());
      return true;
    }
  } catch (...) {
  }
  return false;
}

// Builds `hl.config({ a = { b = { c = v } } })` from "a:b:c" -> literal pairs.
struct Node {
  std::string value;
  std::map<std::string, Node> kids;
};
void emit(const Node &n, std::string &out) {
  out += "{ ";
  for (const auto &[k, c] : n.kids) {
    out += k + " = ";
    if (c.kids.empty())
      out += c.value;
    else
      emit(c, out);
    out += ", ";
  }
  out += "}";
}
std::string buildLua(const std::vector<std::pair<std::string, std::string>> &kv) {
  Node root;
  for (const auto &[path, val] : kv) {
    Node *n = &root;
    size_t start = 0;
    while (true) {
      size_t c = path.find(':', start);
      n = &n->kids[path.substr(start, c == std::string::npos ? c : c - start)];
      if (c == std::string::npos)
        break;
      start = c + 1;
    }
    n->value = val;
  }
  std::string out = "hl.config(";
  emit(root, out);
  return out + ")";
}

} // namespace

GameModeService::~GameModeService() { shutdown(); }

bool GameModeService::evalLua(const std::string &lua) const {
  if (!hypr_)
    return false;
  std::string r = hypr_->sendCommand("r/eval " + lua);
  while (!r.empty() && (r.back() == '\n' || r.back() == '\r' || r.back() == ' '))
    r.pop_back();
  if (r != "ok") {
    std::fprintf(stderr, "logical-bar: gamemode: hyprctl eval failed: %s\n",
                 r.c_str());
    return false;
  }
  return true;
}

void GameModeService::init(HyprlandService *hypr) {
  hypr_ = hypr;
  if (bus_ || sd_bus_open_user(&bus_) < 0) {
    return;
  }
  auto cb = [](sd_bus_message *, void *u, sd_bus_error *) -> int {
    static_cast<GameModeService *>(u)->recountClients();
    return 0;
  };
  sd_bus_add_match_async(
      bus_, &slots_[0],
      "type='signal',interface='com.feralinteractive.GameMode',"
      "member='GameRegistered'",
      cb, nullptr, this);
  sd_bus_add_match_async(
      bus_, &slots_[1],
      "type='signal',interface='com.feralinteractive.GameMode',"
      "member='GameUnregistered'",
      cb, nullptr, this);
  sd_bus_add_match_async(
      bus_, &slots_[2],
      "type='signal',sender='org.freedesktop.DBus',"
      "interface='org.freedesktop.DBus',member='NameOwnerChanged',"
      "arg0='com.feralinteractive.GameMode'",
      cb, nullptr, this);
  sd_bus_flush(bus_);
  recountClients();
}

int GameModeService::busFd() const { return bus_ ? sd_bus_get_fd(bus_) : -1; }

void GameModeService::processBusEvents() {
  if (!bus_)
    return;
  while (sd_bus_process(bus_, nullptr) > 0) {
  }
}

void GameModeService::recountClients() {
  int n = 0;
  // Only query if gamemoded is running (avoid D-Bus auto-activation).
  sd_bus_creds *creds = nullptr;
  if (sd_bus_get_name_creds(bus_, kName, 0, &creds) >= 0) {
    sd_bus_creds_unref(creds);
    sd_bus_error err = SD_BUS_ERROR_NULL;
    if (sd_bus_get_property_trivial(bus_, kName, kPath, kName, "ClientCount",
                                    &err, 'i', &n) < 0)
      n = 0;
    sd_bus_error_free(&err);
  }
  setAuto(n > 0);
}

void GameModeService::setManual(bool v) {
  manual_ = v;
  // Manual OFF while gamemoded is active: override until its clients drop to 0.
  autoSuppressed_ = !v && auto_;
  update();
}

void GameModeService::setAuto(bool v) {
  auto_ = v;
  if (!v)
    autoSuppressed_ = false;
  update();
}

void GameModeService::update() {
  bool a = active();
  if (a == applied_)
    return;
  applied_ = a;
  if (a)
    applyHypr();
  else
    restoreHypr();
  if (onChanged)
    onChanged(a);
}

void GameModeService::applyHypr() {
  saved_.clear();
  if (hypr_) {
    std::vector<std::pair<std::string, std::string>> kv;
    for (const auto &o : kOpts) {
      std::string v;
      if (parseOption(hypr_->sendCommand(std::string("j/getoption ") + o.name),
                      v))
        saved_.emplace_back(o.name, v);
      kv.emplace_back(o.name, o.value);
    }
    evalLua(buildLua(kv));
  }
  freezeProcs();
}

void GameModeService::restoreHypr() {
  thawProcs();
  // Fallback when originals could not be read: reload the config.
  if (hypr_ && (saved_.size() != std::size(kOpts) || !evalLua(buildLua(saved_))))
    hypr_->reloadHyprland();
  saved_.clear();
}

// Optional background freeze. Names: $LOGICAL_GAMEMODE_FREEZE (comma list),
// default "cava". Only exact `comm` matches of this user's processes; core
// processes are never touched. Exact PIDs (+start time) are thawed later.
static bool readStat(int pid, std::string &comm, std::string &start) {
  std::ifstream f("/proc/" + std::to_string(pid) + "/stat");
  std::string line;
  if (!std::getline(f, line))
    return false;
  size_t a = line.find('('), b = line.rfind(')');
  if (a == std::string::npos || b == std::string::npos)
    return false;
  comm = line.substr(a + 1, b - a - 1);
  std::istringstream rest(line.substr(b + 2)); // starts at field 3
  std::string tok;
  for (int i = 3; i <= 22 && (rest >> tok); ++i)
    if (i == 22)
      start = tok;
  return !start.empty();
}

void GameModeService::freezeProcs() {
  std::set<std::string> names;
  const char *env = std::getenv("LOGICAL_GAMEMODE_FREEZE");
  std::istringstream ss(env ? env : "cava");
  for (std::string n; std::getline(ss, n, ',');)
    if (!n.empty())
      names.insert(n);
  static const std::set<std::string> protectedNames = {
      "Hyprland", "logical-bar", "systemd", "dbus-daemon", "gamemoded",
      "pipewire", "wireplumber", "Xwayland", "init"};
  DIR *d = opendir("/proc");
  if (!d)
    return;
  while (dirent *e = readdir(d)) {
    int pid = std::atoi(e->d_name);
    if (pid <= 1 || pid == getpid())
      continue;
    struct stat st;
    if (stat(("/proc/" + std::string(e->d_name)).c_str(), &st) != 0 ||
        st.st_uid != getuid())
      continue;
    std::string comm, start;
    if (!readStat(pid, comm, start) || !names.count(comm) ||
        protectedNames.count(comm))
      continue;
    if (kill(pid, SIGSTOP) == 0)
      frozen_.emplace_back(pid, start);
  }
  closedir(d);
}

void GameModeService::thawProcs() {
  for (const auto &[pid, start] : frozen_) {
    std::string comm, s;
    // Only resume the same process (guards against PID reuse).
    if (readStat(pid, comm, s) && s == start)
      kill(pid, SIGCONT);
  }
  frozen_.clear();
}

void GameModeService::shutdown() {
  if (applied_) {
    applied_ = false;
    restoreHypr();
  }
  for (auto &s : slots_) {
    if (s) {
      sd_bus_slot_unref(s);
      s = nullptr;
    }
  }
  if (bus_) {
    sd_bus_flush_close_unref(bus_);
    bus_ = nullptr;
  }
}

} // namespace lbar
