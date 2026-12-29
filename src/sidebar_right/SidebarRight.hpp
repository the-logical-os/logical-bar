#pragma once

#include "bar/BarState.hpp"
#include "sidebar_right/SidebarRightRender.hpp"

#include <logical-toolkit/SurfaceHost.hpp>

#include <cstdint>
#include <functional>

namespace lbar::sr {

class SidebarRight {
public:
  SidebarRight(ltk::wayland::AppLoop &wl, BarServices &svc);
  ~SidebarRight();

  void setOutput(ltk::wayland::OutputInfo *out) {
    if (output_ == out)
      return;
    output_ = out;
    if (open_ && surface_.isCreated())
      close();
  }
  void setTheme(const ltk::Theme &theme) { host_.setTheme(theme); }
  void open();
  void close();
  void toggle();
  void applyConfig();
  bool isOpen() const { return open_; }

  void tick(double nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void requestRedraw();
  void launchLogicalSettings(const std::string &appId = "logical-bar");
  void simulatePointerButton(uint32_t btn, bool pressed, double x, double y) {
    handleButton(btn, pressed, x, y);
  }
  void simulatePointerMotion(double x, double y) { handleMotion(x, y); }
  void simulatePointerAxis(double dx, double dy) { handleAxis(dx, dy); }

  SidebarRightViewState &viewState() { return vs_; }
  std::function<void()> onStateChanged;
  std::function<void()> onOpenSession;

private:
  void render(ltk::Painter &p, int w, int h);
  void handleMotion(double x, double y);
  void handleLeave();
  void handleButton(uint32_t btn, bool pressed, double x, double y);
  void handleAxis(double dx, double dy);
  void handleKey(uint32_t keysym, uint32_t mods, const std::string &utf8);
  void updateDraggedSlider(double x);
  void openDialog(RightDialogKind kind, const std::string &originType = "");
  void closeDialog();
  void switchBottomTab(int nextTab);
  void switchTodoTab(int nextTab);
  void switchTimerTab(int nextTab);
  void editToggleClick(const SrHitZone &hit, bool isRightClick);
  void editToggleScroll(const SrHitZone &hit, int delta);
  void updateEditDragPreview(double x, double y);
  void commitEditDrag();
  void cancelEditDrag();
  void toggleNotifGroup(const std::string &appName);
  void toggleNotifItem(int id);
  void startDismissNotif(int id, bool left = false);
  void startDismissGroup(const std::string &appName, bool left = false);
  void startClearAllNotifications();
  void flushPendingNotifDismissals();

  ltk::wayland::AppLoop &wl_;
  BarServices &svc_;
  ltk::wayland::OutputInfo *output_ = nullptr;
  ltk::wayland::LayerSurface surface_;
  ltk::SurfaceHost host_;
  ltk::wayland::CursorKind desiredCursor_ = ltk::wayland::CursorKind::Default;
  bool pointerInside_ = false;
  SidebarRightViewState vs_{};

  // Interactive springs & tweens
  SpringValue bottomHeightAnim_{350.0};
  SpringValue centerOpacityAnim_{1.0};
  SpringValue railIndicatorAnim_{0.0};
  SpringValue bottomTabFadeAnim_{1.0};
  SpringValue bottomTabSlideAnim_{0.0};
  SpringValue todoTabIdx1_{0.0};
  SpringValue todoTabIdx2_{0.0};
  SpringValue timerTabIdx1_{0.0};
  SpringValue timerTabIdx2_{0.0};
  SpringValue editModeAnim_{0.0};
  SpringValue dialogAnim_{0.0};
  SpringValue todoModalAnim_{0.0};
  SpringValue notifScrollAnim_{0.0};
  SpringValue todoScrollAnim_{0.0};
  SpringValue lapScrollAnim_{0.0};
  SpringValue dialogScrollAnim_{0.0};
  SpringValue dndToggledAnim_{0.0};
  SpringValue dndBounceAnim_{0.0};
  SpringValue dndWobbleAnim_{0.0};
  SpringValue clearBounceAnim_{0.0};
  SpringValue clearSweepAnim_{0.0};
  SpringValue emptyPlaceholderAnim_{0.0};
  SpringValue clearCascadeAnim_{0.0};
  bool clearingAll_ = false;
  std::vector<int> pendingDismissIds_;
  std::vector<std::string> pendingDismissGroups_;
  bool bottomHeightInit_ = false;

  // Temporary dialog animation timing logs
  int dlgLogFramesLeft_ = 0;
  double dlgLastFrameMs_ = 0.0;
  const char *dlgDirtyReason_ = "none";

  // Edit-mode drag candidate (becomes active after >= 6px move)
  bool editDragCandidate_ = false;
  double editDragStartX_ = 0.0;
  double editDragStartY_ = 0.0;
  int editDragOrigIdx_ = -1;
  SrHitZone editDragHit_{};

  // Notification swipe candidate
  bool notifSwipeCandidate_ = false;
  double notifSwipeStartX_ = 0.0;
  double notifSwipeStartY_ = 0.0;
  std::string notifSwipeApp_;

  bool open_ = false;
  bool lastWifiCaretVisible_ = false;
  bool nightLightSavePending_ = false;
  double nightLightSaveAtMs_ = 0.0;
  double lastTickMs_ = 0.0;
  double pointerX_ = 0.0;
  double pointerY_ = 0.0;
};

} // namespace lbar::sr
