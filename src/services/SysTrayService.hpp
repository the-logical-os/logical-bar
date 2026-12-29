#pragma once

#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }

#include <cairo/cairo.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct sd_bus;
struct sd_bus_slot;

namespace lbar {

struct TrayMenuEntry {
  int32_t id = 0;
  std::string label;
  std::string iconName;
  bool enabled = true;
  bool visible = true;
  bool isSeparator = false;
  bool hasSubmenu = false;
  std::string toggleType; // "", "checkmark", "radio"
  int toggleState = -1;   // 0=unchecked, 1=checked, -1=indeterminate
  std::vector<TrayMenuEntry> children;
};

struct TrayItemInfo {
  std::string service; // bus name or full service+path key
  std::string busName;
  std::string objectPath = "/StatusNotifierItem";
  std::string interfaceName = "org.kde.StatusNotifierItem";
  std::string id;
  std::string title;
  std::string status = "Active"; // Active, Passive, NeedsAttention
  std::string iconName;
  std::string iconThemePath;
  std::string tooltipTitle;
  std::string tooltipDesc;
  std::string menuPath;
  bool hasMenu = false;
  bool itemIsMenu = false;
  cairo_surface_t *pixmap = nullptr; // owned by SysTrayService
  uint64_t pixmapGen = 0;
  // Optional fallback tint color used in synthetic snapshot fixtures
  bool useSymbolFallback = false;
  std::string fallbackSymbol;
};

class SysTrayService {
public:
  explicit SysTrayService(ProcessRunner &runner);
  ~SysTrayService();

  void init();
  void refresh(bool force = false);
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  int busFd() const;
  void processBusEvents();
  bool isHostingWatcher() const { return hostingWatcher_; }

  const std::vector<TrayItemInfo> &items() const { return items_; }
  const TrayItemInfo *findByService(const std::string &service) const;
  std::vector<const TrayItemInfo *>
  pinnedItems(const std::vector<std::string> &userList, bool invertPins,
              bool filterPassive,
              const std::vector<std::string> &order = {}) const;
  std::vector<const TrayItemInfo *>
  unpinnedItems(const std::vector<std::string> &userList, bool invertPins,
                bool filterPassive,
                const std::vector<std::string> &order = {}) const;

  static std::string tooltipFor(const TrayItemInfo &item, bool showItemId);
  static void disambiguateItemIds(
      std::vector<TrayItemInfo> &items,
      const std::vector<std::string> &procTags = {});

  void activateItem(const TrayItemInfo &item, int x, int y);
  void secondaryActivateItem(const TrayItemInfo &item, int x, int y);
  std::vector<TrayMenuEntry> fetchMenu(const TrayItemInfo &item,
                                       int32_t parentId = 0);
  void fetchMenuAsync(const TrayItemInfo &item,
                      std::function<void(std::vector<TrayMenuEntry>)> cb);
  void fetchSubMenuAsync(const TrayItemInfo &item, int32_t parentId,
                         std::function<void(std::vector<TrayMenuEntry>)> cb);
  void triggerMenuEntry(const TrayItemInfo &item, int32_t entryId);

  void setSnapshotItems(std::vector<TrayItemInfo> items);
  void clearPixmaps();

  std::function<void()> onChanged;

private:
  friend struct SysTrayBusCallbacks;

  struct WatchedItem {
    std::string service;
    std::string busName;
    std::string owner;
  };

  void setupBusMatches();
  void tryClaimWatcher();
  void registerHostOnExternalWatcher();
  void scheduleRefresh(bool force, uint64_t delayMs = 80);
  void handleRegisterItem(const std::string &rawService,
                          const std::string &sender);
  void handleRegisterHost(const std::string &hostName);
  void handleNameOwnerChanged(const std::string &name,
                              const std::string &oldOwner,
                              const std::string &newOwner);
  void emitWatcherSignal(const char *member, const char *arg);
  void teardownBus();

  ProcessRunner &runner_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  sd_bus *bus_ = nullptr;
  sd_bus_slot *vtableSlot_ = nullptr;
  std::vector<sd_bus_slot *> matchSlots_;
  bool hostingWatcher_ = false;
  bool needsSeedScan_ = false;
  std::string hostBusName_;
  std::vector<WatchedItem> watchedItems_;
  std::vector<std::string> watchedHosts_;

  bool inFlight_ = false;
  bool refreshPending_ = false;
  bool forceRefresh_ = false;
  bool debouncedRefreshPending_ = false;
  bool debouncedRefreshForce_ = false;
  uint64_t debouncedRefreshAtMs_ = 0;
  uint64_t nextPixmapGen_ = 1;
  std::vector<std::string> lastServices_;
  std::vector<TrayItemInfo> items_;
  uint64_t nextPollMs_ = 0;
};

} // namespace lbar
