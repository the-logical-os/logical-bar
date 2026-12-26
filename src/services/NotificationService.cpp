#include "services/NotificationService.hpp"
#include "core/Types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sys/inotify.h>
#include <unistd.h>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace lbar {

NotificationService::NotificationService() {
  std::string qsDir = cacheDir() + "/quickshell/notifications";
  if (fs::exists(cacheDir() + "/quickshell")) {
    dirPath_ = qsDir;
  } else {
    dirPath_ = cacheDir() + "/notifications";
  }
  filePath_ = dirPath_ + "/notifications.json";
  clearedFilePath_ = dirPath_ + "/notifications.cleared.json";
  loadClearedState();
}

std::string NotificationService::entryKey(const NotificationEntry &n) {
  std::string key;
  key.reserve(64 + n.appName.size() + n.summary.size() + n.body.size());
  key += std::to_string(n.id);
  key.push_back('\x1f');
  key += std::to_string(n.timeMs);
  key.push_back('\x1f');
  key += n.appName;
  key.push_back('\x1f');
  key += n.summary;
  key.push_back('\x1f');
  key += n.body;
  return key;
}

void NotificationService::loadClearedState() {
  dismissedKeys_.clear();
  dismissedOrder_.clear();
  std::ifstream f(clearedFilePath_);
  if (!f.is_open())
    return;
  try {
    json j = json::parse(f);
    if (!j.is_object())
      return;
    if (j.contains("dismissed") && j["dismissed"].is_array()) {
      for (const auto &el : j["dismissed"]) {
        if (!el.is_string())
          continue;
        std::string key = el.get<std::string>();
        if (dismissedKeys_.insert(key).second) {
          dismissedOrder_.push_back(std::move(key));
        }
      }
      while (dismissedOrder_.size() > kMaxDismissedKeys) {
        dismissedKeys_.erase(dismissedOrder_.front());
        dismissedOrder_.erase(dismissedOrder_.begin());
      }
    }
  } catch (...) {
  }
}

void NotificationService::saveClearedState() const {
  std::error_code ec;
  fs::create_directories(dirPath_, ec);
  json j = {{"dismissed", dismissedOrder_}};
  std::string tmp = clearedFilePath_ + ".lbar.tmp";
  {
    std::ofstream out(tmp);
    if (!out.is_open())
      return;
    out << j.dump() << "\n";
    out.flush();
    if (!out.good()) {
      out.close();
      fs::remove(tmp, ec);
      return;
    }
  }
  fs::rename(tmp, clearedFilePath_, ec);
}

bool NotificationService::recordDismissed(const NotificationEntry &n) {
  std::string key = entryKey(n);
  if (!dismissedKeys_.insert(key).second)
    return false;
  dismissedOrder_.push_back(std::move(key));
  while (dismissedOrder_.size() > kMaxDismissedKeys) {
    dismissedKeys_.erase(dismissedOrder_.front());
    dismissedOrder_.erase(dismissedOrder_.begin());
  }
  return true;
}

NotificationService::~NotificationService() {
  if (inotifyFd_ >= 0) {
    close(inotifyFd_);
    inotifyFd_ = -1;
  }
}

void NotificationService::init() {
  reload();
  if (inotifyFd_ >= 0) {
    close(inotifyFd_);
    inotifyFd_ = -1;
    wd_ = -1;
  }
  inotifyFd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (inotifyFd_ >= 0) {
    std::error_code ec;
    fs::create_directories(dirPath_, ec);
    wd_ = inotify_add_watch(inotifyFd_, dirPath_.c_str(),
                            IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
  }
}

void NotificationService::processInotifyEvents() {
  if (inotifyFd_ < 0)
    return;
  alignas(struct inotify_event) char buf[2048];
  bool changed = false;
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
      if (ev->wd == wd_ && ev->len > 0 &&
          std::string_view(ev->name, strnlen(ev->name, ev->len)) ==
              "notifications.json") {
        changed = true;
      }
      off += step;
    }
  }
  if (changed && steadyNowMs() >= suppressReloadUntilMs_) {
    size_t prevCount = list_.size();
    reload();
    if (!silent_ && list_.size() > prevCount) {
      unread_ += static_cast<int>(list_.size() - prevCount);
    }
    if (onChanged)
      onChanged();
  }
}

void NotificationService::reload() {
  std::ifstream f(filePath_);
  if (!f.is_open()) {
    list_.clear();
    return;
  }
  try {
    json j = json::parse(f);
    if (!j.is_array())
      return;
    list_.clear();
    size_t skippedDismissed = 0;
    for (const auto &el : j) {
      if (!el.is_object())
        continue;
      NotificationEntry n;
      n.id = el.value("notificationId", 0);
      n.appName = el.value("appName", "");
      n.appIcon = el.value("appIcon", "");
      n.summary = el.value("summary", "");
      n.body = el.value("body", "");
      n.image = el.value("image", "");
      n.urgency = el.value("urgency", "Normal");
      n.timeMs = static_cast<int64_t>(el.value("time", 0.0));
      if (el.contains("actions") && el["actions"].is_array()) {
        for (const auto &a : el["actions"]) {
          if (a.is_object()) {
            n.actions.push_back(
                {a.value("identifier", ""), a.value("text", "")});
          }
        }
      }
      if (dismissedKeys_.count(entryKey(n)) > 0) {
        ++skippedDismissed;
        continue;
      }
      list_.push_back(std::move(n));
    }
    if (skippedDismissed > 0) {
      writeFile();
    }
  } catch (...) {
  }
}

void NotificationService::writeFile() {
  std::error_code ec;
  fs::create_directories(dirPath_, ec);
  json j = json::array();
  for (const auto &n : list_) {
    json acts = json::array();
    for (const auto &a : n.actions) {
      acts.push_back({{"identifier", a.identifier}, {"text", a.text}});
    }
    j.push_back({
        {"notificationId", n.id},
        {"actions", std::move(acts)},
        {"appIcon", n.appIcon},
        {"appName", n.appName},
        {"body", n.body},
        {"image", n.image},
        {"summary", n.summary},
        {"time", static_cast<double>(n.timeMs)},
        {"urgency", n.urgency},
    });
  }
  std::string tmp = filePath_ + ".lbar.tmp";
  suppressReloadUntilMs_ = steadyNowMs() + 250;
  {
    std::ofstream out(tmp);
    if (!out.is_open())
      return;
    out << j.dump(2) << "\n";
    out.flush();
    if (!out.good()) {
      out.close();
      fs::remove(tmp, ec);
      return;
    }
  }
  fs::rename(tmp, filePath_, ec);
}

void NotificationService::save() {
  writeFile();
  if (onChanged)
    onChanged();
}

std::vector<NotificationGroupData> NotificationService::groupsByApp() const {
  std::map<std::string, NotificationGroupData> map;
  for (const auto &n : list_) {
    std::string key = n.appName.empty() ? "System" : n.appName;
    auto &g = map[key];
    g.appName = key;
    if (g.appIcon.empty())
      g.appIcon = n.appIcon;
    g.latestTimeMs = std::max(g.latestTimeMs, n.timeMs);
    g.items.push_back(&n);
  }
  std::vector<NotificationGroupData> out;
  for (auto &[k, g] : map) {
    out.push_back(std::move(g));
  }
  std::sort(out.begin(), out.end(),
            [](const NotificationGroupData &a, const NotificationGroupData &b) {
              return a.latestTimeMs > b.latestTimeMs;
            });
  return out;
}

void NotificationService::setSilent(bool s) {
  silent_ = s;
  if (onChanged)
    onChanged();
}

void NotificationService::markAllRead() {
  unread_ = 0;
  if (onChanged)
    onChanged();
}

void NotificationService::discard(int id) {
  bool anyRecorded = false;
  for (const auto &n : list_) {
    if (n.id == id && recordDismissed(n))
      anyRecorded = true;
  }
  list_.erase(std::remove_if(list_.begin(), list_.end(),
                             [id](const NotificationEntry &n) {
                               return n.id == id;
                             }),
              list_.end());
  if (anyRecorded)
    saveClearedState();
  save();
}

void NotificationService::discardAll() {
  bool anyRecorded = false;
  for (const auto &n : list_) {
    if (recordDismissed(n))
      anyRecorded = true;
  }
  list_.clear();
  unread_ = 0;
  if (anyRecorded)
    saveClearedState();
  save();
}

void NotificationService::invokeAction(int id, const std::string &) {
  discard(id);
}

void NotificationService::setSnapshotState(std::vector<NotificationEntry> list,
                                           int unread, bool silent) {
  list_ = std::move(list);
  unread_ = unread;
  silent_ = silent;
}

} // namespace lbar
