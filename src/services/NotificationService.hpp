#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace lbar {

struct NotificationAction {
  std::string identifier;
  std::string text;
};

struct NotificationEntry {
  int id = 0;
  std::string appName;
  std::string appIcon;
  std::string summary;
  std::string body;
  std::string urgency = "Normal"; // Low, Normal, Critical
  int64_t timeMs = 0;
  std::vector<NotificationAction> actions;
  std::string image;
};

struct NotificationGroupData {
  std::string appName;
  std::string appIcon;
  int64_t latestTimeMs = 0;
  std::vector<const NotificationEntry *> items;
};

class NotificationService {
public:
  NotificationService();
  ~NotificationService();

  void init();
  void reload();
  void save();
  int inotifyFd() const { return inotifyFd_; }
  void processInotifyEvents();

  const std::vector<NotificationEntry> &list() const { return list_; }
  std::vector<NotificationGroupData> groupsByApp() const;

  bool silent() const { return silent_; }
  void setSilent(bool s);
  int unread() const { return unread_; }
  void markAllRead();
  void discard(int id);
  void discardAll();
  void invokeAction(int id, const std::string &identifier);

  void setSnapshotState(std::vector<NotificationEntry> list, int unread,
                        bool silent);

  std::function<void()> onChanged;

private:
  static constexpr size_t kMaxDismissedKeys = 512;
  static std::string entryKey(const NotificationEntry &n);
  void loadClearedState();
  void saveClearedState() const;
  bool recordDismissed(const NotificationEntry &n);
  void writeFile();

  std::string dirPath_;
  std::string filePath_;
  std::string clearedFilePath_;
  std::vector<NotificationEntry> list_;
  std::unordered_set<std::string> dismissedKeys_;
  std::vector<std::string> dismissedOrder_;
  bool silent_ = false;
  int unread_ = 0;
  int inotifyFd_ = -1;
  int wd_ = -1;
  uint64_t suppressReloadUntilMs_ = 0;
};

} // namespace lbar
