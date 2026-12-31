#pragma once

#include "bar/BarPopups.hpp"
#include "bar/BarState.hpp"
#include "bar/BarWindowRender.hpp"

#include <logical-toolkit/SurfaceHost.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace lbar::bar {

class BarWindow {
public:
  BarWindow(ltk::wayland::AppLoop &wl, BarServices &svc, BarPopups &popups,
            ltk::wayland::OutputInfo *output);
  ~BarWindow();

  void create();
  void destroy();
  void applyConfig();
  void setTheme(const ltk::Theme &theme) { host_.setTheme(theme); }
  void requestRedraw();
  void tick(double nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  bool isSlideAnimating() const { return barSlide_.running(); }
  void onExternalHiddenChanged(bool hidden, double nowMs);
  static bool computeHiddenState(bool externalHidden, bool autoHideEnable,
                                 bool monitorFullscreen,
                                 bool hideWhenFullscreen, bool mustShow) {
    if (externalHidden)
      return true;
    bool shouldHide =
        autoHideEnable || (monitorFullscreen && hideWhenFullscreen);
    return shouldHide && !mustShow;
  }
  static ltk::wayland::Layer computeExternalLayer(
      ltk::wayland::Layer baseLayer, bool externalHidden, bool slideAnimating,
      bool &inOutElevated, uint32_t layerShellVersion = 2) {
    if (layerShellVersion < 2) {
      inOutElevated = false;
      return baseLayer;
    }
    if (externalHidden) {
      inOutElevated = true;
      return ltk::wayland::Layer::Overlay;
    }
    if (inOutElevated && !slideAnimating) {
      inOutElevated = false;
    }
    return inOutElevated ? ltk::wayland::Layer::Overlay : baseLayer;
  }

  const std::string &outputName() const { return outputName_; }
  wl_surface *wlSurface() const { return surface_.wlSurface(); }

  std::function<void()> onToggleSidebarLeft;
  std::function<void()> onToggleSidebarRight;
  std::function<void(double anchorCenterX)> onToggleMediaControls;

private:
  struct TrayItemAnim {
    TrayItemInfo lastSnapshot{};
    SpringValue presence{0.0};
    SpringValue x{0.0};
    double lastY = 0.0;
    bool xInit = false;
  };

  struct DisappearingTrayItem {
    TrayItemInfo item{};
    double x = 0.0;
    double y = 0.0;
    SpringValue presence{1.0};
  };

  struct WsIconAnim {
    std::string iconName;
    std::string prevIconName;
    SpringValue presence{0.0};
    SpringValue swapAnim{1.0};
    bool initialized = false;
  };

  void render(ltk::Painter &p, int w, int h);
  void handleMotion(double x, double y);
  void handleLeave();
  void handleButton(uint32_t button, bool pressed, double x, double y);
  void handleAxis(double dx, double dy);
  void updateInputMask(bool allowCommit = true);
  bool shouldHide() const;
  bool mustShow() const;
  bool isEffectivelyHidden() const;
  void updateExclusiveZone();
  void syncExternalLayer(bool allowCommit = true);
  BarPopupAnchor makePopupAnchor(const Rect &widgetRect) const;
  void cancelTrayDrag();
  void commitTrayOrder();
  void moveTrayItemToOverflow(const std::string &itemId);

  ltk::wayland::AppLoop &wl_;
  BarServices &svc_;
  BarPopups &popups_;
  ltk::wayland::OutputInfo *output_ = nullptr;
  std::string outputName_;
  ltk::wayland::LayerSurface surface_;
  ltk::SurfaceHost host_;
  ltk::wayland::CursorKind desiredCursor_ = ltk::wayland::CursorKind::Default;
  ltk::wayland::Layer baseLayer_ = ltk::wayland::Layer::Overlay;
  ltk::wayland::Layer currentLayer_ = ltk::wayland::Layer::Overlay;
  bool externalLayerElevated_ = false;

  BarLayoutMetrics layout_{};
  bool hovered_ = false;
  BarHitKind hoverKind_ = BarHitKind::None;
  int hoverIndex_ = -1;
  bool wsPressed_ = false;
  uint64_t hoverSinceMs_ = 0;
  bool tooltipShownForHover_ = false;

  // Tray drag-to-reorder & collapse state
  bool trayDragCandidate_ = false;
  bool trayDragging_ = false;
  std::string trayDragItemId_;
  std::string trayDragService_;
  double trayDragStartX_ = 0.0;
  double trayDragStartY_ = 0.0;
  double trayDragX_ = 0.0;
  double trayDragY_ = 0.0;
  bool trayDragOverOverflow_ = false;
  std::vector<std::string> trayPreviewOrder_;

  // Animations
  SpringValue leftAreaHover_{0.0};
  SpringValue rightAreaHover_{0.0};
  SpringValue leftBtnHover_{0.0};
  SpringValue rightBtnHover_{0.0};
  SpringValue leftBtnToggled_{0.0};
  SpringValue rightBtnToggled_{0.0};
  SpringValue wsIdx1_{0.0};
  SpringValue wsIdx2_{0.0};
  SpringValue barSlide_{0.0};
  SpringValue superNumAnim_{0.0};
  SpringValue specialBlurAnim_{0.0};
  SpringValue specialPillAnim_{0.0};
  SpringValue specialPillAlpha_{0.0};
  std::string lastSpecialWsName_;
  bool specialBlurInit_ = false;
  SpringValue trayChevronRot_{0.0};
  ui::HoverAnimSet utilAnims_;
  ui::HoverAnimSet itemAnims_;

  // Presence springs for right-side indicators
  bool presenceInit_ = false;
  SpringValue sinkMutedPresence_{0.0};
  SpringValue sourceMutedPresence_{0.0};
  SpringValue notifPresence_{0.0};
  SpringValue notifBadgePresence_{0.0};
  SpringValue bluetoothPresence_{0.0};
  SpringValue recordingPresence_{0.0};
  SpringValue trayOverflowPresence_{0.0};
  SpringValue trayDotPresence_{0.0};

  // Keyboard layout switch animation
  std::string lastLayoutCode_;
  std::string prevLayoutAbbr_;
  SpringValue layoutSwitchAnim_{1.0};
  int layoutSwitchDir_ = 1;
  SpringValue layoutWidthAnim_{-1.0};
  bool layoutWidthInit_ = false;
  std::string lastMeasuredLayoutAbbr_;
  std::string lastMeasuredLayoutFont_;
  double lastMeasuredLayoutSize_ = 0.0;
  double lastMeasuredLayoutW_ = 16.0;

  // Per-item tray & workspace icon animations
  bool trayAnimsInit_ = false;
  std::unordered_map<std::string, TrayItemAnim> trayItemAnims_;
  std::vector<DisappearingTrayItem> disappearingTray_;
  std::vector<WsIconAnim> wsIconAnims_;

  int lastActiveWsIdx_ = -1;
  int64_t lastClockBucket_ = -1;
  bool lastHidden_ = false;
  bool lastLeftOpen_ = false;
  bool lastRightOpen_ = false;
  uint64_t superHoldStartMs_ = 0;
  bool superNumberShown_ = false;
  double recPulsePhase_ = 0.0;
};

} // namespace lbar::bar
