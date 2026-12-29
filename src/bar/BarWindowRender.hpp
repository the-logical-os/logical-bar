#pragma once

#include "bar/BarState.hpp"
#include "ui/BarPrimitives.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace lbar::bar {

enum class BarZone { Left, CenterLeft, Center, CenterRight, Right };

struct BarWidgetPlacement {
  std::string id;
  BarZone zone = BarZone::Left;
  Rect rect{};
};

const std::vector<std::string> &knownBarWidgetIds();
bool isKnownBarWidgetId(const std::string &id);

enum class BarHitKind {
  None,
  LeftArea,
  LeftSidebarBtn,
  ActiveWindow,
  Resources,
  Media,
  Workspaces,
  Clock,
  UtilScreenSnip,
  UtilColorPicker,
  UtilKeyboard,
  UtilMic,
  UtilDarkMode,
  UtilPowerProfile,
  Battery,
  Weather,
  TrayArea,
  TrayOverflow,
  TrayItem,
  Recording,
  RightSidebarBtn,
  RightArea,
};

struct BarHitResult {
  BarHitKind kind = BarHitKind::None;
  int index = -1; // workspace slot or tray item index
  Rect rect{};
};

struct WsIconSnap {
  std::string iconName;
  std::string prevIconName;
  double presence = 1.0;
  double swapFrac = 1.0;
};

struct DisappearingTraySnap {
  TrayItemInfo item;
  double x = 0.0;
  double y = 0.0;
  double presence = 0.0;
};

struct BarAnimSnapshot {
  double barSlideOffset = 0.0; // negative when sliding out at top
  double leftAreaHover = 0.0;
  double rightAreaHover = 0.0;
  double leftBtnHover = 0.0;
  double rightBtnHover = 0.0;
  double leftBtnToggled = 0.0;
  double rightBtnToggled = 0.0;
  double wsIdx1 = 0.0; // leading active workspace slot index (0-based)
  double wsIdx2 = 0.0; // trailing active workspace slot index (0-based)
  int wsHoverIndex = -1;
  bool wsPressed = false;
  double superNumberFrac = 0.0; // 0..1 when Super held
  double specialBlurFrac = -1.0; // <0 snaps to live specialWsName
  double specialPillFrac = -2.0; // <-1.5 falls back to specialBlurFrac (allows M3E overshoot)
  double specialPillAlpha = -1.0; // <0 falls back to specialBlurFrac
  std::string specialWsNameOverride;
  double recPulseAlpha = 1.0;
  bool trayOverflowOpen = false;
  double trayChevronRot = 0.0; // animated 0..pi
  bool recordingMenuOpen = false;
  double trayOverflowHover = 0.0;
  double recordingHover = 0.0;
  double weatherHover = 0.0;
  double clockHover = 0.0;
  double resourcesHover = 0.0;
  double mediaHover = 0.0;

  // Presence springs (<0 sentinel snaps to live bool state for headless tests)
  double sinkMutedPresence = -1.0;
  double sourceMutedPresence = -1.0;
  double notifPresence = -1.0;
  double notifBadgePresence = -1.0;
  double bluetoothPresence = -1.0;
  double recordingPresence = -1.0;
  double trayOverflowPresence = -1.0;
  double trayDotPresence = -1.0;

  // Keyboard layout switch animation
  std::string prevLayoutAbbr;
  double layoutSwitchFrac = 1.0;
  int layoutSwitchDir = 1;
  double layoutAnimatedW = -1.0;

  // Windows-style tray drag & per-item animations
  bool trayDragging = false;
  std::string trayDragItemId;
  std::string trayDragService;
  double trayDragX = 0.0;
  double trayDragY = 0.0;
  bool trayDragOverOverflow = false;
  std::vector<std::string> trayOrderOverride;
  std::vector<double> trayPresence;
  std::vector<double> trayAnimX;
  std::unordered_map<std::string, double> trayPresenceByService;
  std::unordered_map<std::string, double> trayAnimXByService;
  std::vector<DisappearingTraySnap> disappearingTray;

  // Workspace app icon appear/disappear/swap animations
  std::vector<WsIconSnap> wsIconAnims;

  std::vector<double> trayHovers;
  std::vector<double> utilHovers;
};

struct BarLayoutMetrics {
  int winW = 1920;
  int winH = 63;
  int useShortenedForm = 0; // 0, 1, 2
  double barContentY = 0.0;
  double barContentH = 40.0;
  double centerSideW = 360.0;

  Rect barBgRect{};
  Rect leftAreaRect{};
  Rect leftBtnRect{};
  Rect activeWindowRect{};

  Rect middleRect{};
  Rect leftCenterGroupRect{};
  Rect resourcesRect{};
  Rect mediaRect{};
  Rect workspacesGroupRect{};
  Rect workspacesRect{};
  Rect rightCenterGroupRect{};
  Rect clockRect{};
  std::vector<std::pair<BarHitKind, Rect>> utilButtons;
  Rect batteryRect{};

  Rect rightAreaRect{};
  Rect weatherGroupRect{};
  Rect rightSidebarBtnRect{};
  Rect layoutIndicatorRect{};
  Rect recordingRect{};
  Rect trayBoundsRect{};
  Rect trayOverflowRect{};
  std::vector<Rect> trayItemRects;
  std::vector<TrayItemInfo> pinnedTray;
  std::vector<TrayItemInfo> unpinnedTray;

  // Derived metadata
  double wsButtonW = 26.0;
  int wsShown = 10;
  int wsGroup = 0;
  int activeWsIndex = 0;
  std::string specialWsName;
  bool showSwap = false;
  bool showCpu = false;
  bool showMedia = true;
  bool showDate = true;
  bool showUtilButtons = true;
  bool showBattery = false;
  bool showWeather = false;
  bool showTray = true;
  bool showActiveWindow = true;
  bool showLeftBtn = true;
  bool showRightScrollHint = false;
  bool showLeftScrollHint = false;

  bool showLeftCenterGroup = false;
  bool showCenterGroup = false;
  bool showRightCenterGroup = false;
  std::vector<BarWidgetPlacement> placements;
};

BarLayoutMetrics computeBarLayout(const ltk::Painter *p, BarServices &svc,
                                  const std::string &monitorName, int winW,
                                  int winH, const BarAnimSnapshot &anim);

void renderBar(ltk::Painter &p, BarServices &svc,
               const std::string &monitorName, int winW, int winH,
               const BarAnimSnapshot &anim,
               BarLayoutMetrics *outLayout = nullptr);

BarHitResult hitTestBar(const BarLayoutMetrics &layout, double x, double y);

} // namespace lbar::bar
