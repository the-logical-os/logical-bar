#pragma once

#include "bar/BarState.hpp"
#include "core/Types.hpp"
#include "services/QuickToggleService.hpp"
#include "ui/BarPrimitives.hpp"

#include <logical-ui/LogicalUI.hpp>

#include <cairo/cairo.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace lbar::ui {
using lui::TextFieldController;
} // namespace lbar::ui

namespace lbar::sr {

enum class SrHitKind {
  None,
  Card,
  SysEdit,
  SysReload,
  SysSettings,
  SysPower,
  SliderBrightness,
  SliderVolume,
  SliderMic,
  ToggleTile,
  ToggleIcon,
  NotifClose,
  NotifGroupExpand,
  NotifGroupCard,
  NotifItemExpand,
  NotifAction,
  NotifCopy,
  NotifSettings,
  NotifDnd,
  NotifClear,
  BottomCollapse,
  BottomExpand,
  BottomRailTab,
  CalPrev,
  CalNext,
  CalReset,
  TodoTab,
  TodoToggleDone,
  TodoDelete,
  TodoFab,
  TodoModalCancel,
  TodoModalAdd,
  TodoModalInput,
  TimerTab,
  PomodoroToggle,
  PomodoroReset,
  StopwatchToggle,
  StopwatchSecondary,
  DialogScrim,
  DialogClose,
  DialogDetails,
  DialogRefresh,
  DialogWifiRow,
  DialogWifiConnect,
  DialogWifiForget,
  DialogWifiPassInput,
  DialogWifiPassEye,
  DialogBtRow,
  DialogBtConnect,
  DialogBtForget,
  DialogAudioDevice,
  DialogAudioStreamMute,
  DialogAudioStreamSlider,
  DialogNlEnable,
  DialogNlAuto,
  DialogNlTempSlider,
  DialogNlFlashShader,
  DialogNlFlashBright,
  DialogNlBrightSlider,
  DialogNlGammaSlider,
  DialogKdeModePhone,
  DialogKdeModePc,
  DialogKdePrev,
  DialogKdePlayPause,
  DialogKdeNext,
  DialogKdeRing,
  DialogKdePing,
  DialogKdeAction,
};

struct SrHitZone {
  SrHitKind kind = SrHitKind::None;
  Rect rect{};
  int index = -1;
  std::string strData;
  int animId = 0;
};

struct ToggleAnimState {
  SpringValue toggledColorT{0.0}; // effectsDefault (no overshoot on color/fill)
  SpringValue toggledShapeT{0.0}; // spatialFast (bouncy circle <-> rounded square)
  SpringValue bounceT{0.0};
  bool initialized = false;
};

struct TileLayoutAnim {
  SpringValue x{0.0};
  SpringValue y{0.0};
  SpringValue w{0.0};
  bool initialized = false;
};

struct CachedCairoSurface {
  cairo_surface_t *surface = nullptr;
  int pixW = 0;
  int pixH = 0;
  double scaleX = 1.0;
  double scaleY = 1.0;
  double logicalW = 0.0;
  double logicalH = 0.0;
  bool valid = false;

  CachedCairoSurface() = default;
  ~CachedCairoSurface() { reset(); }
  CachedCairoSurface(const CachedCairoSurface &) = delete;
  CachedCairoSurface &operator=(const CachedCairoSurface &) = delete;
  CachedCairoSurface(CachedCairoSurface &&o) noexcept
      : surface(o.surface), pixW(o.pixW), pixH(o.pixH), scaleX(o.scaleX),
        scaleY(o.scaleY), logicalW(o.logicalW), logicalH(o.logicalH),
        valid(o.valid) {
    o.surface = nullptr;
    o.pixW = o.pixH = 0;
    o.logicalW = o.logicalH = 0.0;
    o.valid = false;
  }
  CachedCairoSurface &operator=(CachedCairoSurface &&o) noexcept {
    if (this != &o) {
      reset();
      surface = o.surface;
      pixW = o.pixW;
      pixH = o.pixH;
      scaleX = o.scaleX;
      scaleY = o.scaleY;
      logicalW = o.logicalW;
      logicalH = o.logicalH;
      valid = o.valid;
      o.surface = nullptr;
      o.pixW = o.pixH = 0;
      o.logicalW = o.logicalH = 0.0;
      o.valid = false;
    }
    return *this;
  }

  void invalidate() { valid = false; }
  void reset() {
    if (surface) {
      cairo_surface_destroy(surface);
      surface = nullptr;
    }
    pixW = 0;
    pixH = 0;
    logicalW = 0.0;
    logicalH = 0.0;
    valid = false;
  }
};

struct SidebarRightViewState {
  bool editMode = false;
  int bottomTab = 0; // 0=Calendar, 1=To Do, 2=Timer
  bool bottomCollapsed = false;
  bool bottomExpanded = false;
  int calendarMonthShift = 0;
  int todoTab = 0; // 0=Unfinished, 1=Done
  bool showTodoAddDialog = false;
  ui::TextFieldController todoInput;
  int timerTab = 0; // 0=Pomodoro, 1=Stopwatch
  RightDialogKind activeDialog = RightDialogKind::None;
  RightDialogKind renderedDialog = RightDialogKind::None;
  bool kdeControlPc = false;

  double notifScrollY = 0.0;
  double notifMaxScroll = 0.0;
  double todoScrollY = 0.0;
  double todoMaxScroll = 0.0;
  double lapScrollY = 0.0;
  double lapMaxScroll = 0.0;
  double dialogScrollY = 0.0;
  double dialogMaxScroll = 0.0;
  std::string dialogExpandedKey;
  std::unordered_map<std::string, SpringValue> dialogRowExpandAnim;
  ui::TextFieldController wifiPassInput;
  bool wifiPassVisible = false;
  bool wifiPassFocused = false;
  bool wifiForcePasswordEntry = false;

  double slideOffsetX = 0.0;
  bool draggingSlider = false;
  SrHitKind draggedSliderKind = SrHitKind::None;
  int draggedSliderId = -1;
  double dragSliderValue = 0.0;

  // Snapshot / animated display parameters
  double bottomHeightFrac = 1.0;    // 0=collapsed(54), 1=default(350), 2=expanded
  double bottomHeightPx = -1.0;     // <0 means snap to target
  double centerOpacity = 1.0;
  double railIndicatorIdx = -1.0;   // 0..2 animated (<0 = snap to bottomTab)
  double bottomTabFade = 1.0;       // 0..1
  double bottomTabSlideY = 0.0;     // px offset
  double todoTabIdx1 = -1.0;
  double todoTabIdx2 = -1.0;
  double timerTabIdx1 = -1.0;
  double timerTabIdx2 = -1.0;
  double editModeFrac = 0.0;        // 0..1 animated
  double dialogFrac = 0.0;          // 0..1 scrim + container transform
  double todoModalFrac = 0.0;       // 0..1 scrim + scale
  bool useLiveAnims = false;        // true when driven by SidebarRight::open()

  // Temporary dialog animation timing stats (ms)
  double dlgBackdropMs = 0.0;
  double dlgShadowMs = 0.0;
  double dlgPushGroupMs = 0.0;
  double dlgContentMs = 0.0;
  double dlgPopPaintMs = 0.0;

  // Cached surfaces for smooth dialog open/close animations
  bool dialogAnimRunning = false;
  CachedCairoSurface backdropCache;
  uint64_t backdropCacheKey = 0;
  std::vector<SrHitZone> backdropHits;
  CachedCairoSurface dialogContentCache;
  uint64_t dialogContentCacheKey = 0;
  std::vector<SrHitZone> dialogContentHits;
  void releaseRenderCaches() {
    backdropCache.reset();
    backdropCacheKey = 0;
    backdropHits.clear();
    dialogContentCache.reset();
    dialogContentCacheKey = 0;
    dialogContentHits.clear();
  }

  // Tile -> Dialog container transform origin state
  Rect dialogOriginRect{};
  double dialogOriginRadius = 24.0;
  Color dialogOriginColor{};
  std::string dialogOriginType;
  std::string dialogOriginIcon;
  std::string dialogOriginTitle;
  std::unordered_map<std::string, Rect> lastTileRects;
  std::unordered_map<std::string, double> lastTileRadii;
  std::unordered_map<std::string, Color> lastTileColors;

  // Edit-mode drag-and-drop & per-tile position springs
  std::unordered_map<std::string, TileLayoutAnim> tilePosAnims;
  bool editDragging = false;
  std::string editDragType;
  int editDragSize = 1;
  bool editDragFromUnused = false;
  bool editDragOverUnused = false;
  int editDragInsertIdx = -1;
  double editDragX = 0.0;
  double editDragY = 0.0;
  double editDragGrabX = 0.0;
  double editDragGrabY = 0.0;
  std::vector<QuickToggleEntry> editPreviewToggles;
  Rect androidPanelRect{};
  double androidDividerY = 0.0;
  std::vector<std::pair<int, Rect>> activeSlotRects;

  // Notification groups, actions, swipe-dismiss & footer button animations
  std::unordered_map<std::string, bool> notifGroupExpanded;
  std::unordered_map<std::string, SpringValue> notifGroupExpandAnim;
  std::unordered_map<int, bool> notifItemExpanded;
  std::unordered_map<int, SpringValue> notifItemExpandAnim;
  std::unordered_map<std::string, SpringValue> notifGroupSwipeX;
  std::unordered_map<int, SpringValue> notifItemDismissX;
  std::unordered_map<int, uint64_t> notifCopiedUntilMs;
  std::string notifSwipingGroup;
  double notifSwipeOffsetX = 0.0;
  double dndToggledFrac = -1.0; // <0 snaps to silent()
  double dndBounceFrac = 0.0;
  double dndWobbleRad = 0.0;
  double clearBounceFrac = 0.0;
  double clearSweepFrac = 0.0;
  double emptyPlaceholderFrac = -1.0; // <0 snaps to list().empty()
  double clearCascadeProgress = 0.0;  // 0=normal, 0..1=sliding out

  ui::HoverAnimSet hoverAnims;
  std::unordered_map<std::string, ToggleAnimState> toggleAnims;

  // Hit rects saved for drag tracking / scrolling
  Rect notifListRect{};
  Rect todoListRect{};
  Rect lapListRect{};
  Rect dialogListRect{};
  Rect bottomCardRect{};
  Rect widgetsAreaRect{};
  std::vector<SrHitZone> hits;
};

void renderSidebarRight(cairo_t *cr, const BarServices &svc, int winW, int winH,
                        SidebarRightViewState &vs, uint64_t nowMs = 0);

SrHitZone hitTestSidebarRight(const SidebarRightViewState &vs, double x,
                              double y);

} // namespace lbar::sr
