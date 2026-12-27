#include "sidebar_right/SidebarRightRender.hpp"

#include "ui/BarPrimitives.hpp"

#include <logical-ui/LogicalUI.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace lbar::sr {

namespace {

constexpr double kSidebarPad = 10.0;
constexpr double kCardInsetLeft = 10.0;
constexpr double kCardInsetEdge = 8.0;

// Stable animation ID ranges for HoverAnimSet
constexpr int kAnimSysBase = 10;
constexpr int kAnimToggleBase = 100;
constexpr int kAnimToggleIconBase = 200;
constexpr int kAnimNotifDnd = 300;
constexpr int kAnimNotifClear = 301;
constexpr int kAnimNotifSettings = 302;
constexpr int kAnimNotifCloseBase = 320;
constexpr int kAnimNotifExpandBase = 350;
constexpr int kAnimNotifCopyBase = 370;
constexpr int kAnimNotifActionBase = 1000;
constexpr int kAnimNotifItemExpandBase = 1200;
constexpr int kAnimBottomCollapse = 400;
constexpr int kAnimBottomExpand = 401;
constexpr int kAnimRailBase = 410;
constexpr int kAnimCalPrev = 420;
constexpr int kAnimCalNext = 421;
constexpr int kAnimCalReset = 422;
constexpr int kAnimTodoTabBase = 430;
constexpr int kAnimTodoFab = 435;
constexpr int kAnimTodoCancel = 436;
constexpr int kAnimTodoAdd = 437;
constexpr int kAnimTodoDoneBase = 440;
constexpr int kAnimTodoDelBase = 500;
constexpr int kAnimTimerTabBase = 600;
constexpr int kAnimPomoStart = 610;
constexpr int kAnimPomoReset = 611;
constexpr int kAnimSwStart = 612;
constexpr int kAnimSwSec = 613;
constexpr int kAnimDialogClose = 700;
constexpr int kAnimDialogDetails = 701;
constexpr int kAnimDialogRefresh = 702;
constexpr int kAnimDialogRowBase = 710;
constexpr int kAnimDialogBtn1Base = 800;
constexpr int kAnimDialogBtn2Base = 860;
constexpr int kAnimDialogEye = 920;

void pushHit(SidebarRightViewState &vs, SrHitKind kind, const Rect &r,
             int index = -1, const std::string &strData = "", int animId = 0) {
  vs.hits.push_back({kind, r, index, strData, animId});
}

Color stateBg(const Color &base, const Color &hov, const Color &act,
              double h, double p) {
  Color c = Color::mix(hov, base, std::clamp(h, 0.0, 1.0));
  return Color::mix(act, c, std::clamp(p, 0.0, 1.0));
}

std::string formatTimeShort(int64_t timeMs, const std::tm &fallback) {
  std::tm lt = fallback;
  if (timeMs > 0) {
    std::time_t sec = static_cast<std::time_t>(timeMs / 1000);
    localtime_r(&sec, &lt);
  }
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
  return buf;
}

std::string formatMmSs(int totalSec) {
  int s = std::max(0, totalSec);
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%02d:%02d", s / 60, s % 60);
  return buf;
}

std::string formatStopwatchMmSs(int64_t centis) {
  int64_t totalSec = std::max<int64_t>(0, centis) / 100;
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%02lld:%02lld",
                static_cast<long long>(totalSec / 60),
                static_cast<long long>(totalSec % 60));
  return buf;
}

std::string formatCentis(int64_t centis) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%02lld",
                static_cast<long long>(std::max<int64_t>(0, centis) % 100));
  return buf;
}

std::string formatLapDelta(int64_t deltaCs) {
  int64_t c = std::max<int64_t>(0, deltaCs);
  int64_t cs = c % 100;
  int64_t totalSec = c / 100;
  int64_t mins = totalSec / 60;
  int64_t secs = totalSec % 60;
  char buf[32];
  if (mins > 0) {
    std::snprintf(buf, sizeof(buf), "+%lld:%02lld.%02lld",
                  static_cast<long long>(mins), static_cast<long long>(secs),
                  static_cast<long long>(cs));
  } else {
    std::snprintf(buf, sizeof(buf), "+%02lld.%02lld",
                  static_cast<long long>(secs), static_cast<long long>(cs));
  }
  return buf;
}

std::string formatMonthYear(int year, int month0) {
  static const char *kMonths[] = {
      "January",   "February", "March",    "April",
      "May",       "June",     "July",     "August",
      "September", "October",  "November", "December",
  };
  int m = std::clamp(month0, 0, 11);
  return std::string(kMonths[m]) + " " + std::to_string(year);
}

int daysInMonth(int year, int month0) {
  static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month0 == 1) {
    bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    return leap ? 29 : 28;
  }
  return kDays[std::clamp(month0, 0, 11)];
}

int weekdayMondayZero(int year, int month0, int day) {
  std::tm t{};
  t.tm_year = year - 1900;
  t.tm_mon = month0;
  t.tm_mday = day;
  t.tm_hour = 12;
  std::mktime(&t);
  return (t.tm_wday + 6) % 7; // Mon=0 .. Sun=6
}

struct ToggleRowLayout {
  std::vector<std::pair<QuickToggleEntry, int>> items; // entry + global index
};

std::vector<ToggleRowLayout>
buildToggleRows(const std::vector<QuickToggleEntry> &list, int columns,
                bool trackGlobalIndex) {
  std::vector<ToggleRowLayout> rows;
  ToggleRowLayout cur;
  int used = 0;
  int cols = std::max(1, columns);
  for (size_t i = 0; i < list.size(); ++i) {
    int sz = std::clamp(list[i].size, 1, cols);
    if (used + sz > cols && !cur.items.empty()) {
      rows.push_back(std::move(cur));
      cur = {};
      used = 0;
    }
    cur.items.push_back(
        {{list[i].type, sz}, trackGlobalIndex ? static_cast<int>(i) : -1});
    used += sz;
  }
  if (!cur.items.empty())
    rows.push_back(std::move(cur));
  return rows;
}

void drawSwitchRow(cairo_t *cr, const AppearancePalette &ap, const Rect &r,
                   const std::string &icon, const std::string &label,
                   bool checked, double hov, double press) {
  if (hov > 0.01) {
    lui::drawRoundedRect(
        cr, r.x, r.y, r.w, r.h, ap.rounding.small,
        ap.colors.colLayer2Hover.withAlpha(ap.colors.colLayer2Hover.a * hov));
  }
  ui::drawSymbol(cr, icon, ap.fontSize.larger, ap.colors.colOnLayer1,
                 r.x + 18.0, r.y + r.h * 0.5, 0.0);
  ui::UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.normal;
  topts.weight = 450;
  ui::drawUiText(cr, label, ap.colors.colOnLayer1,
                 Rect{r.x + 40.0, r.y, r.w - 104.0, r.h}, topts);

  double sw = 48.0, sh = 28.0;
  double sx = r.x + r.w - sw - 6.0;
  double sy = r.y + (r.h - sh) * 0.5;
  Color trackCol = checked ? ap.colors.colPrimary : ap.colors.colLayer3;
  Color borderCol =
      checked ? Color{0, 0, 0, 0} : ap.colors.colOutlineVariant;
  lui::drawRoundedRect(cr, sx, sy, sw, sh, sh * 0.5, trackCol, borderCol,
                       checked ? 0.0 : 1.5);
  double knobSz = checked ? (20.0 + press * 2.0) : (14.0 + press * 2.0);
  double kx = checked ? (sx + sw - knobSz - 4.0) : (sx + 7.0);
  double ky = sy + (sh - knobSz) * 0.5;
  Color knobCol = checked ? ap.colors.colOnPrimary : ap.m3.m3outline;
  lui::drawRoundedRect(cr, kx, ky, knobSz, knobSz, knobSz * 0.5, knobCol);
  if (checked) {
    ui::drawSymbol(cr, "check", 13.0, ap.colors.colPrimary, kx + knobSz * 0.5,
                   ky + knobSz * 0.5, 0.0, 600);
  }
}

void drawSystemButtonRow(cairo_t *cr, const BarServices &svc, const Rect &area,
                         SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  const auto &cfg = svc.cfg.config();

  // Left uptime pill
  std::string upText = "Up " + (svc.resources.data().uptimeFormatted.empty()
                                    ? std::string("0m")
                                    : svc.resources.data().uptimeFormatted);
  double tw = ui::measureUiText(cr, upText, ap.fontFamily.main,
                                ap.fontSize.normal, 450)
                  .x;
  double upW = 24.0 + 25.0 + 8.0 + tw;
  Rect upRect{area.x, area.y, std::min(upW, area.w - 170.0), area.h};
  lui::drawRoundedRect(cr, upRect.x, upRect.y, upRect.w, upRect.h,
                       upRect.h * 0.5, ap.colors.colLayer1);

  std::string distroSym = svc.sysInfo.data().distroIcon.empty()
                              ? "linux-symbolic"
                              : svc.sysInfo.data().distroIcon;
  cairo_surface_t *ico =
      const_cast<IconTheme &>(svc.icons)
          .getTintedSymbolicAsset(distroSym, 50, ap.colors.colOnLayer0);
  double ix = upRect.x + 12.0;
  double iy = upRect.y + (upRect.h - 25.0) * 0.5;
  if (ico) {
    cairo_save(cr);
    cairo_translate(cr, ix, iy);
    double sc = 25.0 / static_cast<double>(cairo_image_surface_get_width(ico));
    cairo_scale(cr, sc, sc);
    cairo_set_source_surface(cr, ico, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
  } else {
    ui::drawSymbol(cr, "computer", 20.0, ap.colors.colOnLayer0, ix + 12.5,
                   upRect.y + upRect.h * 0.5, 0.0);
  }
  ui::UiTextOptions uopts;
  uopts.family = ap.fontFamily.main;
  uopts.sizePx = ap.fontSize.normal;
  uopts.weight = 450;
  ui::drawUiText(cr, upText, ap.colors.colOnLayer0,
                 Rect{ix + 33.0, upRect.y, upRect.w - 45.0, upRect.h}, uopts);

  // Right ButtonGroup (40px tall, 32x32 buttons with hover & press bounce)
  struct SysBtn {
    SrHitKind kind;
    const char *icon;
    bool toggled;
  };
  std::vector<SysBtn> btns;
  if (cfg.quickTogglesStyle == "android")
    btns.push_back({SrHitKind::SysEdit, "edit", vs.editMode});
  btns.push_back({SrHitKind::SysReload, "restart_alt", false});
  btns.push_back({SrHitKind::SysSettings, "settings", false});
  btns.push_back({SrHitKind::SysPower, "power_settings_new", false});

  double btnSz = area.h - 8.0; // 32px
  double gap = 4.0;
  double grpW = btns.size() * btnSz + (btns.size() - 1) * gap + 8.0;
  Rect grpRect{area.x + area.w - grpW, area.y, grpW, area.h};
  lui::drawRoundedRect(cr, grpRect.x, grpRect.y, grpRect.w, grpRect.h,
                       grpRect.h * 0.5, ap.colors.colLayer1);

  double bx = grpRect.x + 4.0;
  for (size_t i = 0; i < btns.size(); ++i) {
    const auto &b = btns[i];
    int aid = kAnimSysBase + static_cast<int>(i);
    double h = vs.hoverAnims.hover(aid);
    double p = vs.hoverAnims.press(aid);
    Rect br{bx, grpRect.y + 4.0, btnSz, btnSz};
    Color bg = b.toggled
                   ? stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                             ap.colors.colPrimaryActive, h, p)
                   : stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer1Hover,
                             ap.colors.colLayer1Active, h, p);
    double rad = std::clamp(btnSz * 0.5 - p * 4.0, 6.0, btnSz * 0.5);
    if (bg.a > 0.001) {
      lui::drawRoundedRect(cr, br.x, br.y, br.w, br.h, std::max(6.0, rad), bg);
    }
    Color fg = b.toggled ? ap.colors.colOnPrimary : ap.colors.colOnLayer1;
    ui::drawSymbol(cr, b.icon, 19.0, fg, br.x + br.w * 0.5, br.y + br.h * 0.5,
                   b.toggled ? 1.0 : 0.0);
    // Expand hit zone across vertical pill height and half inter-button gap
    // without overlapping neighbors or changing visual button geometry.
    double hitLeft = (i == 0) ? grpRect.x : (bx - gap * 0.5);
    double hitRight = (i + 1 == btns.size()) ? (grpRect.x + grpRect.w)
                                             : (bx + btnSz + gap * 0.5);
    Rect hitRect{hitLeft, grpRect.y, hitRight - hitLeft, grpRect.h};
    pushHit(vs, b.kind, hitRect, static_cast<int>(i), "", aid);
    bx += btnSz + gap;
  }
}

double drawQuickSliders(cairo_t *cr, const BarServices &svc, double x, double y,
                        double w, SidebarRightViewState &vs) {
  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  if (!cfg.quickSlidersEnable)
    return 0.0;
  int count = (cfg.quickSlidersShowBrightness ? 1 : 0) +
              (cfg.quickSlidersShowVolume ? 1 : 0) +
              (cfg.quickSlidersShowMic ? 1 : 0);
  if (count == 0)
    return 0.0;

  double rowH = 39.0;
  double gap = 4.0;
  double vPad = 6.0;
  double hPad = 12.0;
  double cardH = vPad * 2.0 + count * rowH + (count - 1) * gap;
  lui::drawRoundedRect(cr, x, y, w, cardH, ap.rounding.normal,
                       ap.colors.colLayer1);

  double sy = y + vPad;
  double sw = w - hPad * 2.0;
  auto drawDragTooltip = [&](const Rect &sr, double normVal,
                             const std::string &lbl) {
    double cx = sr.x + 4.0 + std::clamp(normVal, 0.0, 1.0) * (sr.w - 8.0);
    ui::drawStyledTooltip(cr, ap, lbl, cx, sr.y - 6.0, false, 160.0, 1.0);
  };

  if (cfg.quickSlidersShowBrightness) {
    const auto &br = svc.brightness.state();
    double val = (br.gamma == 100) ? (0.3 + br.brightness * 0.7)
                                   : ((br.gamma - 20.0) / 80.0 * 0.3);
    ui::M3SliderProps sp;
    sp.rect = {x + hPad, sy, sw, rowH};
    sp.value = std::clamp(val, 0.0, 1.0);
    sp.primarySymbol = "light_mode";
    sp.secondarySymbol = "wb_twilight";
    sp.secondaryLocation = 0.3;
    sp.dividers = {0.3};
    if (br.gamma != 100 && br.brightness > 0.01)
      sp.stopIndicators = {0.3 + br.brightness * 0.7};
    bool drag = vs.draggingSlider &&
                vs.draggedSliderKind == SrHitKind::SliderBrightness;
    sp.pressed = drag;
    ui::drawM3Slider(cr, ap, sp);
    if (drag) {
      std::string lbl = (br.gamma == 100)
                            ? (std::to_string(static_cast<int>(
                                   std::round(br.brightness * 100.0))) +
                               "%")
                            : ("Gamma " + std::to_string(br.gamma) + "%");
      drawDragTooltip(sp.rect, sp.value, lbl);
    }
    pushHit(vs, SrHitKind::SliderBrightness, sp.rect);
    sy += rowH + gap;
  }
  if (cfg.quickSlidersShowVolume) {
    ui::M3SliderProps sp;
    sp.rect = {x + hPad, sy, sw, rowH};
    sp.value = std::clamp(svc.audio.state().sinkVolume, 0.0, 1.0);
    sp.primarySymbol =
        svc.audio.state().sinkMuted ? "volume_off" : "volume_up";
    bool drag = vs.draggingSlider &&
                vs.draggedSliderKind == SrHitKind::SliderVolume;
    sp.pressed = drag;
    ui::drawM3Slider(cr, ap, sp);
    if (drag) {
      drawDragTooltip(
          sp.rect, sp.value,
          std::to_string(static_cast<int>(std::round(sp.value * 100.0))) + "%");
    }
    pushHit(vs, SrHitKind::SliderVolume, sp.rect);
    sy += rowH + gap;
  }
  if (cfg.quickSlidersShowMic) {
    ui::M3SliderProps sp;
    sp.rect = {x + hPad, sy, sw, rowH};
    sp.value = std::clamp(svc.audio.state().sourceVolume, 0.0, 1.0);
    sp.primarySymbol = svc.audio.state().sourceMuted ? "mic_off" : "mic";
    bool drag =
        vs.draggingSlider && vs.draggedSliderKind == SrHitKind::SliderMic;
    sp.pressed = drag;
    ui::drawM3Slider(cr, ap, sp);
    if (drag) {
      drawDragTooltip(
          sp.rect, sp.value,
          std::to_string(static_cast<int>(std::round(sp.value * 100.0))) + "%");
    }
    pushHit(vs, SrHitKind::SliderMic, sp.rect);
  }
  return cardH;
}

double drawAndroidQuickPanel(cairo_t *cr, const BarServices &svc, double x,
                             double y, double w, SidebarRightViewState &vs) {
  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  double pad = 6.0;
  double gap = 6.0;
  double cellH = 56.0;
  int cols = std::max(1, cfg.androidToggleColumns);
  double baseCellW = (w - pad * 2.0 - gap * (cols - 1)) / cols;

  const auto &activeList =
      (vs.editDragging && !vs.editPreviewToggles.empty())
          ? vs.editPreviewToggles
          : cfg.androidToggles;
  auto usedRows = buildToggleRows(activeList, cols, true);

  std::vector<QuickToggleEntry> unused;
  if (vs.editMode || vs.editModeFrac > 0.01) {
    for (const auto &t : svc.quickToggles.availableTypes()) {
      bool found = false;
      for (const auto &e : activeList) {
        if (e.type == t) {
          found = true;
          break;
        }
      }
      if (!found && (!vs.editDragging || t != vs.editDragType || vs.editDragOverUnused))
        unused.push_back({t, svc.quickToggles.defaultSizeFor(t)});
    }
  }
  auto unusedRows = buildToggleRows(unused, cols, false);

  double usedH = usedRows.empty()
                     ? 0.0
                     : (usedRows.size() * cellH + (usedRows.size() - 1) * gap);
  double unusedH =
      unusedRows.empty()
          ? 0.0
          : (unusedRows.size() * cellH + (unusedRows.size() - 1) * gap);
  double extraEditH = unusedRows.empty() ? 0.0 : (12.0 + 1.0 + 12.0 + unusedH);
  double editT = std::clamp(
      vs.useLiveAnims ? vs.editModeFrac
                      : (vs.editMode ? 1.0 : vs.editModeFrac),
      0.0, 1.06);
  double editAlpha = std::clamp(editT, 0.0, 1.0);
  double cardH = pad * 2.0 + usedH + extraEditH * editT;
  if (cardH < pad * 2.0 + cellH)
    cardH = pad * 2.0 + cellH;

  vs.androidPanelRect = {x, y, w, cardH};
  vs.androidDividerY = y + pad + usedH + 12.0;
  vs.activeSlotRects.clear();
  if (vs.lastTileRects.size() > activeList.size()) {
    for (auto it = vs.lastTileRects.begin(); it != vs.lastTileRects.end();) {
      bool stillActive = false;
      for (const auto &e : activeList) {
        if (e.type == it->first) {
          stillActive = true;
          break;
        }
      }
      if (!stillActive) {
        vs.lastTileRadii.erase(it->first);
        vs.lastTileColors.erase(it->first);
        it = vs.lastTileRects.erase(it);
      } else {
        ++it;
      }
    }
  }

  cairo_save(cr);
  lui::roundedRectPath(cr, x, y, w, cardH, ap.rounding.normal);
  lui::setColor(cr, ap.colors.colLayer1);
  cairo_fill_preserve(cr);
  cairo_clip(cr);

  double activeDialogFade =
      (vs.dialogOriginRect.w > 1.0 && !vs.dialogOriginType.empty())
          ? std::clamp((vs.activeDialog != RightDialogKind::None)
                           ? 1.0
                           : vs.dialogFrac,
                       0.0, 1.0)
          : 0.0;

  auto drawTileContent = [&](const QuickToggleEntry &entry, const Rect &tile,
                             const Rect &drawTile, int globalIdx, bool isUnused,
                             double rowAlpha, int curSlot, bool isFloating) {
    int tileAnimId = kAnimToggleBase + curSlot;
    int iconAnimId = kAnimToggleIconBase + curSlot;
    double hov = isFloating ? 1.0 : vs.hoverAnims.hover(tileAnimId);
    double press = isFloating ? 0.0 : vs.hoverAnims.press(tileAnimId);
    double iconHov = isFloating ? 0.0 : vs.hoverAnims.hover(iconAnimId);
    double iconPress = isFloating ? 0.0 : vs.hoverAnims.press(iconAnimId);

    auto tm = svc.quickToggles.modelFor(entry.type, svc);
    double togColorT = tm.toggled ? 1.0 : 0.0;
    double togShapeT = togColorT;
    auto it = vs.toggleAnims.find(entry.type);
    if (it != vs.toggleAnims.end() && it->second.initialized) {
      togColorT = std::clamp(it->second.toggledColorT.value(), 0.0, 1.0);
      togShapeT = std::clamp(it->second.toggledShapeT.value(), -0.12, 1.12);
    }

    bool expanded = (entry.size >= 2);
    bool hasSplit = expanded && tm.hasMenu;
    bool enabled = tm.available || vs.editMode;
    double alpha = rowAlpha * (isUnused ? 0.68 : (enabled ? 1.0 : 0.45));

    // Fade out source tile during Android Container Transform so tile morphs into dialog
    if (!isFloating && !isUnused && entry.type == vs.dialogOriginType &&
        activeDialogFade > 0.01) {
      alpha *= std::clamp(1.0 - activeDialogFade * 4.0, 0.0, 1.0);
    }

    // Pure circle (inactive) <-> rounded square (active, +2.5px rounder); NO decorative press corner rounding
    constexpr double kActiveTileRadius = 18.5;
    double r = std::clamp(kActiveTileRadius * togShapeT +
                              (cellH * 0.5) * (1.0 - togShapeT),
                          8.0, cellH * 0.5);

    double hovClamped = std::clamp(hov, 0.0, 1.0);
    double pressClamped = std::clamp(press, 0.0, 1.0);
    double iconHovClamped = std::clamp(iconHov, 0.0, 1.0);
    double iconPressClamped = std::clamp(iconPress, 0.0, 1.0);

    Color bg = hasSplit
                   ? stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                             ap.colors.colLayer2Active, hovClamped,
                             pressClamped)
                   : Color::mix(
                         stateBg(ap.colors.colPrimary,
                                 ap.colors.colPrimaryHover,
                                 ap.colors.colPrimaryActive, hovClamped,
                                 pressClamped),
                         stateBg(ap.colors.colLayer2,
                                 ap.colors.colLayer2Hover,
                                 ap.colors.colLayer2Active, hovClamped,
                                 pressClamped),
                         togColorT);
    if (isFloating) {
      // Ensure lifted drag card is completely opaque so tiles underneath never bleed through
      bg = hasSplit ? ap.m3.m3surfaceContainerHigh
                    : Color::mix(ap.colors.colPrimary,
                                 ap.m3.m3surfaceContainerHigh, togColorT);
      bg.a = 1.0;
    }

    if (!isUnused && !isFloating) {
      vs.lastTileRects[entry.type] = tile;
      vs.lastTileRadii[entry.type] = r;
      vs.lastTileColors[entry.type] = bg;
    }

    cairo_save(cr);
    if (isFloating) {
      double tcx = tile.x + tile.w * 0.5;
      double tcy = tile.y + tile.h * 0.5;
      cairo_translate(cr, tcx, tcy);
      cairo_scale(cr, 1.05, 1.05);
      cairo_translate(cr, -tcx, -tcy);
    }

    if (isFloating) {
      lui::drawSoftShadow(cr, drawTile.x, drawTile.y, drawTile.w, drawTile.h,
                          r, ap.colors.colShadow, 14.0, 5.0);
    }
    lui::drawRoundedRect(cr, drawTile.x, drawTile.y, drawTile.w, drawTile.h, r,
                         bg.withAlpha(bg.a * alpha));
    if (isFloating) {
      lui::drawRoundedRect(cr, drawTile.x, drawTile.y, drawTile.w, drawTile.h,
                           r, Color{0, 0, 0, 0}, ap.colors.colPrimary, 1.5);
    }

    if (expanded) {
      double inlineExtra = std::max(0.0, (drawTile.w - tile.w) * 0.25);
      double baseIconPad = 6.0;
      double iconPad = baseIconPad + inlineExtra;
      double iconSz = cellH - baseIconPad * 2.0; // 44px
      Rect iconBox{drawTile.x + iconPad,
                   drawTile.y + (drawTile.h - iconSz) * 0.5, iconSz, iconSz};
      double iconR = std::clamp(r - baseIconPad, 6.0, iconSz * 0.5);
      if (hasSplit) {
        Color ibg = Color::mix(
            stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                    ap.colors.colPrimaryActive, iconHovClamped,
                    iconPressClamped),
            stateBg(ap.colors.colLayer3, ap.colors.colLayer3Hover,
                    ap.colors.colLayer3Active, iconHovClamped,
                    iconPressClamped),
            togColorT);
        lui::drawRoundedRect(cr, iconBox.x, iconBox.y, iconBox.w, iconBox.h,
                             iconR, ibg.withAlpha(ibg.a * alpha));
      }
      Color iconFg =
          Color::mix(ap.colors.colOnPrimary,
                     hasSplit ? ap.colors.colOnLayer3 : ap.colors.colOnLayer2,
                     togColorT);
      ui::drawSymbol(cr, tm.icon, 22.0, iconFg.withAlpha(iconFg.a * alpha),
                     iconBox.x + iconBox.w * 0.5, iconBox.y + iconBox.h * 0.5,
                     togColorT);

      Color textFg = hasSplit
                         ? ap.colors.colOnLayer2
                         : Color::mix(ap.colors.colOnPrimary,
                                      ap.colors.colOnLayer2, togColorT);
      double tx = iconBox.x + iconBox.w + 8.0;
      double textW =
          std::max(10.0, drawTile.x + drawTile.w - tx - (10.0 + inlineExtra));
      ui::UiTextOptions nameOpts;
      nameOpts.family = ap.fontFamily.main;
      nameOpts.sizePx = ap.fontSize.smallie;
      nameOpts.weight = 600;
      nameOpts.alpha = alpha;

      double tTopY = drawTile.y + (drawTile.h - cellH) * 0.5;
      if (tm.hasStatusText && !tm.statusText.empty()) {
        ui::drawUiText(cr, tm.name, textFg,
                       Rect{tx, tTopY + 11.0, textW, 18.0}, nameOpts);
        ui::UiTextOptions subOpts;
        subOpts.family = ap.fontFamily.main;
        subOpts.sizePx = ap.fontSize.smaller;
        subOpts.weight = 400;
        subOpts.alpha = alpha * 0.9;
        ui::drawUiText(cr, tm.statusText, textFg,
                       Rect{tx, tTopY + 28.0, textW, 17.0}, subOpts);
      } else {
        ui::drawUiText(cr, tm.name, textFg,
                       Rect{tx, drawTile.y, textW, drawTile.h}, nameOpts);
      }

      if (!isFloating) {
        pushHit(vs, SrHitKind::ToggleTile, tile, globalIdx, entry.type,
                tileAnimId);
      }
      if (!isFloating && hasSplit && !vs.editMode) {
        Rect restIconBox{tile.x + baseIconPad, tile.y + baseIconPad, iconSz,
                         iconSz};
        pushHit(vs, SrHitKind::ToggleIcon, restIconBox, globalIdx, entry.type,
                iconAnimId);
      }
    } else {
      Color fg =
          Color::mix(ap.colors.colOnPrimary, ap.colors.colOnLayer2, togColorT);
      ui::drawSymbol(cr, tm.icon, 24.0, fg.withAlpha(fg.a * alpha),
                     drawTile.x + drawTile.w * 0.5,
                     drawTile.y + drawTile.h * 0.5, togColorT);
      if (!isFloating) {
        pushHit(vs, SrHitKind::ToggleTile, tile, globalIdx, entry.type,
                tileAnimId);
      }
    }
    cairo_restore(cr);
  };

  struct DeferredTileDraw {
    QuickToggleEntry entry;
    Rect baseRect;
    Rect drawRect;
    int globalIdx = -1;
    bool isUnused = false;
    double rowAlpha = 1.0;
    int curSlot = 0;
  };
  std::vector<DeferredTileDraw> pressedDraws;

  int tileSlot = 0;
  auto drawRow = [&](const ToggleRowLayout &row, double ry, bool isUnused,
                     double rowAlpha) {
    const size_t nItems = row.items.size();
    std::vector<double> leftDelta(nItems, 0.0);
    std::vector<double> rightDelta(nItems, 0.0);
    if (!vs.editDragging && nItems > 0) {
      for (size_t k = 0; k < nItems; ++k) {
        int slot = tileSlot + static_cast<int>(k);
        double p = std::max(vs.hoverAnims.press(kAnimToggleBase + slot),
                            vs.hoverAnims.press(kAnimToggleIconBase + slot));
        if (std::abs(p) <= 1e-4)
          continue;
        if (nItems == 1) {
          leftDelta[0] -= 3.0 * p;
          rightDelta[0] += 3.0 * p;
        } else if (k == 0) {
          leftDelta[0] -= 2.0 * p;
          rightDelta[0] += 6.0 * p;
          leftDelta[1] += 6.0 * p;
        } else if (k == nItems - 1) {
          leftDelta[k] -= 6.0 * p;
          rightDelta[k] += 2.0 * p;
          rightDelta[k - 1] -= 6.0 * p;
        } else {
          leftDelta[k] -= 5.0 * p;
          rightDelta[k] += 5.0 * p;
          rightDelta[k - 1] -= 5.0 * p;
          leftDelta[k + 1] += 5.0 * p;
        }
      }
    }

    double rx = x + pad;
    for (size_t k = 0; k < nItems; ++k) {
      const auto &[entry, globalIdx] = row.items[k];
      int curSlot = tileSlot++;
      double tw = baseCellW * entry.size + gap * (entry.size - 1);
      Rect targetRect{rx, ry, tw, cellH};

      if (!isUnused) {
        vs.activeSlotRects.push_back({globalIdx, targetRect});
      }

      // If dragging this tile, leave a dashed rounded placeholder slot in its spot
      if (vs.editDragging && entry.type == vs.editDragType) {
        cairo_save(cr);
        double dash[2] = {5.0, 4.0};
        cairo_set_dash(cr, dash, 2, 0.0);
        lui::roundedRectPath(cr, targetRect.x + 1.0, targetRect.y + 1.0,
                             targetRect.w - 2.0, targetRect.h - 2.0,
                             ap.rounding.large);
        lui::setColor(cr, ap.colors.colPrimary.withAlpha(0.12));
        cairo_fill_preserve(cr);
        lui::setColor(cr, ap.colors.colPrimary.withAlpha(0.7));
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);
        cairo_restore(cr);
        rx += tw + gap;
        continue;
      }

      Rect baseRect = targetRect;
      auto pit = vs.tilePosAnims.find(entry.type);
      if (!isUnused && pit != vs.tilePosAnims.end() && pit->second.initialized) {
        baseRect.x = pit->second.x.value();
        baseRect.y = pit->second.y.value();
        baseRect.w = std::max(28.0, pit->second.w.value());
      }
      Rect drawRect = baseRect;
      drawRect.x += leftDelta[k];
      drawRect.w =
          std::max(cellH, baseRect.w - leftDelta[k] + rightDelta[k]);
      double pr = std::max(vs.hoverAnims.press(kAnimToggleBase + curSlot),
                           vs.hoverAnims.press(kAnimToggleIconBase + curSlot));
      if (!vs.editDragging && std::abs(pr) > 0.01) {
        pressedDraws.push_back(
            {entry, baseRect, drawRect, globalIdx, isUnused, rowAlpha, curSlot});
      } else {
        drawTileContent(entry, baseRect, drawRect, globalIdx, isUnused, rowAlpha,
                        curSlot, false);
      }
      rx += tw + gap;
    }
  };

  double ry = y + pad;
  for (const auto &row : usedRows) {
    drawRow(row, ry, false, 1.0);
    ry += cellH + gap;
  }

  double unusedAlpha = std::clamp((editAlpha - 0.18) / 0.82, 0.0, 1.0);
  if (unusedAlpha > 0.01 && !unusedRows.empty()) {
    double divY = y + pad + usedH + 12.0;
    ui::drawDivider(cr, x + cellH * 0.5, divY, w - cellH, false,
                    ap.colors.colOutlineVariant.withAlpha(unusedAlpha));
    ry = divY + 13.0 - (1.0 - unusedAlpha) * 10.0;
    for (const auto &row : unusedRows) {
      drawRow(row, ry, true, unusedAlpha);
      ry += cellH + gap;
    }
  }
  // Draw pressed tile(s) last so horizontal expansion renders cleanly on top
  for (const auto &d : pressedDraws) {
    drawTileContent(d.entry, d.baseRect, d.drawRect, d.globalIdx, d.isUnused,
                    d.rowAlpha, d.curSlot, false);
  }
  cairo_restore(cr);

  // Floating dragged tile rendered above card bounds with shadow & 1.05x lift
  if (vs.editDragging && !vs.editDragType.empty()) {
    double fw = baseCellW * vs.editDragSize + gap * (vs.editDragSize - 1);
    Rect floatTile{vs.editDragX - vs.editDragGrabX,
                   vs.editDragY - vs.editDragGrabY, fw, cellH};
    QuickToggleEntry dragEntry{vs.editDragType, vs.editDragSize};
    drawTileContent(dragEntry, floatTile, floatTile, -1, vs.editDragOverUnused,
                    1.0, 99, true);
  }
  return cardH;
}

double drawClassicQuickPanel(cairo_t *cr, const BarServices &svc, double x,
                             double y, double w, SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  const auto &types = svc.quickToggles.classicTypes();
  double pad = 5.0;
  double gap = 5.0;
  double btnSz = 42.0;
  double grpW = types.size() * btnSz + (types.size() - 1) * gap + pad * 2.0;
  double gx = x + (w - grpW) * 0.5;
  double grpH = btnSz + pad * 2.0;
  lui::drawRoundedRect(cr, gx, y, grpW, grpH, grpH * 0.5, ap.colors.colLayer1);

  const size_t nTypes = types.size();
  std::vector<double> leftDelta(nTypes, 0.0);
  std::vector<double> rightDelta(nTypes, 0.0);
  for (size_t i = 0; i < nTypes; ++i) {
    double p = vs.hoverAnims.press(kAnimToggleBase + static_cast<int>(i));
    if (std::abs(p) <= 1e-4)
      continue;
    if (nTypes == 1) {
      leftDelta[0] -= 3.0 * p;
      rightDelta[0] += 3.0 * p;
    } else if (i == 0) {
      leftDelta[0] -= 2.0 * p;
      rightDelta[0] += 6.0 * p;
      leftDelta[1] += 6.0 * p;
    } else if (i == nTypes - 1) {
      leftDelta[i] -= 6.0 * p;
      rightDelta[i] += 2.0 * p;
      rightDelta[i - 1] -= 6.0 * p;
    } else {
      leftDelta[i] -= 5.0 * p;
      rightDelta[i] += 5.0 * p;
      rightDelta[i - 1] -= 5.0 * p;
      leftDelta[i + 1] += 5.0 * p;
    }
  }

  double bx = gx + pad;
  for (size_t i = 0; i < nTypes; ++i) {
    int aid = kAnimToggleBase + static_cast<int>(i);
    double hov = std::clamp(vs.hoverAnims.hover(aid), 0.0, 1.0);
    double press = vs.hoverAnims.press(aid);
    double pressClamped = std::clamp(press, 0.0, 1.0);
    auto tm = svc.quickToggles.modelFor(types[i], svc);
    double togColorT = tm.toggled ? 1.0 : 0.0;
    double togShapeT = togColorT;
    auto it = vs.toggleAnims.find(types[i]);
    if (it != vs.toggleAnims.end() && it->second.initialized) {
      togColorT = std::clamp(it->second.toggledColorT.value(), 0.0, 1.0);
      togShapeT = std::clamp(it->second.toggledShapeT.value(), -0.12, 1.12);
    }

    Rect br{bx, y + pad, btnSz, btnSz};
    Rect drawR{br.x + leftDelta[i], br.y,
               std::max(28.0, br.w - leftDelta[i] + rightDelta[i]), br.h};
    Color bg = Color::mix(
        stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                ap.colors.colPrimaryActive, hov, pressClamped),
        stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                ap.colors.colLayer2Active, hov, pressClamped),
        togColorT);
    Color fg = Color::mix(ap.colors.colOnPrimary, ap.colors.colOnLayer2, togColorT);
    double rad = std::clamp(
        (ap.rounding.small + 2.0) * togShapeT +
            (btnSz * 0.5) * (1.0 - togShapeT),
        6.0, btnSz * 0.5);
    lui::drawRoundedRect(cr, drawR.x, drawR.y, drawR.w, drawR.h, rad, bg);
    ui::drawSymbol(cr, tm.icon, 20.0, fg, drawR.x + drawR.w * 0.5,
                   drawR.y + drawR.h * 0.5, togColorT);
    pushHit(vs, SrHitKind::ToggleTile, br, static_cast<int>(i), types[i], aid);
    bx += btnSz + gap;
  }
  return grpH;
}

void roundedRectCornersPath(cairo_t *cr, double x, double y, double w, double h,
                            double rTL, double rTR, double rBR, double rBL) {
  constexpr double kPi = 3.14159265358979323846;
  double maxR = std::min(w, h) * 0.5;
  rTL = std::clamp(rTL, 0.0, maxR);
  rTR = std::clamp(rTR, 0.0, maxR);
  rBR = std::clamp(rBR, 0.0, maxR);
  rBL = std::clamp(rBL, 0.0, maxR);
  cairo_new_sub_path(cr);
  cairo_arc(cr, x + w - rTR, y + rTR, rTR, -0.5 * kPi, 0.0);
  cairo_arc(cr, x + w - rBR, y + h - rBR, rBR, 0.0, 0.5 * kPi);
  cairo_arc(cr, x + rBL, y + h - rBL, rBL, 0.5 * kPi, kPi);
  cairo_arc(cr, x + rTL, y + rTL, rTL, kPi, 1.5 * kPi);
  cairo_close_path(cr);
}

std::string decodeFileUriPath(const std::string &uriOrPath) {
  std::string path = uriOrPath;
  if (path.rfind("file://", 0) == 0)
    path = path.substr(7);
  std::string out;
  out.reserve(path.size());
  auto hexVal = [](char c) -> int {
    if (c >= '0' && c <= '9')
      return c - '0';
    if (c >= 'a' && c <= 'f')
      return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
      return 10 + (c - 'A');
    return -1;
  };
  for (size_t i = 0; i < path.size(); ++i) {
    if (path[i] == '%' && i + 2 < path.size()) {
      int hi = hexVal(path[i + 1]);
      int lo = hexVal(path[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(path[i]);
  }
  return out;
}

cairo_surface_t *loadNotifImage(const IconTheme &icons,
                                const std::string &imagePath, int pixelSize) {
  if (imagePath.empty())
    return nullptr;
  std::string path = decodeFileUriPath(imagePath);
  if (path.empty())
    return nullptr;
  return const_cast<IconTheme &>(icons).getIconSurface(path, pixelSize);
}

void drawRoundedThumbnail(cairo_t *cr, cairo_surface_t *surf, const Rect &r,
                          double radius, double alpha) {
  if (!surf || r.w <= 1.0 || r.h <= 1.0 || alpha <= 0.01)
    return;
  int sw = cairo_image_surface_get_width(surf);
  int sh = cairo_image_surface_get_height(surf);
  if (sw <= 0 || sh <= 0)
    return;
  cairo_save(cr);
  lui::roundedRectPath(cr, r.x, r.y, r.w, r.h, radius);
  cairo_clip(cr);
  double sc =
      std::max(r.w / static_cast<double>(sw), r.h / static_cast<double>(sh));
  double dw = sw * sc;
  double dh = sh * sc;
  cairo_translate(cr, r.x + (r.w - dw) * 0.5, r.y + (r.h - dh) * 0.5);
  cairo_scale(cr, sc, sc);
  cairo_set_source_surface(cr, surf, 0.0, 0.0);
  cairo_paint_with_alpha(cr, std::clamp(alpha, 0.0, 1.0));
  cairo_restore(cr);
}

std::string flattenPreviewText(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  bool inWs = true;
  for (unsigned char ch : s) {
    if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
      if (!inWs) {
        out.push_back(' ');
        inWs = true;
      }
    } else {
      out.push_back(static_cast<char>(ch));
      inWs = false;
    }
  }
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  return out;
}

void drawCenterNotifications(cairo_t *cr, const BarServices &svc,
                             const Rect &area, SidebarRightViewState &vs,
                             double opacity, uint64_t nowMs) {
  if (opacity <= 0.01 || area.h <= 55.0)
    return;
  const auto &ap = svc.cfg.appearance();
  cairo_save(cr);
  if (opacity < 0.999) {
    cairo_push_group(cr);
  }

  double pad = 2.0;
  double statusH = 38.0;
  Rect listRect{area.x + pad, area.y + pad, area.w - pad * 2.0,
                std::max(0.0, area.h - pad * 2.0 - statusH - 8.0)};
  vs.notifListRect = listRect;

  auto pushClippedHit = [&](SidebarRightViewState &v, SrHitKind kind,
                            const Rect &r, const Rect &clipA,
                            const Rect *clipB = nullptr, int index = -1,
                            const std::string &strData = "", int animId = 0) {
    double x0 = std::max(r.x, clipA.x);
    double y0 = std::max(r.y, clipA.y);
    double x1 = std::min(r.x + r.w, clipA.x + clipA.w);
    double y1 = std::min(r.y + r.h, clipA.y + clipA.h);
    if (clipB) {
      x0 = std::max(x0, clipB->x);
      y0 = std::max(y0, clipB->y);
      x1 = std::min(x1, clipB->x + clipB->w);
      y1 = std::min(y1, clipB->y + clipB->h);
    }
    if (x1 > x0 && y1 > y0)
      pushHit(v, kind, Rect{x0, y0, x1 - x0, y1 - y0}, index, strData, animId);
  };

  const auto &notifs = svc.notifications.list();
  double emptyFrac = (vs.emptyPlaceholderFrac >= 0.0)
                         ? std::clamp(vs.emptyPlaceholderFrac, 0.0, 1.0)
                         : (notifs.empty() ? 1.0 : 0.0);

  if (!notifs.empty()) {
    cairo_save(cr);
    lui::roundedRectPath(cr, listRect.x, listRect.y, listRect.w, listRect.h,
                         ap.rounding.small);
    cairo_clip(cr);

    std::tm nowTm = svc.state.currentLocalTime();
    int64_t nowUnixMs = static_cast<int64_t>(std::mktime(&nowTm)) * 1000LL;
    auto allGroups = svc.notifications.groupsByApp();

    std::vector<NotificationGroupData> alertGroups;
    std::vector<NotificationGroupData> silentGroups;
    for (auto &g : allGroups) {
      bool isAlert = false;
      for (const auto *n : g.items) {
        if (toLowerCopy(n->urgency) != "low") {
          isAlert = true;
          break;
        }
      }
      if (isAlert)
        alertGroups.push_back(std::move(g));
      else
        silentGroups.push_back(std::move(g));
    }

    struct ItemLayout {
      const NotificationEntry *entry = nullptr;
      cairo_surface_t *thumb = nullptr;
      std::vector<const NotificationAction *> realActions;
      bool canExpand = false;
      bool itemExpanded = false;
      double itemExpFrac = 0.0;
      double fullBodyH = 0.0;
      double compactBodyH = 0.0;
      double shownBodyH = 0.0;
      double actionRowH = 0.0;
      double collapsedH = 0.0;
      double expandedH = 0.0;
      double drawH = 0.0;
      double stepAfter = 0.0;
      double dismissX = 0.0;
    };
    struct GroupLayout {
      NotificationGroupData g;
      double expFrac = 0.0;
      bool expanded = false;
      double swipeX = 0.0;
      double colHdrH = 22.0;
      double expHdrH = 22.0;
      double headerH = 22.0;
      double colH = 0.0;
      double expH = 0.0;
      double cardH = 0.0;
      double bodyTopGap = 6.0;
      double botPad = 14.0;
      double rTop = 20.0;
      double rBot = 20.0;
      std::vector<ItemLayout> items;
    };
    struct SectionLayout {
      std::string title;
      std::vector<GroupLayout> groups;
    };

    constexpr double kMetaPx = 13.0;
    constexpr double kTitlePx = 15.0;
    constexpr double kBodyPx = 14.0;
    constexpr double kActionPx = 14.0;
    constexpr double kCardRadius = 22.0;
    constexpr double kCardGap = 8.0;
    constexpr double kSectionGap = 10.0;
    constexpr double kSilentHdrH = 24.0;
    constexpr double kCardPad = 14.0;
    constexpr double kCardPadX = 16.0;
    constexpr double kCollapsedPadY = 14.0;
    constexpr double kExpandedPadY = 16.0;
    constexpr double kIconSz = 40.0;
    constexpr double kIconGap = 14.0;
    constexpr double kNotifPillH = 19.0;
    constexpr double kSplitSegW = 22.0;
    constexpr double kSplitGap = 2.0;
    constexpr double kSplitOuterR = kNotifPillH * 0.5;
    constexpr double kSplitInnerR = 3.5;
    constexpr double kTextCtrlGap = 12.0;
    constexpr double kTxOff = kCardPadX + kIconSz + kIconGap; // 70.0
    const double textColW = std::max(80.0, listRect.w - kTxOff - kCardPadX);
    constexpr double kPi = 3.14159265358979323846;

    std::vector<SectionLayout> sections;
    auto buildSection = [&](const std::string &title,
                            std::vector<NotificationGroupData> &rawGroups) {
      if (rawGroups.empty())
        return;
      SectionLayout sec;
      sec.title = title;
      size_t m = rawGroups.size();
      sec.groups.reserve(m);
      for (size_t i = 0; i < m; ++i) {
        GroupLayout gl;
        gl.g = std::move(rawGroups[i]);
        gl.rTop = kCardRadius;
        gl.rBot = kCardRadius;

        auto gExpIt = vs.notifGroupExpanded.find(gl.g.appName);
        gl.expanded = (gExpIt != vs.notifGroupExpanded.end()) && gExpIt->second;
        if (vs.useLiveAnims) {
          auto eit = vs.notifGroupExpandAnim.find(gl.g.appName);
          gl.expFrac = (eit != vs.notifGroupExpandAnim.end())
                           ? std::clamp(eit->second.value(), 0.0, 1.0)
                           : (gl.expanded ? 1.0 : 0.0);
        } else {
          gl.expFrac = gl.expanded ? 1.0 : 0.0;
        }

        double sw = 0.0;
        if (vs.notifSwipingGroup == gl.g.appName) {
          sw = vs.notifSwipeOffsetX;
        } else {
          auto sit = vs.notifGroupSwipeX.find(gl.g.appName);
          if (sit != vs.notifGroupSwipeX.end())
            sw = sit->second.value();
        }
        if (vs.clearCascadeProgress > 0.001) {
          double stagger =
              std::min(0.45, static_cast<double>(sections.size() * 2 + i) * 0.09);
          double ct =
              std::clamp((vs.clearCascadeProgress - stagger) / 0.55, 0.0, 1.0);
          sw += ct * ct * (listRect.w + 30.0);
        }
        gl.swipeX = sw;

        bool multi = (gl.g.items.size() > 1);
        size_t nItems = gl.g.items.size();
        if (multi) {
          gl.colHdrH = 20.0;
          gl.expHdrH = kIconSz + 2.0 * kCollapsedPadY;
          gl.headerH =
              gl.colHdrH * (1.0 - gl.expFrac) + gl.expHdrH * gl.expFrac;
          gl.bodyTopGap = 5.0 * (1.0 - gl.expFrac) + 2.0 * gl.expFrac;
          gl.botPad = kCardPad * (1.0 - gl.expFrac) + 0.0 * gl.expFrac;

          double itemsCollapsedH = 0.0;
          double itemsExpandedH = 0.0;
          for (size_t k = 0; k < nItems; ++k) {
            const auto *n = gl.g.items[nItems - 1 - k];
            ItemLayout il;
            il.entry = n;
            il.thumb = loadNotifImage(svc.icons, n->image, 36);
            for (const auto &a : n->actions) {
              std::string lowId = toLowerCopy(a.identifier);
              std::string lowTxt = toLowerCopy(a.text);
              if (!a.text.empty() && lowId != "default" && lowTxt != "default")
                il.realActions.push_back(&a);
            }
            il.fullBodyH =
                n->body.empty()
                    ? 0.0
                    : std::min(180.0,
                               ui::measureUiTextWrapped(n->body,
                                                        ap.fontFamily.main,
                                                        kBodyPx, textColW, 400)
                                   .y);
            il.compactBodyH = std::min(il.fullBodyH, 38.0);
            il.canExpand = true;
            auto iExpIt = vs.notifItemExpanded.find(n->id);
            il.itemExpanded = il.canExpand &&
                              (iExpIt != vs.notifItemExpanded.end()) &&
                              iExpIt->second;
            if (vs.useLiveAnims) {
              auto ieit = vs.notifItemExpandAnim.find(n->id);
              il.itemExpFrac =
                  (il.canExpand && ieit != vs.notifItemExpandAnim.end())
                      ? std::clamp(ieit->second.value(), 0.0, 1.0)
                      : (il.itemExpanded ? 1.0 : 0.0);
            } else {
              il.itemExpFrac = il.itemExpanded ? 1.0 : 0.0;
            }
            il.shownBodyH = il.compactBodyH * (1.0 - il.itemExpFrac) +
                            il.fullBodyH * il.itemExpFrac;
            il.actionRowH =
                (!il.realActions.empty()) ? (32.0 * il.itemExpFrac) : 0.0;
            double metaShiftH = 24.0 * il.itemExpFrac;
            double contentH =
                metaShiftH + 20.0 +
                (il.shownBodyH > 0.0 ? (4.0 + il.shownBodyH) : 0.0) +
                il.actionRowH;
            il.expandedH =
                12.0 + std::max(contentH, il.thumb ? 36.0 : 0.0) + 12.0;
            il.collapsedH = (k < 2) ? 18.0 : 0.0;
            il.drawH = il.collapsedH * (1.0 - gl.expFrac) +
                       il.expandedH * gl.expFrac;
            il.stepAfter =
                (k + 1 < nItems)
                    ? (((k < 1) ? 4.0 : 0.0) * (1.0 - gl.expFrac) +
                       2.0 * gl.expFrac)
                    : 0.0;
            auto dit = vs.notifItemDismissX.find(n->id);
            il.dismissX =
                (dit != vs.notifItemDismissX.end()) ? dit->second.value() : 0.0;
            if (k < 2) {
              if (k > 0)
                itemsCollapsedH += 4.0;
              itemsCollapsedH += il.collapsedH;
            }
            if (k > 0)
              itemsExpandedH += 2.0;
            itemsExpandedH += il.expandedH;
            gl.items.push_back(il);
          }
          gl.colH =
              (kCardPad + 1.0) + gl.colHdrH + 5.0 + itemsCollapsedH +
              (kCardPad + 1.0) + 2.0;
          gl.expH = gl.expHdrH + 2.0 + itemsExpandedH;
          gl.cardH = gl.colH * (1.0 - gl.expFrac) + gl.expH * gl.expFrac;
        } else {
          const auto *n = gl.g.items[0];
          ItemLayout il;
          il.entry = n;
          il.thumb = loadNotifImage(svc.icons, n->image, 64);
          for (const auto &a : n->actions) {
            std::string lowId = toLowerCopy(a.identifier);
            std::string lowTxt = toLowerCopy(a.text);
            if (!a.text.empty() && lowId != "default" && lowTxt != "default")
              il.realActions.push_back(&a);
          }
          il.fullBodyH =
              n->body.empty()
                  ? 0.0
                  : std::min(220.0,
                             ui::measureUiTextWrapped(n->body,
                                                      ap.fontFamily.main,
                                                      kBodyPx, textColW, 400)
                                 .y);
          il.compactBodyH = n->body.empty() ? 0.0 : 18.0;
          il.shownBodyH = il.compactBodyH * (1.0 - gl.expFrac) +
                          il.fullBodyH * gl.expFrac;
          il.actionRowH =
              (!il.realActions.empty()) ? (32.0 * gl.expFrac) : 0.0;
          auto dit = vs.notifItemDismissX.find(n->id);
          il.dismissX =
              (dit != vs.notifItemDismissX.end()) ? dit->second.value() : 0.0;
          gl.colHdrH = 22.0;
          gl.expHdrH = 22.0;
          gl.headerH =
              gl.colHdrH * (1.0 - gl.expFrac) + gl.expHdrH * gl.expFrac;
          double colLine2H = n->body.empty() ? 0.0 : 20.0;
          double colContentH = 20.0 + (colLine2H > 0.0 ? (3.0 + colLine2H) : 0.0);
          gl.colH = kCollapsedPadY * 2.0 + std::max(kIconSz, colContentH);
          double expContentH =
              22.0 + 5.0 + 20.0 +
              (il.fullBodyH > 0.0 ? (4.0 + il.fullBodyH + 2.0) : 0.0) +
              (il.thumb ? 72.0 : 0.0) + il.actionRowH;
          gl.expH = kExpandedPadY * 2.0 + std::max(kIconSz, expContentH);
          gl.cardH = gl.colH * (1.0 - gl.expFrac) + gl.expH * gl.expFrac;
          gl.items.push_back(il);
        }
        sec.groups.push_back(std::move(gl));
      }
      sections.push_back(std::move(sec));
    };

    buildSection("", alertGroups);
    buildSection("Silent", silentGroups);

    double totalH = 0.0;
    for (size_t si = 0; si < sections.size(); ++si) {
      if (si > 0)
        totalH += kSectionGap;
      if (!sections[si].title.empty())
        totalH += kSilentHdrH;
      for (size_t gi = 0; gi < sections[si].groups.size(); ++gi) {
        if (gi > 0)
          totalH += kCardGap;
        totalH += sections[si].groups[gi].cardH;
      }
    }
    vs.notifMaxScroll = std::max(0.0, totalH - listRect.h);
    vs.notifScrollY = std::clamp(vs.notifScrollY, 0.0, vs.notifMaxScroll);

    int globalGroupIdx = 0;
    int actionBtnSlot = 0;
    int itemExpSlot = 0;
    double cy = listRect.y - vs.notifScrollY;

    for (size_t si = 0; si < sections.size(); ++si) {
      const auto &sec = sections[si];
      if (si > 0)
        cy += kSectionGap;
      if (!sec.title.empty()) {
        if (cy + kSilentHdrH >= listRect.y - 2.0 &&
            cy <= listRect.y + listRect.h + 2.0) {
          ui::UiTextOptions so;
          so.family = ap.fontFamily.main;
          so.sizePx = kMetaPx;
          so.weight = 500;
          ui::drawUiText(cr, sec.title, ap.colors.colSubtext,
                         Rect{listRect.x + 10.0, cy, listRect.w - 20.0,
                              kSilentHdrH},
                         so);
        }
        cy += kSilentHdrH;
      }

      for (size_t gi = 0; gi < sec.groups.size(); ++gi) {
        const auto &gl = sec.groups[gi];
        const int gIdx = globalGroupIdx++;
        if (gi > 0)
          cy += kCardGap;

        Rect crRect{listRect.x + gl.swipeX, cy, listRect.w, gl.cardH};
        double fadeAlpha =
            std::clamp(1.0 - std::abs(gl.swipeX) / (listRect.w * 0.95), 0.0, 1.0);

        if (crRect.y + crRect.h >= listRect.y - 4.0 &&
            crRect.y <= listRect.y + listRect.h + 4.0 && fadeAlpha > 0.02) {
          auto pushCardHit = [&](SrHitKind kind, const Rect &r, int index = -1,
                                 const std::string &strData = "",
                                 int animId = 0) {
            pushClippedHit(vs, kind, r, listRect, &crRect, index, strData,
                           animId);
          };

          cairo_save(cr);
          if (fadeAlpha < 0.999)
            cairo_push_group(cr);

          bool hasCrit = false;
          for (const auto *n : gl.g.items) {
            if (n->urgency == "Critical") {
              hasCrit = true;
              break;
            }
          }
          bool multi = (gl.g.items.size() > 1);
          Color cardSurface = ap.m3.m3surfaceContainer;
          Color cardBg = hasCrit ? Color::mix(ap.colors.colErrorContainer,
                                              cardSurface, 0.35)
                                 : cardSurface;

          cairo_save(cr);
          roundedRectCornersPath(cr, crRect.x, crRect.y, crRect.w, crRect.h,
                                 gl.rTop, gl.rTop, gl.rBot, gl.rBot);
          if (!multi || gl.expFrac < 0.99) {
            Color bg = cardBg.withAlpha(cardBg.a *
                                        (multi ? (1.0 - gl.expFrac) : 1.0));
            lui::setColor(cr, bg);
            cairo_fill_preserve(cr);
          }
          cairo_clip(cr);

          // Connected header card for expanded multi-item groups
          if (multi && gl.expFrac > 0.02) {
            cairo_save(cr);
            roundedRectCornersPath(cr, crRect.x, crRect.y, crRect.w,
                                   gl.expHdrH, kCardRadius, kCardRadius, 5.0,
                                   5.0);
            lui::setColor(cr, cardBg.withAlpha(cardBg.a * gl.expFrac));
            cairo_fill(cr);
            cairo_restore(cr);
          }

          // Push group background hit first so inner buttons take priority
          pushCardHit(SrHitKind::NotifGroupCard, crRect, gIdx, gl.g.appName);

          // Left circular app icon (40x40: vertically centered when collapsed, top-left when expanded)
          double iconColY = crRect.y + (gl.colH - kIconSz) * 0.5;
          double iconExpY = multi ? (crRect.y + (gl.expHdrH - kIconSz) * 0.5)
                                  : (crRect.y + kExpandedPadY);
          double iconY = iconColY * (1.0 - gl.expFrac) + iconExpY * gl.expFrac;
          Rect iconR{crRect.x + kCardPadX, iconY, kIconSz, kIconSz};
          lui::drawRoundedRect(cr, iconR.x, iconR.y, iconR.w, iconR.h,
                               kIconSz * 0.5, ap.colors.colSecondaryContainer);
          cairo_surface_t *ico = nullptr;
          if (!gl.g.appIcon.empty()) {
            ico = const_cast<IconTheme &>(svc.icons)
                      .getIconSurface(gl.g.appIcon, 24);
          }
          if (ico) {
            int iw = cairo_image_surface_get_width(ico);
            int ih = cairo_image_surface_get_height(ico);
            if (iw > 0 && ih > 0) {
              cairo_save(cr);
              double sc = 24.0 / static_cast<double>(std::max(iw, ih));
              cairo_translate(cr, iconR.x + (kIconSz - iw * sc) * 0.5,
                              iconR.y + (kIconSz - ih * sc) * 0.5);
              cairo_scale(cr, sc, sc);
              cairo_set_source_surface(cr, ico, 0.0, 0.0);
              cairo_paint(cr);
              cairo_restore(cr);
            }
          } else {
            ui::drawSymbol(cr, "notifications", 19.0,
                           ap.colors.colOnSecondaryContainer,
                           iconR.x + kIconSz * 0.5, iconR.y + kIconSz * 0.5,
                           1.0);
          }

          double tx = crRect.x + kTxOff;
          double colHdrTopY = crRect.y + kCollapsedPadY;
          double hdrY = crRect.y + (multi ? ((kCardPad + 1.0) * (1.0 - gl.expFrac))
                                          : (kCollapsedPadY * (1.0 - gl.expFrac) +
                                             kExpandedPadY * gl.expFrac));
          (void)colHdrTopY;

          std::string timeStr =
              (gl.g.latestTimeMs > 0)
                  ? friendlyNotifTimeString(gl.g.latestTimeMs, nowUnixMs)
                  : formatTimeShort(gl.g.latestTimeMs, nowTm);
          std::string dotTime = " • " + timeStr;
          double timeW = ui::measureUiText(cr, dotTime, ap.fontFamily.main,
                                           kMetaPx, 500)
                             .x +
                         2.0;

          int expAid = kAnimNotifExpandBase + (gIdx % 18);
          Color expBaseBg = ap.m3.m3surfaceContainerLowest;
          Color expHoverBg =
              Color::mix(ap.colors.colOnSurface, expBaseBg, 0.10);
          Color expActiveBg =
              Color::mix(ap.colors.colOnSurface, expBaseBg, 0.20);
          Color expBg = stateBg(expBaseBg, expHoverBg, expActiveBg,
                                vs.hoverAnims.hover(expAid),
                                vs.hoverAnims.press(expAid));

          if (multi) {
            // Compact darker count + chevron pill (`N ⌄` / `N ^`)
            std::string cntBadge = std::to_string(gl.g.items.size());
            double cntTextW = ui::measureUiText(cr, cntBadge,
                                                ap.fontFamily.main, kMetaPx,
                                                600)
                                  .x;
            double expW = std::max(38.0, cntTextW + 22.0);
            double expH = kNotifPillH;
            Rect expR{crRect.x + crRect.w - kCardPadX - expW,
                      hdrY + (gl.headerH - expH) * 0.5, expW, expH};
            lui::drawRoundedRect(cr, expR.x, expR.y, expR.w, expR.h, expH * 0.5,
                                 expBg);
            ui::UiTextOptions cntO;
            cntO.family = ap.fontFamily.main;
            cntO.sizePx = kMetaPx;
            cntO.weight = 600;
            cntO.align = ui::Align::Center;
            ui::drawUiText(cr, cntBadge, ap.colors.colOnSurface,
                           Rect{expR.x + 4.0, expR.y,
                                std::max(10.0, expR.w - 19.0), expH},
                           cntO);
            ui::drawSymbol(cr, "keyboard_arrow_down", 14.0,
                           ap.colors.colOnSurface, expR.x + expR.w - 10.0,
                           expR.y + expH * 0.5, 0.0, -1, gl.expFrac * kPi);

            // Header: AppName • <time>
            double maxHdrW = std::max(24.0, (expR.x - 8.0) - tx);
            double nameAvail = std::max(16.0, maxHdrW - timeW);
            double nameW =
                std::min(nameAvail, ui::measureUiText(cr, gl.g.appName,
                                                      ap.fontFamily.main,
                                                      kMetaPx, 500)
                                            .x +
                                        2.0);
            ui::UiTextOptions hOpts;
            hOpts.family = ap.fontFamily.main;
            hOpts.sizePx = kMetaPx;
            hOpts.weight = 500;
            ui::drawUiText(cr, gl.g.appName, ap.colors.colOnSurfaceVariant,
                           Rect{tx, hdrY, nameW, gl.headerH}, hOpts);
            ui::UiTextOptions tOpts;
            tOpts.family = ap.fontFamily.main;
            tOpts.sizePx = kMetaPx;
            tOpts.weight = 500;
            ui::drawUiText(cr, dotTime, ap.colors.colOnSurfaceVariant,
                           Rect{tx + nameW, hdrY, timeW, gl.headerH}, tOpts);

            // Group expand pill hit (with ±4px padding, leaving 4px clear before item 0)
            Rect expHitR{expR.x - 4.0, expR.y - 4.0, expR.w + 8.0,
                         expR.h + 8.0};
            double maxExpBottom =
                std::min(crRect.y + crRect.h, hdrY + gl.headerH + 4.0);
            if (expHitR.y + expHitR.h > maxExpBottom)
              expHitR.h = std::max(0.0, maxExpBottom - expHitR.y);
            pushCardHit(SrHitKind::NotifGroupExpand, expHitR, gIdx,
                        gl.g.appName, expAid);

            // Group inner items
            double iy = hdrY + gl.headerH + gl.bodyTopGap;
            for (size_t k = 0; k < gl.items.size(); ++k) {
              const auto &il = gl.items[k];
              const auto &n = *il.entry;
              if (!gl.expanded && gl.expFrac < 0.02 && k >= 2)
                break;
              double itemAlpha = (k >= 2) ? gl.expFrac : 1.0;

              Rect itemR{crRect.x + il.dismissX, iy, crRect.w,
                         std::max(1.0, il.drawH)};

              // Each expanded item renders with connected M3 grouped radii
              if (gl.expFrac > 0.02) {
                double irTop = 5.0;
                double irBot = (k + 1 == gl.items.size()) ? 18.0 : 5.0;
                Color itemBg = (n.urgency == "Critical")
                                   ? Color::mix(ap.colors.colErrorContainer,
                                                cardSurface, 0.35)
                                   : cardSurface;
                cairo_save(cr);
                roundedRectCornersPath(cr, itemR.x, itemR.y, itemR.w, itemR.h,
                                       irTop, irTop, irBot, irBot);
                lui::setColor(
                    cr, itemBg.withAlpha(itemBg.a * gl.expFrac * itemAlpha));
                cairo_fill(cr);
                cairo_restore(cr);
              }

              // Collapsed preview lines (up to 2 compact lines)
              if (gl.expFrac < 0.65 && k < 2) {
                double colOp =
                    std::clamp(1.0 - gl.expFrac / 0.65, 0.0, 1.0) * itemAlpha;
                if (n.body.empty()) {
                  ui::UiTextOptions so;
                  so.family = ap.fontFamily.main;
                  so.sizePx = kTitlePx;
                  so.weight = 500;
                  so.alpha = colOp;
                  ui::drawUiText(cr, n.summary, ap.colors.colOnSurface,
                                 Rect{tx + il.dismissX, iy, textColW, 19.0},
                                 so);
                } else {
                  double sumW =
                      std::min(textColW * 0.56,
                               ui::measureUiText(cr, n.summary,
                                                 ap.fontFamily.main, kTitlePx,
                                                 500)
                                       .x +
                                   6.0);
                  ui::UiTextOptions so;
                  so.family = ap.fontFamily.main;
                  so.sizePx = kTitlePx;
                  so.weight = 500;
                  so.alpha = colOp;
                  ui::drawUiText(cr, n.summary, ap.colors.colOnSurface,
                                 Rect{tx + il.dismissX, iy, sumW, 19.0}, so);
                  ui::UiTextOptions bo;
                  bo.family = ap.fontFamily.main;
                  bo.sizePx = kBodyPx;
                  bo.weight = 500;
                  bo.alpha = colOp;
                  ui::drawUiText(cr, flattenPreviewText(n.body),
                                 ap.colors.colOnSurfaceVariant,
                                 Rect{tx + il.dismissX + sumW, iy,
                                      std::max(10.0, textColW - sumW), 19.0},
                                 bo);
                }
              }

              // Expanded inner notification row
              if (gl.expFrac > 0.15) {
                double eOp =
                    std::clamp((gl.expFrac - 0.15) / 0.85, 0.0, 1.0) *
                    itemAlpha;
                double rowTopY = iy + 12.0;
                double rowTx = tx + il.dismissX;

                // Push row hit first so action/close/chevron sit on top (only when expandable)
                if (gl.expFrac > 0.35 && il.canExpand) {
                  pushCardHit(SrHitKind::NotifItemExpand, itemR, n.id, "", 0);
                }

                // Optional 36x36 rounded-square thumbnail in the left icon column
                if (il.thumb) {
                  Rect thumbR{crRect.x + kCardPadX + il.dismissX, rowTopY,
                              kIconSz, kIconSz};
                  drawRoundedThumbnail(cr, il.thumb, thumbR, 8.0, eOp);
                }

                // Top-right M3 split button: ( ⌄ | × ) matching exact kNotifPillH height
                double ctrlY = rowTopY + (20.0 - kNotifPillH) * 0.5;
                Rect closeR{rowTx + textColW - kSplitSegW, ctrlY, kSplitSegW,
                            kNotifPillH};
                Rect subChevR{closeR.x - kSplitGap - kSplitSegW, ctrlY,
                              kSplitSegW, kNotifPillH};

                int cAid = kAnimNotifCloseBase + (actionBtnSlot++ % 28);
                int subExpAid =
                    kAnimNotifItemExpandBase + (itemExpSlot++ % 100);
                double cH = vs.hoverAnims.hover(cAid);
                double cP = vs.hoverAnims.press(cAid);
                Color closeBg = stateBg(expBaseBg, expHoverBg, expActiveBg, cH,
                                        cP);
                cairo_save(cr);
                roundedRectCornersPath(cr, closeR.x, closeR.y, closeR.w,
                                       closeR.h,
                                       il.canExpand ? kSplitInnerR
                                                    : kSplitOuterR,
                                       kSplitOuterR, kSplitOuterR,
                                       il.canExpand ? kSplitInnerR
                                                    : kSplitOuterR);
                lui::setColor(cr, closeBg.withAlpha(closeBg.a * eOp));
                cairo_fill(cr);
                cairo_restore(cr);
                ui::drawSymbol(cr, "close", 13.0,
                               ap.colors.colOnSurfaceVariant.withAlpha(eOp),
                               closeR.x + closeR.w * 0.5,
                               closeR.y + closeR.h * 0.5, 0.0);

                if (il.canExpand) {
                  Color subChevBg = stateBg(expBaseBg, expHoverBg, expActiveBg,
                                            vs.hoverAnims.hover(subExpAid),
                                            vs.hoverAnims.press(subExpAid));
                  cairo_save(cr);
                  roundedRectCornersPath(cr, subChevR.x, subChevR.y,
                                         subChevR.w, subChevR.h, kSplitOuterR,
                                         kSplitInnerR, kSplitInnerR,
                                         kSplitOuterR);
                  lui::setColor(cr, subChevBg.withAlpha(subChevBg.a * eOp));
                  cairo_fill(cr);
                  cairo_restore(cr);
                  ui::drawSymbol(cr, "keyboard_arrow_down", 14.0,
                                 ap.colors.colOnSurfaceVariant.withAlpha(eOp),
                                 subChevR.x + subChevR.w * 0.5,
                                 subChevR.y + subChevR.h * 0.5, 0.0, -1,
                                 il.itemExpFrac * kPi);
                }

                // Smoothly animated metadata shift driven by il.itemExpFrac (0.0 -> 1.0)
                std::string itemTime =
                    (n.timeMs > 0)
                        ? friendlyNotifTimeString(n.timeMs, nowUnixMs)
                        : "";
                std::string dotItemTime =
                    itemTime.empty() ? "" : (" • " + itemTime);
                double leftMostCtrlX = il.canExpand ? subChevR.x : closeR.x;
                double maxSubW =
                    std::max(30.0, (leftMostCtrlX - kTextCtrlGap) - rowTx);
                double clampedItemT = std::clamp(il.itemExpFrac, 0.0, 1.0);
                double metaShift = 24.0 * clampedItemT;
                double itTimeW =
                    dotItemTime.empty()
                        ? 0.0
                        : ui::measureUiText(cr, dotItemTime, ap.fontFamily.main,
                                            kMetaPx, 500)
                                  .x +
                              2.0;
                double colSumAvail = std::max(16.0, maxSubW - itTimeW);
                double colSumW =
                    std::min(colSumAvail, ui::measureUiText(cr, n.summary,
                                                            ap.fontFamily.main,
                                                            kTitlePx, 500)
                                                  .x +
                                              2.0);
                double titleW = colSumW * (1.0 - clampedItemT) +
                                textColW * clampedItemT;
                double titleY = rowTopY + metaShift;

                ui::UiTextOptions so;
                so.family = ap.fontFamily.main;
                so.sizePx = kTitlePx;
                so.weight = 500;
                so.alpha = eOp;
                ui::drawUiText(cr, n.summary, ap.colors.colOnSurface,
                               Rect{rowTx, titleY, titleW, 20.0}, so);

                std::string timeLabel =
                    (il.itemExpFrac < 0.5)
                        ? dotItemTime
                        : (itemTime.empty() ? gl.g.appName : itemTime);
                if (!timeLabel.empty()) {
                  double timeX = (rowTx + colSumW) * (1.0 - il.itemExpFrac) +
                                 rowTx * il.itemExpFrac;
                  double timeBoxW = itTimeW * (1.0 - il.itemExpFrac) +
                                    maxSubW * il.itemExpFrac;
                  ui::UiTextOptions to;
                  to.family = ap.fontFamily.main;
                  to.sizePx = kMetaPx;
                  to.weight = 500;
                  to.alpha = eOp;
                  ui::drawUiText(cr, timeLabel, ap.colors.colOnSurfaceVariant,
                                 Rect{timeX, rowTopY,
                                      std::max(16.0, timeBoxW), 18.0},
                                 to);
                }

                // Wrapped body
                double curY = rowTopY + metaShift + 20.0;
                if (il.shownBodyH > 0.0 && !n.body.empty()) {
                  curY += 3.0;
                  ui::UiTextOptions bo;
                  bo.family = ap.fontFamily.main;
                  bo.sizePx = kBodyPx;
                  bo.weight = 500;
                  bo.wrap = true;
                  bo.maxLines = (il.itemExpFrac > 0.3) ? 10 : 2;
                  bo.elideRight = true;
                  bo.alpha = eOp;
                  ui::drawUiText(
                      cr, n.body, ap.colors.colOnSurfaceVariant,
                      Rect{rowTx, curY, textColW, il.shownBodyH + 2.0}, bo);
                  curY += il.shownBodyH;
                }

                // Clean flat primary text action buttons (real D-Bus actions only)
                if (il.actionRowH > 16.0 && !il.realActions.empty()) {
                  double actH = std::max(22.0, il.actionRowH - 6.0);
                  double actY = curY + 5.0;
                  double actOp =
                      eOp * std::clamp((il.actionRowH - 16.0) / 14.0, 0.0, 1.0);
                  double actFontPx = kActionPx;
                  double ax = rowTx;
                  for (const auto *act : il.realActions) {
                    int aAid = kAnimNotifActionBase + (actionBtnSlot++ % 200);
                    double tw = ui::measureUiText(cr, act->text,
                                                  ap.fontFamily.main,
                                                  actFontPx, 600)
                                    .x +
                                4.0;
                    double maxAW = std::max(24.0, (rowTx + textColW) - ax);
                    Rect aR{ax, actY, std::min(tw, maxAW), actH};
                    double aH = vs.hoverAnims.hover(aAid);
                    double aP = vs.hoverAnims.press(aAid);
                    if (aH > 0.01 || aP > 0.01) {
                      Color aBg = stateBg(Color{0, 0, 0, 0},
                                          ap.colors.colPrimary.withAlpha(0.12),
                                          ap.colors.colPrimary.withAlpha(0.20),
                                          aH, aP);
                      lui::drawRoundedRect(cr, aR.x - 6.0, aR.y, aR.w + 12.0,
                                           aR.h, 6.0,
                                           aBg.withAlpha(aBg.a * actOp));
                    }
                    ui::UiTextOptions ao;
                    ao.family = ap.fontFamily.main;
                    ao.sizePx = actFontPx;
                    ao.weight = 600;
                    ao.align = ui::Align::Left;
                    ao.alpha = actOp;
                    ui::drawUiText(cr, act->text, ap.colors.colPrimary, aR, ao);
                    if (gl.expFrac > 0.35 && il.itemExpFrac > 0.35) {
                      pushCardHit(SrHitKind::NotifAction, aR, n.id,
                                  act->identifier, aAid);
                    }
                    ax += aR.w + 14.0;
                  }
                }

                // Top-row close and optional per-item chevron hits sit above the row hit
                if (gl.expFrac > 0.35) {
                  pushCardHit(SrHitKind::NotifClose, closeR, n.id, "", cAid);
                  if (il.canExpand) {
                    Rect subChevHitR{subChevR.x - 3.0, subChevR.y - 3.0,
                                     subChevR.w + 6.0, subChevR.h + 6.0};
                    pushClippedHit(vs, SrHitKind::NotifItemExpand, subChevHitR,
                                   listRect, &itemR, n.id, "", subExpAid);
                  }
                }
              }

              iy += il.drawH + il.stepAfter;
            }
          } else {
            // Single-item notification card with top-right M3 split button ( ⌄ | × ) matching kNotifPillH
            const auto &il = gl.items[0];
            const auto &n = *il.entry;
            const double clampedT = std::clamp(gl.expFrac, 0.0, 1.0);
            const double ctrlY = hdrY + (20.0 - kNotifPillH) * 0.5;
            Rect closeR{crRect.x + crRect.w - kCardPadX - kSplitSegW, ctrlY,
                        kSplitSegW, kNotifPillH};
            Rect expR{closeR.x - kSplitGap - kSplitSegW, ctrlY, kSplitSegW,
                      kNotifPillH};

            int cAid = kAnimNotifCloseBase + (actionBtnSlot++ % 28);
            double cH = vs.hoverAnims.hover(cAid);
            double cP = vs.hoverAnims.press(cAid);
            Color closeBg = stateBg(expBaseBg, expHoverBg, expActiveBg, cH, cP);
            cairo_save(cr);
            roundedRectCornersPath(cr, closeR.x, closeR.y, closeR.w, closeR.h,
                                   kSplitInnerR, kSplitOuterR, kSplitOuterR,
                                   kSplitInnerR);
            lui::setColor(cr, closeBg);
            cairo_fill(cr);
            cairo_restore(cr);
            ui::drawSymbol(cr, "close", 13.0, ap.colors.colOnSurfaceVariant,
                           closeR.x + closeR.w * 0.5, closeR.y + closeR.h * 0.5,
                           0.0);
            pushCardHit(SrHitKind::NotifClose, closeR, n.id, "", cAid);

            cairo_save(cr);
            roundedRectCornersPath(cr, expR.x, expR.y, expR.w, expR.h,
                                   kSplitOuterR, kSplitInnerR, kSplitInnerR,
                                   kSplitOuterR);
            lui::setColor(cr, expBg);
            cairo_fill(cr);
            cairo_restore(cr);
            ui::drawSymbol(cr, "keyboard_arrow_down", 14.0,
                           ap.colors.colOnSurfaceVariant, expR.x + expR.w * 0.5,
                           expR.y + expR.h * 0.5, 0.0, -1, gl.expFrac * kPi);

            // Reserve full width of right-side controls + gap + text margin once
            double colAvailW =
                std::max(40.0, (expR.x - kTextCtrlGap) - tx);
            if (il.thumb && clampedT < 0.65) {
              double colThumbOp = std::clamp(1.0 - clampedT / 0.65, 0.0, 1.0);
              Rect thumbR{expR.x - 8.0 - 36.0,
                          crRect.y + (gl.colH - 36.0) * 0.5, 36.0, 36.0};
              drawRoundedThumbnail(cr, il.thumb, thumbR, 8.0, colThumbOp);
              colAvailW = std::max(40.0, (thumbR.x - 8.0) - tx);
            }

            // Smoothly animated single-item metadata shift driven by clampedT
            double metaShift = 27.0 * clampedT;
            double colSumAvail = std::max(24.0, colAvailW - timeW);
            double colSumW =
                std::min(colSumAvail, ui::measureUiText(cr, n.summary,
                                                        ap.fontFamily.main,
                                                        kTitlePx, 500)
                                              .x +
                                          2.0);
            double titleW =
                colSumW * (1.0 - clampedT) + textColW * clampedT;
            double titleY = hdrY + metaShift;
            const std::string colSummary =
                (clampedT <= 0.01) ? flattenPreviewText(n.summary) : n.summary;
            ui::UiTextOptions so;
            so.family = ap.fontFamily.main;
            so.sizePx = kTitlePx;
            so.weight = 500;
            so.elideRight = true;
            ui::drawUiText(cr, colSummary, ap.colors.colOnSurface,
                           Rect{tx, titleY, titleW, 20.0}, so);

            double maxHdrW = std::max(24.0, (expR.x - kTextCtrlGap) - tx);
            std::string metaText =
                (clampedT < 0.5) ? dotTime : (gl.g.appName + dotTime);
            double metaX = (tx + colSumW) * (1.0 - clampedT) + tx * clampedT;
            double metaW = timeW * (1.0 - clampedT) + maxHdrW * clampedT;
            ui::UiTextOptions tOpts;
            tOpts.family = ap.fontFamily.main;
            tOpts.sizePx = kMetaPx;
            tOpts.weight = 500;
            tOpts.elideRight = (clampedT >= 0.5);
            ui::drawUiText(cr, metaText, ap.colors.colOnSurfaceVariant,
                           Rect{metaX, hdrY, std::max(16.0, metaW), 20.0},
                           tOpts);

            double curY = hdrY + metaShift + 20.0;
            if (!n.body.empty() && il.shownBodyH > 0.0) {
              curY += 3.0 + 1.0 * clampedT;
              double bodyW =
                  colAvailW * (1.0 - clampedT) + textColW * clampedT;
              bool collapsedBody = (clampedT <= 0.15);
              ui::UiTextOptions bo;
              bo.family = ap.fontFamily.main;
              bo.sizePx = kBodyPx;
              bo.weight = 500;
              bo.wrap = !collapsedBody;
              bo.maxLines = collapsedBody ? 1 : 10;
              bo.elideRight = true;
              ui::drawUiText(cr,
                             collapsedBody ? flattenPreviewText(n.body)
                                           : n.body,
                             ap.colors.colOnSurfaceVariant,
                             Rect{tx, curY, bodyW,
                                  collapsedBody ? 20.0 : (il.shownBodyH + 2.0)},
                             bo);
              curY += il.shownBodyH;
            }

            if (gl.expFrac > 0.15) {
              double eOp = std::clamp((gl.expFrac - 0.15) / 0.85, 0.0, 1.0);
              if (il.thumb) {
                curY += 8.0;
                drawRoundedThumbnail(cr, il.thumb,
                                     Rect{tx, curY, 64.0, 64.0}, 10.0, eOp);
                curY += 64.0;
              }

              // Clean flat primary text action buttons (real D-Bus actions only)
              if (il.actionRowH > 16.0 && !il.realActions.empty()) {
                double actH = std::max(22.0, il.actionRowH - 6.0);
                double actY = curY + 5.0;
                double actOp =
                    eOp * std::clamp((il.actionRowH - 16.0) / 14.0, 0.0, 1.0);
                double actFontPx = kActionPx;
                double ax = tx;
                for (const auto *act : il.realActions) {
                  int aAid = kAnimNotifActionBase + (actionBtnSlot++ % 200);
                  double tw = ui::measureUiText(cr, act->text,
                                                ap.fontFamily.main, actFontPx,
                                                600)
                                  .x +
                              4.0;
                  double maxAW = std::max(24.0, (tx + textColW) - ax);
                  Rect aR{ax, actY, std::min(tw, maxAW), actH};
                  double aH = vs.hoverAnims.hover(aAid);
                  double aP = vs.hoverAnims.press(aAid);
                  if (aH > 0.01 || aP > 0.01) {
                    Color aBg = stateBg(Color{0, 0, 0, 0},
                                        ap.colors.colPrimary.withAlpha(0.12),
                                        ap.colors.colPrimary.withAlpha(0.20),
                                        aH, aP);
                    lui::drawRoundedRect(cr, aR.x - 6.0, aR.y, aR.w + 12.0,
                                         aR.h, 6.0,
                                         aBg.withAlpha(aBg.a * actOp));
                  }
                  ui::UiTextOptions ao;
                  ao.family = ap.fontFamily.main;
                  ao.sizePx = actFontPx;
                  ao.weight = 600;
                  ao.align = ui::Align::Left;
                  ao.alpha = actOp;
                  ui::drawUiText(cr, act->text, ap.colors.colPrimary, aR, ao);
                  if (gl.expFrac > 0.35) {
                    pushCardHit(SrHitKind::NotifAction, aR, n.id,
                                act->identifier, aAid);
                  }
                  ax += aR.w + 14.0;
                }
              }
            }

            Rect expHitR{expR.x - 4.0, expR.y - 4.0, expR.w + 8.0,
                         expR.h + 8.0};
            pushCardHit(SrHitKind::NotifGroupExpand, expHitR, gIdx,
                        gl.g.appName, expAid);
          }

          cairo_restore(cr); // clip
          if (fadeAlpha < 0.999) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, fadeAlpha);
          }
          cairo_restore(cr);
        }
        cy += gl.cardH;
      }
    }
    cairo_restore(cr);
  } else {
    vs.notifMaxScroll = 0.0;
  }

  // Animated PagePlaceholder.qml (MaterialShape.Ghostish + 56px icon + rotation)
  if (emptyFrac > 0.01) {
    double cx = listRect.x + listRect.w * 0.5;
    double cy = listRect.y + listRect.h * 0.5 - 22.0 * (1.0 - emptyFrac);
    double rot = -0.52 * (1.0 - emptyFrac);
    cairo_save(cr);
    if (emptyFrac < 0.999)
      cairo_push_group(cr);
    ui::drawMaterialShape(cr, ui::MaterialShapeKind::Ghostish, cx, cy - 16.0,
                          80.0, ap.colors.colSecondaryContainer, rot);
    ui::drawSymbol(cr, "notifications_active", 56.0,
                   ap.colors.colOnSecondaryContainer, cx, cy - 16.0, 0.0, -1,
                   rot);
    ui::UiTextOptions popts;
    popts.family = ap.fontFamily.main;
    popts.sizePx = ap.fontSize.small;
    popts.weight = 450;
    popts.align = ui::Align::Center;
    ui::drawUiText(cr, "Nothing", ap.m3.m3outline,
                   Rect{listRect.x, cy + 30.0, listRect.w, 22.0}, popts);
    if (emptyFrac < 0.999) {
      cairo_pop_group_to_source(cr);
      cairo_paint_with_alpha(cr, emptyFrac);
    }
    cairo_restore(cr);
  }

  // Bottom ButtonGroup: DND | N notifications | Clear (with GroupButton clickBounce!)
  Rect row{area.x + pad, area.y + area.h - pad - statusH, area.w - pad * 2.0,
           statusH};
  bool silent = svc.notifications.silent();
  double dndT = (vs.dndToggledFrac >= 0.0) ? std::clamp(vs.dndToggledFrac, 0.0, 1.0)
                                           : (silent ? 1.0 : 0.0);
  double dndH = vs.hoverAnims.hover(kAnimNotifDnd);
  double dndP = vs.hoverAnims.press(kAnimNotifDnd);
  double dndB = std::clamp(std::max(dndP, vs.dndBounceFrac), 0.0, 1.3);

  double clrH = vs.hoverAnims.hover(kAnimNotifClear);
  double clrP = vs.hoverAnims.press(kAnimNotifClear);
  double clrB = std::clamp(std::max(clrP, vs.clearBounceFrac), 0.0, 1.3);

  double sideWDnd = 46.0 + 8.0 * dndB;
  double sideWClr = 46.0 + 8.0 * clrB;
  double gap = 4.0;
  Rect dndR{row.x, row.y, sideWDnd, statusH};
  Rect clearR{row.x + row.w - sideWClr, row.y, sideWClr, statusH};
  Rect midR{dndR.x + dndR.w + gap, row.y,
            std::max(10.0, clearR.x - (dndR.x + dndR.w) - gap * 2.0), statusH};

  double dndRadL = (statusH * 0.5) * (1.0 - std::min(1.0, dndB)) +
                   11.0 * std::min(1.0, dndB);
  Color dndBg = Color::mix(
      stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
              ap.colors.colPrimaryActive, dndH, dndP),
      stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
              ap.colors.colLayer2Active, dndH, dndP),
      dndT);
  Color dndFg = Color::mix(ap.colors.colOnPrimary, ap.colors.colOnLayer1, dndT);
  ui::drawRoundedRectCorners(cr, dndR.x, dndR.y, dndR.w, dndR.h, dndRadL, 6.0,
                             6.0, dndRadL, dndBg);
  ui::drawSymbol(cr, "notifications_paused", 19.0, dndFg,
                 dndR.x + dndR.w * 0.5, dndR.y + dndR.h * 0.5, dndT, -1,
                 vs.dndWobbleRad);
  pushHit(vs, SrHitKind::NotifDnd, dndR, -1, "", kAnimNotifDnd);

  lui::drawRoundedRect(cr, midR.x, midR.y, midR.w, midR.h, 6.0,
                       ap.colors.colLayer2);
  std::string cntText = std::to_string(notifs.size()) + " notifications";
  ui::UiTextOptions copts;
  copts.family = ap.fontFamily.main;
  copts.sizePx = ap.fontSize.small;
  copts.weight = 450;
  copts.align = ui::Align::Center;
  ui::drawUiText(cr, cntText, ap.colors.colOnLayer1, midR, copts);

  double clrRadR = (statusH * 0.5) * (1.0 - std::min(1.0, clrB)) +
                   11.0 * std::min(1.0, clrB);
  Color clrBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                        ap.colors.colLayer2Active, clrH, clrP);
  ui::drawRoundedRectCorners(cr, clearR.x, clearR.y, clearR.w, clearR.h, 6.0,
                             clrRadR, clrRadR, 6.0, clrBg);
  double sweepDx = std::sin(vs.clearSweepFrac * 3.14159265359) * 5.0;
  double sweepRot = std::sin(vs.clearSweepFrac * 3.14159265359) * 0.28;
  ui::drawSymbol(cr, "delete_sweep", 19.0, ap.colors.colOnLayer1,
                 clearR.x + clearR.w * 0.5 + sweepDx, clearR.y + clearR.h * 0.5,
                 0.0, -1, sweepRot);
  pushHit(vs, SrHitKind::NotifClear, clearR, -1, "", kAnimNotifClear);

  if (opacity < 0.999) {
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, opacity);
  }
  cairo_restore(cr);
}

void drawCalendarTab(cairo_t *cr, const BarServices &svc, const Rect &area,
                     SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  std::tm today = svc.state.currentLocalTime();
  int curYear = today.tm_year + 1900;
  int curMonth = today.tm_mon;
  int curDay = today.tm_mday;

  int viewMonthAbs = curYear * 12 + curMonth + vs.calendarMonthShift;
  int vYear = viewMonthAbs / 12;
  int vMonth = viewMonthAbs % 12;
  if (vMonth < 0) {
    vMonth += 12;
    --vYear;
  }

  // Exact CalendarDayButton.qml: 38x38 cells, 5px spacing
  double cell = 38.0;
  double gap = 5.0;
  double gridW = 7.0 * cell + 6.0 * gap; // 296px
  double gx = area.x + (area.w - gridW) * 0.5;
  double gy = area.y + 10.0;

  // Header row
  std::string hdr = (vs.calendarMonthShift != 0 ? "• " : "") +
                    formatMonthYear(vYear, vMonth);
  double hw = ui::measureUiText(cr, hdr, ap.fontFamily.main,
                                ap.fontSize.normal, 500)
                  .x +
              20.0;
  Rect hdrBtn{gx, gy, std::min(hw, gridW - 78.0), 34.0};
  Color hBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                      ap.colors.colLayer2Active,
                      vs.hoverAnims.hover(kAnimCalReset),
                      vs.hoverAnims.press(kAnimCalReset));
  lui::drawRoundedRect(cr, hdrBtn.x, hdrBtn.y, hdrBtn.w, hdrBtn.h, 17.0, hBg);
  ui::UiTextOptions hopts;
  hopts.family = ap.fontFamily.main;
  hopts.sizePx = ap.fontSize.normal;
  hopts.weight = 500;
  hopts.align = ui::Align::Center;
  ui::drawUiText(cr, hdr, ap.colors.colOnLayer1, hdrBtn, hopts);
  pushHit(vs, SrHitKind::CalReset, hdrBtn, -1, "", kAnimCalReset);

  Rect nextBtn{gx + gridW - 34.0, gy, 34.0, 34.0};
  Rect prevBtn{nextBtn.x - 39.0, gy, 34.0, 34.0};
  Color pBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                      ap.colors.colLayer2Active,
                      vs.hoverAnims.hover(kAnimCalPrev),
                      vs.hoverAnims.press(kAnimCalPrev));
  Color nBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                      ap.colors.colLayer2Active,
                      vs.hoverAnims.hover(kAnimCalNext),
                      vs.hoverAnims.press(kAnimCalNext));
  lui::drawRoundedRect(cr, prevBtn.x, prevBtn.y, 34.0, 34.0, 17.0, pBg);
  ui::drawSymbol(cr, "chevron_left", 20.0, ap.colors.colOnLayer1,
                 prevBtn.x + 17.0, prevBtn.y + 17.0, 0.0);
  pushHit(vs, SrHitKind::CalPrev, prevBtn, -1, "", kAnimCalPrev);
  lui::drawRoundedRect(cr, nextBtn.x, nextBtn.y, 34.0, 34.0, 17.0, nBg);
  ui::drawSymbol(cr, "chevron_right", 20.0, ap.colors.colOnLayer1,
                 nextBtn.x + 17.0, nextBtn.y + 17.0, 0.0);
  pushHit(vs, SrHitKind::CalNext, nextBtn, -1, "", kAnimCalNext);

  // 6x7 day matrix + weekday labels cached into an offscreen cairo_surface_t
  static const char *kWeekDays[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
  double wy = gy + 38.0;
  double rowY = wy + 34.0;
  double availH = std::max(180.0, area.y + area.h - 10.0 - rowY);
  double rowStep = std::min(cell + 5.0, availH / 6.0);
  double drawCellH = std::min(cell, rowStep - 3.0);
  double cacheH = 34.0 + 5.0 * rowStep + drawCellH + 2.0;

  double sx = 1.0, sy = 1.0;
  cairo_matrix_t ctm{};
  cairo_get_matrix(cr, &ctm);
  sx = std::max(1.0, std::hypot(ctm.xx, ctm.yx));
  sy = std::max(1.0, std::hypot(ctm.xy, ctm.yy));

  struct CalendarGridCache {
    cairo_surface_t *surface = nullptr;
    int vYear = -1;
    int vMonth = -1;
    int curYear = -1;
    int curMonth = -1;
    int curDay = -1;
    int surfW = 0;
    int surfH = 0;
    double scaleX = 0.0;
    double scaleY = 0.0;
    double rowStep = 0.0;
    double drawCellH = 0.0;
    double fontSize = 0.0;
    double rounding = 0.0;
    std::string fontFamily;
    uint32_t colOnLayer1 = 0;
    uint32_t colPrimary = 0;
    uint32_t colOnPrimary = 0;
    uint32_t colOutlineVariant = 0;
    ~CalendarGridCache() {
      if (surface)
        cairo_surface_destroy(surface);
    }
  };
  static CalendarGridCache sCalCache;

  auto packColor = [](const Color &c) -> uint32_t {
    uint32_t r = static_cast<uint32_t>(std::clamp(c.r, 0.0, 1.0) * 255.0 + 0.5);
    uint32_t g = static_cast<uint32_t>(std::clamp(c.g, 0.0, 1.0) * 255.0 + 0.5);
    uint32_t b = static_cast<uint32_t>(std::clamp(c.b, 0.0, 1.0) * 255.0 + 0.5);
    uint32_t a = static_cast<uint32_t>(std::clamp(c.a, 0.0, 1.0) * 255.0 + 0.5);
    return (a << 24) | (r << 16) | (g << 8) | b;
  };

  int reqW = static_cast<int>(std::ceil(gridW * sx));
  int reqH = static_cast<int>(std::ceil(cacheH * sy));
  uint32_t cOnLayer1 = packColor(ap.colors.colOnLayer1);
  uint32_t cPrimary = packColor(ap.colors.colPrimary);
  uint32_t cOnPrimary = packColor(ap.m3.m3onPrimary);
  uint32_t cOutline = packColor(ap.colors.colOutlineVariant);

  bool valid = sCalCache.surface && sCalCache.vYear == vYear &&
               sCalCache.vMonth == vMonth && sCalCache.curYear == curYear &&
               sCalCache.curMonth == curMonth && sCalCache.curDay == curDay &&
               sCalCache.surfW == reqW && sCalCache.surfH == reqH &&
               std::abs(sCalCache.scaleX - sx) < 0.001 &&
               std::abs(sCalCache.scaleY - sy) < 0.001 &&
               std::abs(sCalCache.rowStep - rowStep) < 0.01 &&
               std::abs(sCalCache.drawCellH - drawCellH) < 0.01 &&
               std::abs(sCalCache.fontSize - ap.fontSize.small) < 0.01 &&
               std::abs(sCalCache.rounding - ap.rounding.small) < 0.01 &&
               sCalCache.fontFamily == ap.fontFamily.main &&
               sCalCache.colOnLayer1 == cOnLayer1 &&
               sCalCache.colPrimary == cPrimary &&
               sCalCache.colOnPrimary == cOnPrimary &&
               sCalCache.colOutlineVariant == cOutline;

  if (!valid) {
    if (!sCalCache.surface || sCalCache.surfW != reqW ||
        sCalCache.surfH != reqH) {
      if (sCalCache.surface)
        cairo_surface_destroy(sCalCache.surface);
      sCalCache.surface =
          cairo_image_surface_create(CAIRO_FORMAT_ARGB32, reqW, reqH);
      sCalCache.surfW = reqW;
      sCalCache.surfH = reqH;
    }
    cairo_surface_set_device_scale(sCalCache.surface, sx, sy);
    cairo_t *ccr = cairo_create(sCalCache.surface);
    cairo_set_operator(ccr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(ccr);
    cairo_set_operator(ccr, CAIRO_OPERATOR_OVER);

    // Weekday labels
    ui::UiTextOptions wdopts;
    wdopts.family = ap.fontFamily.main;
    wdopts.sizePx = ap.fontSize.small;
    wdopts.weight = 600;
    wdopts.align = ui::Align::Center;
    wdopts.elideRight = false;
    for (int i = 0; i < 7; ++i) {
      ui::drawUiText(ccr, kWeekDays[i], ap.colors.colOnLayer1,
                     Rect{i * (cell + gap), 0.0, cell, 30.0}, wdopts);
    }

    // 6x7 day matrix (38x38, 5px horizontal & 5px vertical spacing clamped to
    // fit)
    int firstWday = weekdayMondayZero(vYear, vMonth, 1);
    int dim = daysInMonth(vYear, vMonth);
    int prevM = (vMonth == 0) ? 11 : (vMonth - 1);
    int prevY = (vMonth == 0) ? (vYear - 1) : vYear;
    int prevDim = daysInMonth(prevY, prevM);

    for (int row = 0; row < 6; ++row) {
      for (int col = 0; col < 7; ++col) {
        int idx = row * 7 + col;
        int dayNum = 0;
        int status = 0; // -1 other month, 0 normal, 1 today
        if (idx < firstWday) {
          dayNum = prevDim - firstWday + idx + 1;
          status = -1;
        } else if (idx < firstWday + dim) {
          dayNum = idx - firstWday + 1;
          status = (vYear == curYear && vMonth == curMonth && dayNum == curDay)
                       ? 1
                       : 0;
        } else {
          dayNum = idx - firstWday - dim + 1;
          status = -1;
        }
        Rect dr{col * (cell + gap), 34.0 + row * rowStep, cell, drawCellH};
        if (status == 1) {
          lui::drawRoundedRect(ccr, dr.x, dr.y, dr.w, dr.h, ap.rounding.small,
                               ap.colors.colPrimary);
        }
        Color fg = (status == 1) ? ap.m3.m3onPrimary
                                 : (status == 0) ? ap.colors.colOnLayer1
                                                 : ap.colors.colOutlineVariant;
        ui::UiTextOptions dopts;
        dopts.family = ap.fontFamily.main;
        dopts.sizePx = ap.fontSize.small;
        dopts.weight = (status == 1) ? 600 : 450;
        dopts.align = ui::Align::Center;
        dopts.elideRight = false;
        ui::drawUiText(ccr, std::to_string(dayNum), fg, dr, dopts);
      }
    }
    cairo_destroy(ccr);
    cairo_surface_flush(sCalCache.surface);

    sCalCache.vYear = vYear;
    sCalCache.vMonth = vMonth;
    sCalCache.curYear = curYear;
    sCalCache.curMonth = curMonth;
    sCalCache.curDay = curDay;
    sCalCache.scaleX = sx;
    sCalCache.scaleY = sy;
    sCalCache.rowStep = rowStep;
    sCalCache.drawCellH = drawCellH;
    sCalCache.fontSize = ap.fontSize.small;
    sCalCache.rounding = ap.rounding.small;
    sCalCache.fontFamily = ap.fontFamily.main;
    sCalCache.colOnLayer1 = cOnLayer1;
    sCalCache.colPrimary = cPrimary;
    sCalCache.colOnPrimary = cOnPrimary;
    sCalCache.colOutlineVariant = cOutline;
  }

  cairo_set_source_surface(cr, sCalCache.surface, gx, wy);
  cairo_paint(cr);
}

void drawTodoTab(cairo_t *cr, const BarServices &svc, const Rect &area,
                 SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  Rect tabBarR{area.x, area.y + 8.0, area.w - 10.0, 42.0};
  std::vector<ui::TabBarItem> tabs = {{"checklist", "Unfinished"},
                                      {"check_circle", "Done"}};
  std::vector<double> hovers = {vs.hoverAnims.hover(kAnimTodoTabBase + 0),
                                vs.hoverAnims.hover(kAnimTodoTabBase + 1)};
  double idx1 = (vs.todoTabIdx1 >= 0.0) ? vs.todoTabIdx1
                                        : static_cast<double>(vs.todoTab);
  double idx2 = (vs.todoTabIdx2 >= 0.0) ? vs.todoTabIdx2
                                        : static_cast<double>(vs.todoTab);
  ui::drawSecondaryTabBar(cr, ap, tabBarR, tabs, idx1, idx2, vs.todoTab,
                          hovers);
  double tw = tabBarR.w * 0.5;
  pushHit(vs, SrHitKind::TodoTab, Rect{tabBarR.x, tabBarR.y, tw, tabBarR.h}, 0,
          "", kAnimTodoTabBase + 0);
  pushHit(vs, SrHitKind::TodoTab,
          Rect{tabBarR.x + tw, tabBarR.y, tw, tabBarR.h}, 1, "",
          kAnimTodoTabBase + 1);

  Rect listR{area.x, tabBarR.y + tabBarR.h + 10.0, area.w - 10.0,
             std::max(0.0, area.y + area.h - (tabBarR.y + tabBarR.h + 18.0))};
  vs.todoListRect = listR;

  bool wantDone = (vs.todoTab == 1);
  struct FilteredTask {
    const TodoItem *item;
    int origIdx;
    double h;
    double textH;
  };
  std::vector<FilteredTask> tasks;
  const auto &all = svc.todo.items();
  double totalH = 0.0;
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].done != wantDone)
      continue;
    double th = ui::measureUiTextWrapped(all[i].content, ap.fontFamily.main,
                                         ap.fontSize.small, listR.w - 20.0, 450)
                    .y;
    double ch = 8.0 + th + 4.0 + 28.0 + 6.0;
    tasks.push_back({&all[i], static_cast<int>(i), ch, th});
    totalH += ch + 5.0;
  }
  double bottomPad = 70.0;
  vs.todoMaxScroll = std::max(0.0, totalH + bottomPad - listR.h);
  vs.todoScrollY = std::clamp(vs.todoScrollY, 0.0, vs.todoMaxScroll);

  if (tasks.empty()) {
    double cx = listR.x + listR.w * 0.5;
    double cy = listR.y + listR.h * 0.5 - 12.0;
    ui::drawSymbol(cr, wantDone ? "checklist" : "check_circle", 52.0,
                   ap.m3.m3outline, cx, cy - 18.0, 0.0);
    ui::UiTextOptions popts;
    popts.family = ap.fontFamily.main;
    popts.sizePx = ap.fontSize.normal;
    popts.weight = 450;
    popts.align = ui::Align::Center;
    ui::drawUiText(cr,
                   wantDone ? "Finished tasks will go here" : "Nothing here!",
                   ap.m3.m3outline, Rect{listR.x, cy + 20.0, listR.w, 22.0},
                   popts);
  } else {
    cairo_save(cr);
    cairo_rectangle(cr, listR.x, listR.y, listR.w, listR.h);
    cairo_clip(cr);
    double ty = listR.y - vs.todoScrollY;
    for (size_t idx = 0; idx < tasks.size(); ++idx) {
      const auto &t = tasks[idx];
      Rect crRect{listR.x, ty, listR.w, t.h};
      if (crRect.y + crRect.h >= listR.y && crRect.y <= listR.y + listR.h) {
        lui::drawRoundedRect(cr, crRect.x, crRect.y, crRect.w, crRect.h,
                             ap.rounding.small, ap.colors.colLayer2);
        ui::UiTextOptions topts;
        topts.family = ap.fontFamily.main;
        topts.sizePx = ap.fontSize.small;
        topts.weight = 450;
        topts.wrap = true;
        topts.maxLines = 8;
        ui::drawUiText(cr, t.item->content, ap.colors.colOnLayer1,
                       Rect{crRect.x + 10.0, crRect.y + 8.0, listR.w - 20.0,
                            t.textH + 4.0},
                       topts);

        Rect delR{crRect.x + crRect.w - 36.0, crRect.y + crRect.h - 32.0, 26.0,
                  26.0};
        Rect doneR{delR.x - 30.0, delR.y, 26.0, 26.0};
        int doneAid = kAnimTodoDoneBase + static_cast<int>(idx % 50);
        int delAid = kAnimTodoDelBase + static_cast<int>(idx % 50);
        double dh = vs.hoverAnims.hover(doneAid);
        double xh = vs.hoverAnims.hover(delAid);
        if (dh > 0.01) {
          lui::drawRoundedRect(
              cr, doneR.x, doneR.y, 26.0, 26.0, 13.0,
              ap.colors.colLayer3Hover.withAlpha(ap.colors.colLayer3Hover.a *
                                                 dh));
        }
        if (xh > 0.01) {
          lui::drawRoundedRect(
              cr, delR.x, delR.y, 26.0, 26.0, 13.0,
              ap.colors.colLayer3Hover.withAlpha(ap.colors.colLayer3Hover.a *
                                                 xh));
        }
        ui::drawSymbol(cr, t.item->done ? "remove_done" : "check", 19.0,
                       ap.colors.colOnLayer1, doneR.x + 13.0, doneR.y + 13.0,
                       0.0);
        ui::drawSymbol(cr, "delete_forever", 19.0, ap.colors.colOnLayer1,
                       delR.x + 13.0, delR.y + 13.0, 0.0);
        pushHit(vs, SrHitKind::TodoToggleDone, doneR, t.origIdx, "", doneAid);
        pushHit(vs, SrHitKind::TodoDelete, delR, t.origIdx, "", delAid);
      }
      ty += t.h + 5.0;
    }
    cairo_restore(cr);
  }

  // FAB (48x48 bottom right)
  double fabH = vs.hoverAnims.hover(kAnimTodoFab);
  double fabP = vs.hoverAnims.press(kAnimTodoFab);
  Rect fabR{area.x + area.w - 14.0 - 48.0, area.y + area.h - 14.0 - 48.0, 48.0,
            48.0};
  lui::drawSoftShadow(cr, fabR.x, fabR.y, fabR.w, fabR.h, 16.0,
                      ap.colors.colShadow, 8.0 + fabH * 2.0, 2.0);
  Color fabBg =
      stateBg(ap.colors.colPrimaryContainer, ap.colors.colPrimaryContainerHover,
              ap.colors.colPrimaryContainerActive, fabH, fabP);
  lui::drawRoundedRect(cr, fabR.x, fabR.y, fabR.w, fabR.h, 16.0 - fabP * 4.0,
                       fabBg);
  ui::drawSymbol(cr, "add", 24.0, ap.colors.colOnPrimaryContainer,
                 fabR.x + 24.0, fabR.y + 24.0, 0.0);
  pushHit(vs, SrHitKind::TodoFab, fabR, -1, "", kAnimTodoFab);

  // Add Task modal overlay (animated scrim + M3E spring scale)
  double mfRaw = vs.useLiveAnims
                     ? vs.todoModalFrac
                     : (vs.showTodoAddDialog ? 1.0 : vs.todoModalFrac);
  double mfAlpha = std::clamp(mfRaw, 0.0, 1.0);
  double mfSpatial = std::clamp(mfRaw, 0.0, 1.08);
  if (mfAlpha > 0.01) {
    lui::drawRoundedRect(
        cr, area.x, area.y, area.w, area.h, ap.rounding.small,
        ap.colors.colScrim.withAlpha(ap.colors.colScrim.a * mfAlpha));
    double mw = area.w - 32.0;
    double mh = 158.0;
    double sc = 0.94 + 0.06 * mfSpatial;
    Rect dlg{area.x + 16.0, area.y + (area.h - mh) * 0.5, mw, mh};
    cairo_save(cr);
    cairo_translate(cr, dlg.x + dlg.w * 0.5, dlg.y + dlg.h * 0.5);
    cairo_scale(cr, sc, sc);
    cairo_translate(cr, -(dlg.x + dlg.w * 0.5), -(dlg.y + dlg.h * 0.5));
    cairo_push_group(cr);
    lui::drawRoundedRect(cr, dlg.x, dlg.y, dlg.w, dlg.h, ap.rounding.normal,
                         ap.m3.m3surfaceContainerHigh);

    ui::UiTextOptions hOpts;
    hOpts.family = ap.fontFamily.main;
    hOpts.sizePx = ap.fontSize.larger;
    hOpts.weight = 500;
    ui::drawUiText(cr, "Add task", ap.m3.m3onSurface,
                   Rect{dlg.x + 16.0, dlg.y + 14.0, dlg.w - 32.0, 24.0}, hOpts);

    Rect inpR{dlg.x + 16.0, dlg.y + 52.0, dlg.w - 32.0, 42.0};
    lui::drawRoundedRect(cr, inpR.x, inpR.y, inpR.w, inpR.h,
                         ap.rounding.verysmall, Color{0, 0, 0, 0},
                         ap.colors.colPrimary, 2.0);
    std::string txt = vs.todoInput.text();
    ui::UiTextOptions iOpts;
    iOpts.family = ap.fontFamily.main;
    iOpts.sizePx = ap.fontSize.small;
    iOpts.weight = 450;
    ui::drawUiText(cr, txt.empty() ? "Task description" : txt,
                   txt.empty() ? ap.m3.m3outline : ap.m3.m3onSurface,
                   Rect{inpR.x + 10.0, inpR.y, inpR.w - 20.0, inpR.h}, iOpts);
    pushHit(vs, SrHitKind::TodoModalInput, inpR);

    Rect addR{dlg.x + dlg.w - 16.0 - 74.0, dlg.y + dlg.h - 16.0 - 34.0, 74.0,
              34.0};
    Rect cancelR{addR.x - 8.0 - 78.0, addR.y, 78.0, 34.0};
    Color canBg = stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer3Hover,
                          ap.colors.colLayer3Active,
                          vs.hoverAnims.hover(kAnimTodoCancel),
                          vs.hoverAnims.press(kAnimTodoCancel));
    if (canBg.a > 0.001)
      lui::drawRoundedRect(cr, cancelR.x, cancelR.y, cancelR.w, cancelR.h, 17.0,
                           canBg);
    Color addBg = txt.empty()
                      ? ap.colors.colLayer2
                      : stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                                ap.colors.colPrimaryActive,
                                vs.hoverAnims.hover(kAnimTodoAdd),
                                vs.hoverAnims.press(kAnimTodoAdd));
    lui::drawRoundedRect(cr, addR.x, addR.y, addR.w, addR.h, 17.0, addBg);
    ui::UiTextOptions bOpts;
    bOpts.family = ap.fontFamily.main;
    bOpts.sizePx = ap.fontSize.small;
    bOpts.weight = 500;
    bOpts.align = ui::Align::Center;
    ui::drawUiText(cr, "Cancel", ap.colors.colPrimary, cancelR, bOpts);
    ui::drawUiText(cr, "Add",
                   txt.empty() ? ap.colors.colSubtext : ap.colors.colOnPrimary,
                   addR, bOpts);
    pushHit(vs, SrHitKind::TodoModalCancel, cancelR, -1, "", kAnimTodoCancel);
    pushHit(vs, SrHitKind::TodoModalAdd, addR, -1, "", kAnimTodoAdd);
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, mfAlpha);
    cairo_restore(cr);
  }
}

void drawTimerTab(cairo_t *cr, const BarServices &svc, const Rect &area,
                  SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  const auto &tm = svc.timers.state();

  Rect tabBarR{area.x, area.y + 8.0, area.w - 10.0, 42.0};
  std::vector<ui::TabBarItem> tabs = {{"search_activity", "Pomodoro"},
                                      {"timer", "Stopwatch"}};
  std::vector<double> hovers = {vs.hoverAnims.hover(kAnimTimerTabBase + 0),
                                vs.hoverAnims.hover(kAnimTimerTabBase + 1)};
  double idx1 = (vs.timerTabIdx1 >= 0.0) ? vs.timerTabIdx1
                                         : static_cast<double>(vs.timerTab);
  double idx2 = (vs.timerTabIdx2 >= 0.0) ? vs.timerTabIdx2
                                         : static_cast<double>(vs.timerTab);
  ui::drawSecondaryTabBar(cr, ap, tabBarR, tabs, idx1, idx2, vs.timerTab,
                          hovers);
  double tw = tabBarR.w * 0.5;
  pushHit(vs, SrHitKind::TimerTab, Rect{tabBarR.x, tabBarR.y, tw, tabBarR.h}, 0,
          "", kAnimTimerTabBase + 0);
  pushHit(vs, SrHitKind::TimerTab,
          Rect{tabBarR.x + tw, tabBarR.y, tw, tabBarR.h}, 1, "",
          kAnimTimerTabBase + 1);

  Rect body{area.x, tabBarR.y + tabBarR.h + 12.0, area.w - 10.0,
            std::max(0.0, area.y + area.h - (tabBarR.y + tabBarR.h + 16.0))};
  double cx = body.x + body.w * 0.5;

  if (vs.timerTab == 0) {
    double circleSz = std::min(196.0, body.h - 60.0);
    double cy = body.y + circleSz * 0.5 + 8.0;
    double dur = std::max(1, tm.pomodoroLapDuration());
    double frac = std::clamp(tm.pomodoroSecondsLeft / dur, 0.0, 1.0);
    ui::drawCircularProgress(cr, cx, cy, circleSz, 8.0, frac,
                             ap.colors.colPrimary,
                             ap.colors.colSecondaryContainer);

    ui::UiTextOptions timeOpts;
    timeOpts.family = ap.fontFamily.numbers;
    timeOpts.sizePx = 40.0;
    timeOpts.weight = 450;
    timeOpts.width = 0;
    timeOpts.align = ui::Align::Center;
    timeOpts.elideRight = false;
    ui::drawUiText(cr, formatMmSs(tm.pomodoroSecondsLeft), ap.m3.m3onSurface,
                   Rect{cx - 80.0, cy - 32.0, 160.0, 44.0}, timeOpts);

    const char *phase = tm.pomodoroLongBreak ? "Long break"
                        : tm.pomodoroBreak   ? "Break"
                                             : "Focus";
    ui::UiTextOptions phOpts;
    phOpts.family = ap.fontFamily.main;
    phOpts.sizePx = ap.fontSize.normal;
    phOpts.weight = 450;
    phOpts.align = ui::Align::Center;
    ui::drawUiText(cr, phase, ap.colors.colSubtext,
                   Rect{cx - 70.0, cy + 12.0, 140.0, 22.0}, phOpts);

    Rect badgeR{cx + circleSz * 0.5 - 38.0, cy + circleSz * 0.5 - 38.0, 36.0,
                36.0};
    lui::drawRoundedRect(cr, badgeR.x, badgeR.y, 36.0, 36.0, 18.0,
                         ap.colors.colLayer2);
    ui::UiTextOptions cyOpts;
    cyOpts.family = ap.fontFamily.main;
    cyOpts.sizePx = ap.fontSize.normal;
    cyOpts.weight = 500;
    cyOpts.align = ui::Align::Center;
    ui::drawUiText(cr, std::to_string(tm.pomodoroCycle + 1),
                   ap.colors.colOnLayer2, badgeR, cyOpts);

    double btnW = 90.0, btnH = 35.0;
    double by = body.y + body.h - btnH - 8.0;
    Rect startR{cx - btnW - 5.0, by, btnW, btnH};
    Rect resetR{cx + 5.0, by, btnW, btnH};

    bool running = tm.pomodoroRunning;
    std::string startLbl =
        running ? "Pause"
                : (tm.pomodoroSecondsLeft == tm.focusTime ? "Start" : "Resume");
    Color sBg =
        running ? stateBg(ap.colors.colSecondaryContainer,
                          ap.colors.colSecondaryContainerHover,
                          ap.colors.colSecondaryContainerActive,
                          vs.hoverAnims.hover(kAnimPomoStart),
                          vs.hoverAnims.press(kAnimPomoStart))
                : stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                          ap.colors.colPrimaryActive,
                          vs.hoverAnims.hover(kAnimPomoStart),
                          vs.hoverAnims.press(kAnimPomoStart));
    lui::drawRoundedRect(cr, startR.x, startR.y, btnW, btnH, btnH * 0.5, sBg);
    ui::UiTextOptions bOpts;
    bOpts.family = ap.fontFamily.main;
    bOpts.sizePx = ap.fontSize.normal;
    bOpts.weight = 500;
    bOpts.align = ui::Align::Center;
    ui::drawUiText(cr, startLbl,
                   running ? ap.colors.colOnSecondaryContainer
                           : ap.colors.colOnPrimary,
                   startR, bOpts);
    pushHit(vs, SrHitKind::PomodoroToggle, startR, -1, "", kAnimPomoStart);

    bool canReset = (tm.pomodoroSecondsLeft < dur) || tm.pomodoroCycle > 0 ||
                    tm.pomodoroBreak;
    Color rBg = stateBg(ap.colors.colErrorContainer,
                        ap.colors.colErrorContainerHover,
                        ap.colors.colErrorContainerActive,
                        vs.hoverAnims.hover(kAnimPomoReset),
                        vs.hoverAnims.press(kAnimPomoReset));
    lui::drawRoundedRect(cr, resetR.x, resetR.y, btnW, btnH, btnH * 0.5,
                         rBg.withAlpha(canReset ? 1.0 : 0.45));
    ui::drawUiText(cr, "Reset",
                   ap.colors.colOnErrorContainer.withAlpha(canReset ? 1.0
                                                                    : 0.45),
                   resetR, bOpts);
    pushHit(vs, SrHitKind::PomodoroReset, resetR, -1, "", kAnimPomoReset);
  } else {
    bool hasLaps = !tm.stopwatchLaps.empty();
    double btnW = 90.0, btnH = 35.0;
    double by = body.y + body.h - btnH - 8.0;
    double elapsedY =
        hasLaps ? (body.y + 8.0) : (body.y + (body.h - btnH) * 0.5 - 30.0);

    std::string mainTime = formatStopwatchMmSs(tm.stopwatchTime);
    std::string subCs = formatCentis(tm.stopwatchTime);
    double mw = ui::measureUiText(cr, mainTime, ap.fontFamily.numbers, 40.0,
                                  450, 0)
                    .x;
    double cw = ui::measureUiText(cr, ":" + subCs, ap.fontFamily.numbers, 26.0,
                                  450, 0)
                    .x;
    double startX = cx - (mw + cw) * 0.5;
    ui::UiTextOptions tOpts;
    tOpts.family = ap.fontFamily.numbers;
    tOpts.sizePx = 40.0;
    tOpts.weight = 450;
    tOpts.width = 0;
    tOpts.elideRight = false;
    ui::drawUiText(cr, mainTime, ap.m3.m3onSurface,
                   Rect{startX, elapsedY, mw + 4.0, 48.0}, tOpts);
    tOpts.sizePx = 24.0;
    ui::drawUiText(cr, ":" + subCs, ap.colors.colSubtext,
                   Rect{startX + mw + 2.0, elapsedY + 12.0, cw + 4.0, 34.0},
                   tOpts);

    if (hasLaps) {
      Rect lapR{body.x + 8.0, elapsedY + 56.0, body.w - 16.0,
                std::max(0.0, by - (elapsedY + 68.0))};
      vs.lapListRect = lapR;
      double totalH = tm.stopwatchLaps.size() * 34.0;
      vs.lapMaxScroll = std::max(0.0, totalH - lapR.h);
      vs.lapScrollY = std::clamp(vs.lapScrollY, 0.0, vs.lapMaxScroll);
      cairo_save(cr);
      cairo_rectangle(cr, lapR.x, lapR.y, lapR.w, lapR.h);
      cairo_clip(cr);
      double ly = lapR.y - vs.lapScrollY;
      for (int i = static_cast<int>(tm.stopwatchLaps.size()) - 1; i >= 0;
           --i) {
        int64_t val = tm.stopwatchLaps[i];
        int64_t prev = (i > 0) ? tm.stopwatchLaps[i - 1] : 0;
        Rect row{lapR.x, ly, lapR.w, 30.0};
        lui::drawRoundedRect(cr, row.x, row.y, row.w, row.h, ap.rounding.small,
                             ap.colors.colLayer2);
        ui::UiTextOptions lopts;
        lopts.family = ap.fontFamily.numbers;
        lopts.sizePx = ap.fontSize.small;
        lopts.weight = 450;
        lopts.width = 0;
        ui::drawUiText(cr, std::to_string(i + 1) + ".", ap.colors.colSubtext,
                       Rect{row.x + 10.0, row.y, 30.0, row.h}, lopts);
        ui::drawUiText(cr, formatStopwatchMmSs(val) + "." + formatCentis(val),
                       ap.colors.colOnLayer1,
                       Rect{row.x + 42.0, row.y, 110.0, row.h}, lopts);
        lopts.sizePx = ap.fontSize.smaller;
        lopts.align = ui::Align::Right;
        ui::drawUiText(cr, formatLapDelta(val - prev), ap.colors.colPrimary,
                       Rect{row.x + row.w - 92.0, row.y, 82.0, row.h}, lopts);
        ly += 34.0;
      }
      cairo_restore(cr);
    }

    Rect startR{cx - btnW - 4.0, by, btnW, btnH};
    Rect secR{cx + 4.0, by, btnW, btnH};
    bool running = tm.stopwatchRunning;
    std::string startLbl =
        running ? "Pause" : (tm.stopwatchTime == 0 ? "Start" : "Resume");
    Color sBg =
        running ? stateBg(ap.colors.colSecondaryContainer,
                          ap.colors.colSecondaryContainerHover,
                          ap.colors.colSecondaryContainerActive,
                          vs.hoverAnims.hover(kAnimSwStart),
                          vs.hoverAnims.press(kAnimSwStart))
                : stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                          ap.colors.colPrimaryActive,
                          vs.hoverAnims.hover(kAnimSwStart),
                          vs.hoverAnims.press(kAnimSwStart));
    lui::drawRoundedRect(cr, startR.x, startR.y, btnW, btnH, btnH * 0.5, sBg);
    ui::UiTextOptions bOpts;
    bOpts.family = ap.fontFamily.main;
    bOpts.sizePx = ap.fontSize.normal;
    bOpts.weight = 500;
    bOpts.align = ui::Align::Center;
    ui::drawUiText(cr, startLbl,
                   running ? ap.colors.colOnSecondaryContainer
                           : ap.colors.colOnPrimary,
                   startR, bOpts);
    pushHit(vs, SrHitKind::StopwatchToggle, startR, -1, "", kAnimSwStart);

    bool canSec = tm.stopwatchTime > 0 || !tm.stopwatchLaps.empty();
    Color secBg = running ? stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                                    ap.colors.colLayer2Active,
                                    vs.hoverAnims.hover(kAnimSwSec),
                                    vs.hoverAnims.press(kAnimSwSec))
                          : stateBg(ap.colors.colErrorContainer,
                                    ap.colors.colErrorContainerHover,
                                    ap.colors.colErrorContainerActive,
                                    vs.hoverAnims.hover(kAnimSwSec),
                                    vs.hoverAnims.press(kAnimSwSec));
    Color secFg =
        running ? ap.colors.colOnLayer2 : ap.colors.colOnErrorContainer;
    lui::drawRoundedRect(cr, secR.x, secR.y, btnW, btnH, btnH * 0.5,
                         secBg.withAlpha(canSec || running ? 1.0 : 0.45));
    ui::drawUiText(cr, running ? "Lap" : "Reset",
                   secFg.withAlpha(canSec || running ? 1.0 : 0.45), secR,
                   bOpts);
    pushHit(vs, SrHitKind::StopwatchSecondary, secR, -1, "", kAnimSwSec);
  }
}

void drawBottomWidgetGroup(cairo_t *cr, const BarServices &svc,
                           const Rect &area, SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  vs.bottomCardRect = area;

  cairo_save(cr);
  lui::roundedRectPath(cr, area.x, area.y, area.w, area.h, ap.rounding.normal);
  lui::setColor(cr, ap.colors.colLayer1);
  cairo_fill_preserve(cr);
  cairo_clip(cr);

  if (area.h < 90.0) {
    // Collapsed bar (smoothly visible when animating toward 54px)
    double alpha = std::clamp((90.0 - area.h) / 36.0, 0.0, 1.0);
    if (vs.bottomCollapsed)
      alpha = std::max(alpha, 0.9);
    Rect expBtn{area.x + 10.0, area.y + (area.h - 34.0) * 0.5, 34.0, 34.0};
    Color ebBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                         ap.colors.colLayer2Active,
                         vs.hoverAnims.hover(kAnimBottomCollapse),
                         vs.hoverAnims.press(kAnimBottomCollapse));
    lui::drawRoundedRect(cr, expBtn.x, expBtn.y, 34.0, 34.0, 17.0,
                         ebBg.withAlpha(ebBg.a * alpha));
    ui::drawSymbol(cr, "keyboard_arrow_up", 20.0,
                   ap.colors.colOnLayer1.withAlpha(alpha), expBtn.x + 17.0,
                   expBtn.y + 17.0, 0.0);
    pushHit(vs, SrHitKind::BottomCollapse, expBtn, -1, "", kAnimBottomCollapse);

    std::tm tm = svc.state.currentLocalTime();
    std::string dateStr =
        formatTimeFromQtPattern(tm, svc.cfg.config().dateFormat);
    std::string txt = dateStr + "   •   " +
                      std::to_string(svc.todo.unfinishedCount()) + " tasks";
    ui::UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.large;
    topts.weight = 450;
    topts.alpha = alpha;
    ui::drawUiText(cr, txt, ap.colors.colOnLayer1,
                   Rect{expBtn.x + 48.0, area.y, area.w - 68.0, area.h}, topts);
    cairo_restore(cr);
    return;
  }

  // Exact NavigationRailButton.qml geometry (baseSize=56, baseHighlightHeight=32)
  // Match BottomWidgetGroup.qml leftMargin (10 + 5 ≈ 14) so "Calendar" has breathing room
  double railX = area.x + 14.0;
  double railW = 56.0;

  Rect colBtn{railX + 11.0, area.y + 10.0, 34.0, 34.0};
  Color cBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                      ap.colors.colLayer2Active,
                      vs.hoverAnims.hover(kAnimBottomCollapse),
                      vs.hoverAnims.press(kAnimBottomCollapse));
  lui::drawRoundedRect(cr, colBtn.x, colBtn.y, 34.0, 34.0, 17.0, cBg);
  ui::drawSymbol(cr, "keyboard_arrow_down", 20.0, ap.colors.colOnLayer1,
                 colBtn.x + 17.0, colBtn.y + 17.0, 0.0);
  pushHit(vs, SrHitKind::BottomCollapse, colBtn, -1, "", kAnimBottomCollapse);

  Rect fullBtn{railX + 11.0, area.y + 50.0, 34.0, 34.0};
  Color fBg = vs.bottomExpanded
                  ? stateBg(ap.colors.colSecondaryContainer,
                            ap.colors.colSecondaryContainerHover,
                            ap.colors.colSecondaryContainerActive,
                            vs.hoverAnims.hover(kAnimBottomExpand),
                            vs.hoverAnims.press(kAnimBottomExpand))
                  : stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                            ap.colors.colLayer2Active,
                            vs.hoverAnims.hover(kAnimBottomExpand),
                            vs.hoverAnims.press(kAnimBottomExpand));
  lui::drawRoundedRect(cr, fullBtn.x, fullBtn.y, 34.0, 34.0, 17.0, fBg);
  ui::drawSymbol(cr, vs.bottomExpanded ? "close_fullscreen" : "open_in_full",
                 16.0,
                 vs.bottomExpanded ? ap.colors.colOnSecondaryContainer
                                   : ap.colors.colOnLayer1,
                 fullBtn.x + 17.0, fullBtn.y + 17.0, 0.0);
  pushHit(vs, SrHitKind::BottomExpand, fullBtn, -1, "", kAnimBottomExpand);

  // Exact labels & pixelSize=14 from BottomWidgetGroup.qml + NavigationRailButton.qml
  struct RailTab {
    const char *icon;
    const char *name;
  };
  const RailTab railTabs[3] = {
      {"calendar_month", "Calendar"},
      {"done_outline", "To Do"},
      {"schedule", "Timer"},
  };
  double itemH = 56.0;
  double pillH = 32.0;
  double totalRailH = 3.0 * itemH;
  double railStartY =
      std::max(area.y + 92.0, area.y + (area.h - totalRailH) * 0.5 + 18.0);

  // Sliding active indicator pill (NavigationRailTabArray.qml)
  double railIdx = (vs.railIndicatorIdx >= 0.0)
                       ? vs.railIndicatorIdx
                       : static_cast<double>(vs.bottomTab);
  double indY = railStartY + railIdx * itemH + 4.0;
  lui::drawRoundedRect(cr, railX, indY, railW, pillH, pillH * 0.5,
                       ap.colors.colSecondaryContainer);

  for (int i = 0; i < 3; ++i) {
    bool active = (vs.bottomTab == i);
    int aid = kAnimRailBase + i;
    double hov = vs.hoverAnims.hover(aid);
    double press = vs.hoverAnims.press(aid);
    Rect tr{railX, railStartY + i * itemH, railW, itemH};
    Rect pillR{railX, tr.y + 4.0, railW, pillH};
    if (!active && hov > 0.01) {
      Color hBg = stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer1Hover,
                          ap.colors.colLayer1Active, hov, press);
      lui::drawRoundedRect(cr, pillR.x, pillR.y, pillR.w, pillR.h, pillH * 0.5,
                           hBg);
    }
    ui::drawSymbol(cr, railTabs[i].icon, 24.0,
                   active ? ap.m3.m3onSecondaryContainer
                          : ap.colors.colOnLayer1,
                   pillR.x + pillR.w * 0.5, pillR.y + pillR.h * 0.5,
                   active ? 1.0 : 0.0,
                   (active || hov > 0.5) ? 550 : 380);
    ui::UiTextOptions lopts;
    lopts.family = ap.fontFamily.main;
    lopts.sizePx = 14.0;
    lopts.weight = 450;
    lopts.align = ui::Align::Center;
    lopts.elideRight = false;
    ui::drawUiText(cr, railTabs[i].name, ap.colors.colOnLayer1,
                   Rect{tr.x - 6.0, pillR.y + pillR.h + 2.0, tr.w + 12.0, 18.0},
                   lopts);
    pushHit(vs, SrHitKind::BottomRailTab, tr, i, "", aid);
  }

  // Right content area (with TabSwitchAnim slide + fade)
  Rect content{area.x + 78.0, area.y, area.w - 78.0, area.h};
  cairo_save(cr);
  if (std::abs(vs.bottomTabSlideY) > 0.1)
    cairo_translate(cr, 0.0, vs.bottomTabSlideY);
  bool useGroup = (vs.bottomTabFade < 0.999);
  if (useGroup)
    cairo_push_group(cr);
  if (vs.bottomTab == 0)
    drawCalendarTab(cr, svc, content, vs);
  else if (vs.bottomTab == 1)
    drawTodoTab(cr, svc, content, vs);
  else
    drawTimerTab(cr, svc, content, vs);
  if (useGroup) {
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, std::clamp(vs.bottomTabFade, 0.0, 1.0));
  }
  cairo_restore(cr);

  cairo_restore(cr);
}

std::string btDeviceMaterialIcon(const std::string &bluezIcon) {
  std::string low = toLowerCopy(bluezIcon);
  if (low.find("keyboard") != std::string::npos)
    return "keyboard";
  if (low.find("headphone") != std::string::npos ||
      low.find("headset") != std::string::npos)
    return "headphones";
  if (low.find("speaker") != std::string::npos ||
      low.find("audio-card") != std::string::npos)
    return "speaker";
  if (low.find("mouse") != std::string::npos)
    return "mouse";
  if (low.find("gaming") != std::string::npos ||
      low.find("joystick") != std::string::npos)
    return "sports_esports";
  if (low.find("phone") != std::string::npos)
    return "smartphone";
  if (low.find("computer") != std::string::npos ||
      low.find("laptop") != std::string::npos)
    return "computer";
  if (low.find("watch") != std::string::npos ||
      low.find("wearable") != std::string::npos)
    return "watch";
  return "bluetooth";
}

std::string wifiSignalMaterialIcon(int strength) {
  if (strength >= 75)
    return "signal_wifi_4_bar";
  if (strength >= 50)
    return "network_wifi_3_bar";
  if (strength >= 25)
    return "network_wifi_2_bar";
  return "network_wifi_1_bar";
}

size_t utf8CodepointCount(const std::string &s, size_t maxBytes) {
  size_t lim = std::min(s.size(), maxBytes);
  size_t count = 0;
  for (size_t i = 0; i < lim; ++i) {
    if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80)
      ++count;
  }
  return count;
}

std::string makeBulletMask(size_t n) {
  std::string out;
  out.reserve(n * 3);
  for (size_t i = 0; i < n; ++i)
    out += "\xE2\x80\xA2"; // •
  return out;
}

inline uint64_t hashCombine(uint64_t h, uint64_t v) {
  h ^= v;
  h *= 1099511628211ULL;
  return h;
}

inline uint64_t hashStr(uint64_t h, const std::string &s) {
  h = hashCombine(h, s.size());
  for (unsigned char c : s)
    h = hashCombine(h, c);
  return h;
}

inline uint64_t hashDouble(uint64_t h, double v) {
  int64_t q = static_cast<int64_t>(std::llround(v * 100.0));
  return hashCombine(h, static_cast<uint64_t>(q));
}

inline uint64_t hashColor(uint64_t h, const Color &c) {
  uint64_t r = static_cast<uint64_t>(std::llround(c.r * 255.0)) & 0xFF;
  uint64_t g = static_cast<uint64_t>(std::llround(c.g * 255.0)) & 0xFF;
  uint64_t b = static_cast<uint64_t>(std::llround(c.b * 255.0)) & 0xFF;
  uint64_t a = static_cast<uint64_t>(std::llround(c.a * 255.0)) & 0xFF;
  return hashCombine(h, (r << 24) | (g << 16) | (b << 8) | a);
}

void getEffectiveScale(cairo_t *cr, double &sx, double &sy) {
  double dsx = 1.0, dsy = 1.0;
  if (cairo_surface_t *target = cairo_get_target(cr))
    cairo_surface_get_device_scale(target, &dsx, &dsy);
  cairo_matrix_t ctm;
  cairo_get_matrix(cr, &ctm);
  sx = std::max(0.5, dsx * std::hypot(ctm.xx, ctm.yx));
  sy = std::max(0.5, dsy * std::hypot(ctm.xy, ctm.yy));
}

bool ensureCachedSurface(CachedCairoSurface &cache, double logicalW,
                         double logicalH, double sx, double sy) {
  int pw = std::max(1, static_cast<int>(std::ceil(logicalW * sx)));
  int ph = std::max(1, static_cast<int>(std::ceil(logicalH * sy)));
  if (cache.surface && cache.pixW == pw && cache.pixH == ph &&
      std::abs(cache.scaleX - sx) < 1e-4 &&
      std::abs(cache.scaleY - sy) < 1e-4) {
    cache.logicalW = logicalW;
    cache.logicalH = logicalH;
    return true;
  }
  cache.reset();
  cache.surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
  if (cairo_surface_status(cache.surface) != CAIRO_STATUS_SUCCESS) {
    cache.reset();
    return false;
  }
  cairo_surface_set_device_scale(cache.surface, sx, sy);
  cache.pixW = pw;
  cache.pixH = ph;
  cache.scaleX = sx;
  cache.scaleY = sy;
  cache.logicalW = logicalW;
  cache.logicalH = logicalH;
  return true;
}

uint64_t computeBackdropKey(const BarServices &svc, int winW, int winH,
                            double effSx, double effSy,
                            const SidebarRightViewState &vs) {
  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  uint64_t h = 14695981039346656037ULL;
  h = hashCombine(h, static_cast<uint64_t>(winW));
  h = hashCombine(h, static_cast<uint64_t>(winH));
  h = hashDouble(h, effSx);
  h = hashDouble(h, effSy);
  h = hashCombine(h, cfg.bottom ? 1 : 0);
  h = hashCombine(h, static_cast<uint64_t>(cfg.cornerStyle));
  h = hashStr(h, cfg.quickTogglesStyle);
  h = hashCombine(h, cfg.nightLightAutomatic ? 1 : 0);
  h = hashCombine(h, static_cast<uint64_t>(cfg.nightLightColorTemp));
  h = hashColor(h, ap.colors.colLayer0);
  h = hashColor(h, ap.colors.colLayer1);
  h = hashColor(h, ap.colors.colLayer2);
  h = hashColor(h, ap.colors.colPrimary);
  h = hashColor(h, ap.m3.m3surfaceContainerHigh);
  h = hashDouble(h, vs.slideOffsetX);
  h = hashCombine(h, vs.editMode ? 1 : 0);
  h = hashDouble(h, vs.editModeFrac);
  h = hashCombine(h, static_cast<uint64_t>(vs.bottomTab));
  h = hashCombine(h, vs.bottomCollapsed ? 1 : 0);
  h = hashCombine(h, vs.bottomExpanded ? 1 : 0);
  h = hashDouble(h, vs.bottomHeightPx);
  h = hashDouble(h, vs.centerOpacity);
  h = hashCombine(h, static_cast<uint64_t>(vs.calendarMonthShift));
  h = hashCombine(h, static_cast<uint64_t>(vs.todoTab));
  h = hashCombine(h, static_cast<uint64_t>(vs.timerTab));
  h = hashDouble(h, vs.notifScrollY);
  h = hashDouble(h, vs.todoScrollY);
  h = hashDouble(h, vs.lapScrollY);
  h = hashCombine(h, svc.notifications.silent() ? 1 : 0);
  uint64_t notifExpXor = 0;
  for (const auto &[app, exp] : vs.notifGroupExpanded) {
    uint64_t eh = hashCombine(hashStr(14695981039346656037ULL, app), exp ? 1 : 0);
    notifExpXor ^= eh;
  }
  for (const auto &[app, anim] : vs.notifGroupExpandAnim) {
    uint64_t ah =
        hashDouble(hashStr(14695981039346656037ULL, app), anim.value());
    notifExpXor ^= (ah * 1099511628211ULL);
  }
  for (const auto &[id, exp] : vs.notifItemExpanded) {
    uint64_t eh = hashCombine(static_cast<uint64_t>(id), exp ? 1 : 0);
    notifExpXor ^= (eh * 14695981039346656037ULL);
  }
  for (const auto &[id, anim] : vs.notifItemExpandAnim) {
    uint64_t ah = hashDouble(static_cast<uint64_t>(id), anim.value());
    notifExpXor ^= (ah * 1099511628211ULL);
  }
  h = hashCombine(h, notifExpXor);
  const auto &notifs = svc.notifications.list();
  h = hashCombine(h, notifs.size());
  for (const auto &n : notifs) {
    h = hashCombine(h, static_cast<uint64_t>(n.id));
    h = hashStr(h, n.appName);
    h = hashStr(h, n.summary);
    h = hashStr(h, n.body);
  }
  const auto &au = svc.audio.state();
  h = hashDouble(h, au.sinkVolume);
  h = hashCombine(h, au.sinkMuted ? 1 : 0);
  h = hashDouble(h, au.sourceVolume);
  h = hashCombine(h, au.sourceMuted ? 1 : 0);
  const auto &br = svc.brightness.state();
  h = hashDouble(h, br.brightness);
  h = hashDouble(h, br.gamma);
  const auto &net = svc.network.state();
  h = hashCombine(h, net.wifiEnabled ? 1 : 0);
  h = hashCombine(h, net.wifi ? 1 : 0);
  h = hashStr(h, net.networkName);
  h = hashCombine(h, static_cast<uint64_t>(net.networkStrength));
  h = hashCombine(h, net.ethernet ? 1 : 0);
  const auto &bt = svc.bluetooth.state();
  h = hashCombine(h, bt.enabled ? 1 : 0);
  h = hashCombine(h, bt.connected ? 1 : 0);
  h = hashStr(h, bt.firstActiveDeviceName);
  const auto &bat = svc.battery.state();
  h = hashDouble(h, bat.percentage);
  h = hashCombine(h, bat.isCharging ? 1 : 0);
  const auto &todos = svc.todo.items();
  h = hashCombine(h, todos.size());
  for (const auto &t : todos) {
    h = hashCombine(h, t.done ? 1 : 0);
    h = hashStr(h, t.content);
  }
  const auto &tm = svc.timers.state();
  h = hashCombine(h, tm.pomodoroRunning ? 1 : 0);
  h = hashCombine(h, static_cast<uint64_t>(tm.pomodoroSecondsLeft));
  h = hashCombine(h, tm.stopwatchRunning ? 1 : 0);
  h = hashCombine(h, static_cast<uint64_t>(tm.stopwatchTime / 10));
  bool sourceTileHidden =
      (vs.dialogOriginRect.w > 1.0 && !vs.dialogOriginType.empty() &&
       (vs.activeDialog != RightDialogKind::None || vs.dialogFrac > 0.01));
  h = hashCombine(h, sourceTileHidden ? 1 : 0);
  if (sourceTileHidden)
    h = hashStr(h, vs.dialogOriginType);
  return h;
}

uint64_t computeDialogContentKey(const BarServices &svc, const Rect &dlg,
                                 RightDialogKind kind, double effSx,
                                 double effSy, const SidebarRightViewState &vs,
                                 uint64_t nowMs) {
  const auto &ap = svc.cfg.appearance();
  uint64_t h = 14695981039346656037ULL;
  h = hashCombine(h, static_cast<uint64_t>(kind));
  h = hashDouble(h, dlg.w);
  h = hashDouble(h, dlg.h);
  h = hashDouble(h, effSx);
  h = hashDouble(h, effSy);
  h = hashColor(h, ap.colors.colPrimary);
  h = hashColor(h, ap.m3.m3surfaceContainerHigh);
  h = hashColor(h, ap.m3.m3onSurface);
  h = hashDouble(h, vs.dialogScrollY);
  h = hashStr(h, vs.dialogExpandedKey);
  h = hashCombine(h, vs.wifiPassVisible ? 1 : 0);
  h = hashCombine(h, vs.wifiPassFocused ? 1 : 0);
  h = hashCombine(h, vs.wifiForcePasswordEntry ? 1 : 0);
  h = hashStr(h, vs.wifiPassInput.text());
  if (kind == RightDialogKind::Wifi && vs.wifiPassFocused) {
    h = hashCombine(h, (nowMs == 0 || (nowMs / 530) % 2 == 0) ? 1 : 0);
  }
  int hid = vs.hoverAnims.hoveredId();
  int pid = vs.hoverAnims.pressedId();
  h = hashCombine(h, static_cast<uint64_t>(hid));
  h = hashCombine(h, static_cast<uint64_t>(pid));
  if (hid > 0)
    h = hashDouble(h, vs.hoverAnims.hover(hid));
  if (pid > 0)
    h = hashDouble(h, vs.hoverAnims.press(pid));
  for (const auto &[k, anim] : vs.dialogRowExpandAnim) {
    if (anim.running() || anim.value() > 0.001) {
      h = hashStr(h, k);
      h = hashDouble(h, anim.value());
    }
  }
  switch (kind) {
  case RightDialogKind::Wifi: {
    const auto &ns = svc.network.state();
    h = hashCombine(h, ns.wifiEnabled ? 1 : 0);
    h = hashCombine(h, ns.wifiScanning ? 1 : 0);
    h = hashStr(h, ns.connectingSsid);
    h = hashStr(h, ns.lastErrorSsid);
    h = hashStr(h, ns.lastErrorMsg);
    h = hashCombine(h, ns.wifiNetworks.size());
    for (const auto &net : ns.wifiNetworks) {
      h = hashStr(h, net.ssid);
      h = hashCombine(h, static_cast<uint64_t>(net.strength));
      h = hashCombine(h, net.active ? 1 : 0);
      h = hashStr(h, net.security);
      h = hashCombine(h, net.saved ? 1 : 0);
    }
    break;
  }
  case RightDialogKind::Bluetooth: {
    const auto &bs = svc.bluetooth.state();
    h = hashCombine(h, bs.enabled ? 1 : 0);
    h = hashCombine(h, bs.discovering ? 1 : 0);
    h = hashStr(h, bs.busyDevicePath);
    h = hashCombine(h, bs.devices.size());
    for (const auto &dev : bs.devices) {
      h = hashStr(h, dev.path);
      h = hashStr(h, dev.name);
      h = hashCombine(h, dev.connected ? 1 : 0);
      h = hashCombine(h, dev.paired ? 1 : 0);
      h = hashCombine(h, static_cast<uint64_t>(dev.batteryPct));
    }
    break;
  }
  case RightDialogKind::AudioOutput:
  case RightDialogKind::AudioInput: {
    const auto &as = svc.audio.state();
    h = hashDouble(h, as.sinkVolume);
    h = hashCombine(h, as.sinkMuted ? 1 : 0);
    h = hashDouble(h, as.sourceVolume);
    h = hashCombine(h, as.sourceMuted ? 1 : 0);
    const auto &devs =
        (kind == RightDialogKind::AudioOutput) ? as.sinks : as.sources;
    h = hashCombine(h, devs.size());
    for (const auto &d : devs) {
      h = hashCombine(h, static_cast<uint64_t>(d.id));
      h = hashStr(h, d.name);
      h = hashDouble(h, d.volume);
      h = hashCombine(h, d.muted ? 1 : 0);
      h = hashCombine(h, d.isDefault ? 1 : 0);
    }
    const auto &streams = (kind == RightDialogKind::AudioOutput)
                              ? as.sinkStreams
                              : as.sourceStreams;
    h = hashCombine(h, streams.size());
    for (const auto &st : streams) {
      h = hashCombine(h, static_cast<uint64_t>(st.id));
      h = hashStr(h, st.name);
      h = hashDouble(h, st.volume);
      h = hashCombine(h, st.muted ? 1 : 0);
    }
    break;
  }
  case RightDialogKind::NightLight: {
    const auto &cfg = svc.cfg.config();
    const auto &br = svc.brightness.state();
    h = hashCombine(h, cfg.nightLightAutomatic ? 1 : 0);
    h = hashCombine(h, static_cast<uint64_t>(cfg.nightLightColorTemp));
    h = hashDouble(h, br.brightness);
    h = hashDouble(h, br.gamma);
    break;
  }
  case RightDialogKind::KdeConnect: {
    h = hashCombine(h, vs.kdeControlPc ? 1 : 0);
    break;
  }
  default:
    break;
  }
  return h;
}

void drawIndeterminateProgressBar(cairo_t *cr, const AppearancePalette &ap,
                                  double x, double y, double w, bool active,
                                  uint64_t nowMs, double alpha = 1.0) {
  double h = 4.0;
  lui::drawRoundedRect(cr, x, y, w, h, h * 0.5,
                       ap.m3.m3outlineVariant.withAlpha(0.55 * alpha));
  if (!active)
    return;
  cairo_save(cr);
  lui::roundedRectPath(cr, x, y, w, h, h * 0.5);
  cairo_clip(cr);
  double phase = (nowMs == 0)
                     ? 0.35
                     : std::fmod(static_cast<double>(nowMs) / 1600.0, 1.0);
  double s1 = phase * 1.35 - 0.35;
  double l1 = 0.28;
  double s2 = std::fmod(phase + 0.55, 1.0) * 1.25 - 0.25;
  double l2 = 0.18;
  lui::drawRoundedRect(cr, x + s1 * w, y, l1 * w, h, h * 0.5,
                       ap.colors.colPrimary.withAlpha(alpha));
  lui::drawRoundedRect(cr, x + s2 * w, y, l2 * w, h, h * 0.5,
                       ap.colors.colPrimary.withAlpha(alpha));
  cairo_restore(cr);
}

void drawActiveDialogContent(cairo_t *cr, const BarServices &svc,
                             const Rect &dlg, RightDialogKind kind,
                             SidebarRightViewState &vs, uint64_t nowMs,
                             bool skipIndeterminate) {
  const auto &ap = svc.cfg.appearance();
  bool isNetOrBt =
      (kind == RightDialogKind::Wifi || kind == RightDialogKind::Bluetooth);
  double pad = 20.0;
  std::string title;
  switch (kind) {
  case RightDialogKind::Wifi:
    title = "Wi-Fi networks";
    break;
  case RightDialogKind::Bluetooth:
    title = "Bluetooth devices";
    break;
  case RightDialogKind::AudioOutput:
    title = "Audio output";
    break;
  case RightDialogKind::AudioInput:
    title = "Audio input";
    break;
  case RightDialogKind::NightLight:
    title = "Eye protection";
    break;
  case RightDialogKind::KdeConnect:
    title = "KDE Connect";
    break;
  default:
    break;
  }

  Rect body{dlg.x + 12.0, dlg.y + 62.0, dlg.w - 24.0, dlg.h - 122.0};
  Rect footer{dlg.x + pad, dlg.y + dlg.h - 52.0, dlg.w - pad * 2.0, 38.0};

  if (isNetOrBt) {
    bool isWifi = (kind == RightDialogKind::Wifi);
    bool radioOn = isWifi ? svc.network.state().wifiEnabled
                          : svc.bluetooth.state().enabled;
    bool busyOrScan =
        isWifi ? (radioOn && (svc.network.state().wifiScanning ||
                              !svc.network.state().connectingSsid.empty()))
               : (radioOn && (svc.bluetooth.state().discovering ||
                              !svc.bluetooth.state().busyDevicePath.empty()));

    // Centered header (no divider line beneath)
    ui::UiTextOptions titleOpts;
    titleOpts.family = ap.fontFamily.title;
    titleOpts.sizePx = 22.0;
    titleOpts.weight = 500;
    titleOpts.align = ui::Align::Center;
    ui::drawUiText(cr, title, ap.m3.m3onSurface,
                   Rect{dlg.x + 52.0, dlg.y + 18.0, dlg.w - 104.0, 28.0},
                   titleOpts);

    Rect refR{dlg.x + dlg.w - 16.0 - 32.0, dlg.y + 16.0, 32.0, 32.0};
    Color refBg = stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer3Hover,
                          ap.colors.colLayer3Active,
                          vs.hoverAnims.hover(kAnimDialogRefresh),
                          vs.hoverAnims.press(kAnimDialogRefresh));
    if (refBg.a > 0.001)
      lui::drawRoundedRect(cr, refR.x, refR.y, refR.w, refR.h, 16.0, refBg);
    ui::drawSymbol(cr, "refresh", 18.0,
                   busyOrScan ? ap.colors.colPrimary : ap.colors.colSubtext,
                   refR.x + 16.0, refR.y + 16.0, 0.0);
    pushHit(vs, SrHitKind::DialogRefresh, refR, -1, "", kAnimDialogRefresh);

    std::string subText =
        !radioOn ? (isWifi ? "Wi-Fi is turned off" : "Bluetooth is turned off")
                 : (isWifi ? "Tap to connect or disconnect a network"
                           : "Tap to connect or disconnect a device");
    ui::UiTextOptions subOpts;
    subOpts.family = ap.fontFamily.main;
    subOpts.sizePx = 12.5;
    subOpts.weight = 400;
    subOpts.align = ui::Align::Center;
    ui::drawUiText(cr, subText, ap.colors.colSubtext,
                   Rect{dlg.x + 24.0, dlg.y + 49.0, dlg.w - 48.0, 18.0},
                   subOpts);

    if (!skipIndeterminate) {
      double barW = dlg.w * 0.56;
      drawIndeterminateProgressBar(cr, ap, dlg.x + (dlg.w - barW) * 0.5,
                                   dlg.y + 76.0, barW, busyOrScan, nowMs);
    }

    body = {dlg.x + 14.0, dlg.y + 94.0, dlg.w - 28.0, dlg.h - 166.0};
    footer = {dlg.x + 18.0, dlg.y + dlg.h - 54.0, dlg.w - 36.0, 38.0};
  } else {
    ui::UiTextOptions titleOpts;
    titleOpts.family = ap.fontFamily.title;
    titleOpts.sizePx = ap.fontSize.title;
    titleOpts.weight = 500;
    ui::drawUiText(cr, title, ap.m3.m3onSurface,
                   Rect{dlg.x + pad, dlg.y + 18.0, dlg.w - pad * 2.0, 30.0},
                   titleOpts);
    ui::drawDivider(cr, dlg.x, dlg.y + 56.0, dlg.w, false,
                    ap.colors.colOutlineVariant);
  }
  vs.dialogListRect = body;

  auto getRowExpFrac = [&](const std::string &key) {
    bool isExp = (vs.dialogExpandedKey == key);
    if (vs.useLiveAnims) {
      auto it = vs.dialogRowExpandAnim.find(key);
      if (it != vs.dialogRowExpandAnim.end())
        return std::clamp(it->second.value(), 0.0, 1.0);
    }
    return isExp ? 1.0 : 0.0;
  };

  if (kind == RightDialogKind::Wifi) {
    const auto &netState = svc.network.state();
    const auto &nets = netState.wifiNetworks;
    if (!netState.wifiEnabled) {
      vs.dialogMaxScroll = 0.0;
      double cx = body.x + body.w * 0.5;
      double cy = body.y + body.h * 0.5 - 12.0;
      ui::drawSymbol(cr, "wifi_off", 40.0, ap.colors.colSubtext, cx, cy - 16.0,
                     0.0);
      ui::UiTextOptions eopts;
      eopts.family = ap.fontFamily.main;
      eopts.sizePx = ap.fontSize.normal;
      eopts.align = ui::Align::Center;
      ui::drawUiText(cr, "Wi-Fi is turned off", ap.colors.colSubtext,
                     Rect{body.x, cy + 16.0, body.w, 22.0}, eopts);
    } else if (nets.empty()) {
      vs.dialogMaxScroll = 0.0;
      ui::UiTextOptions eopts;
      eopts.family = ap.fontFamily.main;
      eopts.sizePx = ap.fontSize.normal;
      eopts.align = ui::Align::Center;
      ui::drawUiText(cr,
                     netState.wifiScanning ? "Scanning for networks…"
                                           : "No Wi-Fi networks found",
                     ap.colors.colSubtext, body, eopts);
    } else {
      double cardGap = 6.0;
      double collapsedH = 60.0;
      auto needsPassFor = [&](const WifiAccessPoint &apInfo) {
        return !apInfo.active && !apInfo.security.empty() &&
               (!apInfo.saved ||
                (vs.dialogExpandedKey == apInfo.ssid &&
                 vs.wifiForcePasswordEntry) ||
                netState.lastErrorSsid == apInfo.ssid);
      };
      double totalH = 0.0;
      for (const auto &apInfo : nets) {
        double ef = getRowExpFrac(apInfo.ssid);
        bool np = needsPassFor(apInfo);
        bool hasErr = (netState.lastErrorSsid == apInfo.ssid &&
                       !netState.lastErrorMsg.empty());
        double extraH = np ? (hasErr ? 114.0 : 94.0) : 50.0;
        totalH += collapsedH + extraH * ef + cardGap;
      }
      if (totalH > 0.0)
        totalH -= cardGap;
      vs.dialogMaxScroll = std::max(0.0, totalH - body.h);
      vs.dialogScrollY = std::clamp(vs.dialogScrollY, 0.0, vs.dialogMaxScroll);

      cairo_save(cr);
      cairo_rectangle(cr, body.x, body.y, body.w, body.h);
      cairo_clip(cr);

      double iy = body.y - vs.dialogScrollY;
      for (size_t i = 0; i < nets.size(); ++i) {
        const auto &apInfo = nets[i];
        bool isExp = (vs.dialogExpandedKey == apInfo.ssid);
        double ef = getRowExpFrac(apInfo.ssid);
        bool np = needsPassFor(apInfo);
        bool hasErr = (netState.lastErrorSsid == apInfo.ssid &&
                       !netState.lastErrorMsg.empty());
        bool isBusy = (netState.connectingSsid == apInfo.ssid);
        double extraH = np ? (hasErr ? 114.0 : 94.0) : 50.0;
        double rowH = collapsedH + extraH * ef;
        Rect row{body.x, iy, body.w, rowH};

        if (row.y + row.h >= body.y - 4.0 &&
            row.y <= body.y + body.h + 4.0) {
          int aid = kAnimDialogRowBase + static_cast<int>(i % 50);
          double hov = vs.hoverAnims.hover(aid);
          double press = vs.hoverAnims.press(aid);
          Color hovBg = stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer3Hover,
                                ap.colors.colLayer3Active, hov, press);
          Color cardBg = Color::mix(ap.colors.colPrimaryContainer, hovBg, ef);
          double rad = 16.0 + 2.0 * ef;

          cairo_save(cr);
          lui::roundedRectPath(cr, row.x, row.y, row.w, row.h, rad);
          if (cardBg.a > 0.001) {
            lui::setColor(cr, cardBg);
            cairo_fill_preserve(cr);
          }
          cairo_clip(cr);

          // Left 36x36 circular icon badge
          bool highlighted = apInfo.active || apInfo.saved;
          Color badgeBg = highlighted ? ap.colors.colPrimary
                                      : ap.colors.colSecondaryContainer;
          Color badgeFg = highlighted ? ap.colors.colOnPrimary
                                      : ap.colors.colOnSecondaryContainer;
          lui::drawRoundedRect(cr, row.x + 12.0, row.y + 12.0, 36.0, 36.0, 18.0,
                               badgeBg);
          ui::drawSymbol(cr, wifiSignalMaterialIcon(apInfo.strength), 19.0,
                         badgeFg, row.x + 30.0, row.y + 30.0, 0.0);

          // SSID & subtitle
          Color titleCol = Color::mix(ap.colors.colOnPrimaryContainer,
                                      ap.colors.colOnLayer1, ef);
          Color subCol = Color::mix(
              ap.colors.colOnPrimaryContainer.withAlpha(0.85),
              ap.colors.colSubtext, ef);
          bool hasLock = !apInfo.security.empty();
          double textW = row.w - 60.0 - (hasLock ? 62.0 : 40.0);
          ui::UiTextOptions nopts;
          nopts.family = ap.fontFamily.main;
          nopts.sizePx = 14.5;
          nopts.weight = 500;
          ui::drawUiText(cr, apInfo.ssid, titleCol,
                         Rect{row.x + 60.0, row.y + 11.0, textW, 20.0}, nopts);

          std::string sub;
          if (isBusy) {
            sub = apInfo.active ? "Disconnecting…" : "Connecting…";
          } else if (apInfo.active) {
            sub = "Connected";
            if (apInfo.frequency >= 4900)
              sub += " • 5 GHz";
            else if (apInfo.frequency >= 2400)
              sub += " • 2.4 GHz";
            if (apInfo.strength > 0)
              sub += " • " + std::to_string(apInfo.strength) + "%";
          } else if (apInfo.saved) {
            sub = "Saved";
            if (apInfo.strength > 0)
              sub += " • " + std::to_string(apInfo.strength) + "%";
          } else {
            sub = apInfo.security.empty() ? "Open" : apInfo.security;
            if (apInfo.strength > 0)
              sub += " • " + std::to_string(apInfo.strength) + "%";
          }
          nopts.sizePx = 12.5;
          nopts.weight = 400;
          ui::drawUiText(cr, sub, subCol,
                         Rect{row.x + 60.0, row.y + 31.0, textW, 18.0}, nopts);

          if (hasLock) {
            ui::drawSymbol(cr, "lock", 15.0, subCol, row.x + row.w - 50.0,
                           row.y + 30.0, 0.0);
          }
          ui::drawSymbol(cr, "keyboard_arrow_down", 20.0, titleCol,
                         row.x + row.w - 24.0, row.y + 30.0, 0.0, -1,
                         ef * 3.14159265359);

          pushHit(vs, SrHitKind::DialogWifiRow, Rect{row.x, row.y, row.w, 60.0},
                  static_cast<int>(i), apInfo.ssid, aid);

          // Expanded content
          if (ef > 0.15) {
            double contentA = std::clamp((ef - 0.15) / 0.85, 0.0, 1.0);
            if (np) {
              Rect inpR{row.x + 14.0, row.y + 58.0, row.w - 28.0, 38.0};
              Color borderC =
                  vs.wifiPassFocused
                      ? ap.colors.colPrimary
                      : ap.colors.colOutlineVariant.withAlpha(0.8);
              lui::drawRoundedRect(
                  cr, inpR.x, inpR.y, inpR.w, inpR.h, 12.0,
                  ap.m3.m3surfaceContainerHigh.withAlpha(contentA),
                  borderC.withAlpha(borderC.a * contentA),
                  vs.wifiPassFocused ? 1.5 : 1.0);

              std::string rawPwd = vs.wifiPassInput.text();
              bool masked = !vs.wifiPassVisible;
              std::string dispPwd =
                  masked ? makeBulletMask(
                               utf8CodepointCount(rawPwd, rawPwd.size()))
                         : rawPwd;
              Rect textR{inpR.x + 12.0, inpR.y, inpR.w - 52.0, inpR.h};
              ui::UiTextOptions popts;
              popts.family = ap.fontFamily.main;
              popts.sizePx = ap.fontSize.small;
              popts.weight = 400;
              popts.alpha = contentA;
              ui::drawUiText(cr, dispPwd.empty() ? "Password" : dispPwd,
                             dispPwd.empty() ? ap.colors.colSubtext
                                             : ap.m3.m3onSurface,
                             textR, popts);

              // Blinking caret when focused
              if (isExp && vs.wifiPassFocused &&
                  (nowMs == 0 || (nowMs / 530) % 2 == 0)) {
                size_t curByte =
                    std::min(vs.wifiPassInput.cursor(), rawPwd.size());
                std::string prefix =
                    masked ? makeBulletMask(utf8CodepointCount(rawPwd, curByte))
                           : rawPwd.substr(0, curByte);
                double px =
                    ui::measureUiText(cr, prefix, ap.fontFamily.main,
                                      ap.fontSize.small, 400)
                        .x;
                double cx = std::min(textR.x + textR.w - 1.0, textR.x + px);
                lui::drawRoundedRect(
                    cr, cx, inpR.y + 10.0, 1.5, 18.0, 0.75,
                    ap.colors.colPrimary.withAlpha(contentA));
              }

              Rect eyeR{inpR.x + inpR.w - 34.0, inpR.y + 3.0, 32.0, 32.0};
              double eh = vs.hoverAnims.hover(kAnimDialogEye);
              if (eh > 0.01 && isExp) {
                lui::drawRoundedRect(
                    cr, eyeR.x, eyeR.y, eyeR.w, eyeR.h, 16.0,
                    ap.colors.colLayer3Hover.withAlpha(
                        ap.colors.colLayer3Hover.a * eh * contentA));
              }
              ui::drawSymbol(
                  cr, vs.wifiPassVisible ? "visibility_off" : "visibility",
                  18.0, ap.colors.colSubtext.withAlpha(contentA),
                  eyeR.x + 16.0, eyeR.y + 16.0, 0.0);

              if (hasErr) {
                ui::UiTextOptions eropts;
                eropts.family = ap.fontFamily.main;
                eropts.sizePx = 12.0;
                eropts.weight = 450;
                eropts.alpha = contentA;
                ui::drawUiText(cr, netState.lastErrorMsg, ap.colors.colError,
                               Rect{inpR.x + 4.0, inpR.y + 40.0, inpR.w - 8.0,
                                    18.0},
                               eropts);
              }

              if (isExp && ef > 0.5) {
                pushHit(vs, SrHitKind::DialogWifiPassInput,
                        Rect{inpR.x, inpR.y, inpR.w - 36.0, inpR.h},
                        static_cast<int>(i), apInfo.ssid);
                pushHit(vs, SrHitKind::DialogWifiPassEye, eyeR,
                        static_cast<int>(i), apInfo.ssid, kAnimDialogEye);
              }
            }

            // Right-aligned pill action buttons
            double btnH = 38.0;
            double btnGap = 8.0;
            double btnY = row.y + rowH - 50.0;
            double rx = row.x + row.w - 14.0;
            auto drawPillBtn = [&](const std::string &lbl, SrHitKind hk,
                                   int btnAid, bool disabled) {
              double tw = ui::measureUiText(cr, lbl, ap.fontFamily.main,
                                            ap.fontSize.small, 500)
                              .x;
              double bw = std::max(84.0, tw + 36.0);
              Rect br{rx - bw, btnY, bw, btnH};
              rx -= bw + btnGap;
              double bh = disabled ? 0.0 : vs.hoverAnims.hover(btnAid);
              double bp = disabled ? 0.0 : vs.hoverAnims.press(btnAid);
              Color bBg = stateBg(ap.colors.colPrimary,
                                  ap.colors.colPrimaryHover,
                                  ap.colors.colPrimaryActive, bh, bp);
              double ba = contentA * (disabled ? 0.65 : 1.0);
              lui::drawRoundedRect(cr, br.x, br.y, br.w, br.h, 19.0,
                                   bBg.withAlpha(bBg.a * ba));
              ui::UiTextOptions bopts;
              bopts.family = ap.fontFamily.main;
              bopts.sizePx = ap.fontSize.small;
              bopts.weight = 500;
              bopts.align = ui::Align::Center;
              bopts.alpha = ba;
              bopts.elideRight = false;
              ui::drawUiText(cr, lbl, ap.colors.colOnPrimary, br, bopts);
              if (!disabled && isExp && ef > 0.5)
                pushHit(vs, hk, br, static_cast<int>(i), apInfo.ssid, btnAid);
            };

            int aid1 = kAnimDialogBtn1Base + static_cast<int>(i % 50);
            int aid2 = kAnimDialogBtn2Base + static_cast<int>(i % 50);
            if (isBusy) {
              drawPillBtn(apInfo.active ? "Disconnecting…" : "Connecting…",
                          SrHitKind::DialogWifiConnect, aid1, true);
            } else if (apInfo.active) {
              drawPillBtn("Forget", SrHitKind::DialogWifiForget, aid2, false);
              drawPillBtn("Disconnect", SrHitKind::DialogWifiConnect, aid1,
                          false);
            } else if (apInfo.saved) {
              drawPillBtn("Forget", SrHitKind::DialogWifiForget, aid2, false);
              drawPillBtn("Connect", SrHitKind::DialogWifiConnect, aid1, false);
            } else {
              drawPillBtn("Connect", SrHitKind::DialogWifiConnect, aid1, false);
            }
          }
          cairo_restore(cr);
        }
        iy += rowH + cardGap;
      }
      cairo_restore(cr);
    }
  } else if (kind == RightDialogKind::Bluetooth) {
    const auto &btState = svc.bluetooth.state();
    const auto &devs = btState.devices;
    if (!btState.enabled) {
      vs.dialogMaxScroll = 0.0;
      double cx = body.x + body.w * 0.5;
      double cy = body.y + body.h * 0.5 - 12.0;
      ui::drawSymbol(cr, "bluetooth_disabled", 40.0, ap.colors.colSubtext, cx,
                     cy - 16.0, 0.0);
      ui::UiTextOptions eopts;
      eopts.family = ap.fontFamily.main;
      eopts.sizePx = ap.fontSize.normal;
      eopts.align = ui::Align::Center;
      ui::drawUiText(cr, "Bluetooth is turned off", ap.colors.colSubtext,
                     Rect{body.x, cy + 16.0, body.w, 22.0}, eopts);
    } else if (devs.empty()) {
      vs.dialogMaxScroll = 0.0;
      ui::UiTextOptions eopts;
      eopts.family = ap.fontFamily.main;
      eopts.sizePx = ap.fontSize.normal;
      eopts.align = ui::Align::Center;
      ui::drawUiText(cr,
                     btState.discovering ? "Searching for devices…"
                                         : "No Bluetooth devices",
                     ap.colors.colSubtext, body, eopts);
    } else {
      double cardGap = 6.0;
      double collapsedH = 60.0;
      double extraH = 50.0;
      double totalH = 0.0;
      for (const auto &d : devs) {
        totalH += collapsedH + extraH * getRowExpFrac(d.path) + cardGap;
      }
      if (totalH > 0.0)
        totalH -= cardGap;
      vs.dialogMaxScroll = std::max(0.0, totalH - body.h);
      vs.dialogScrollY = std::clamp(vs.dialogScrollY, 0.0, vs.dialogMaxScroll);

      cairo_save(cr);
      cairo_rectangle(cr, body.x, body.y, body.w, body.h);
      cairo_clip(cr);

      double iy = body.y - vs.dialogScrollY;
      for (size_t i = 0; i < devs.size(); ++i) {
        const auto &d = devs[i];
        bool isExp = (vs.dialogExpandedKey == d.path);
        double ef = getRowExpFrac(d.path);
        bool isBusy = (btState.busyDevicePath == d.path);
        double rowH = collapsedH + extraH * ef;
        Rect row{body.x, iy, body.w, rowH};

        if (row.y + row.h >= body.y - 4.0 &&
            row.y <= body.y + body.h + 4.0) {
          int aid = kAnimDialogRowBase + static_cast<int>(i % 50);
          double hov = vs.hoverAnims.hover(aid);
          double press = vs.hoverAnims.press(aid);
          Color hovBg = stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer3Hover,
                                ap.colors.colLayer3Active, hov, press);
          Color cardBg = Color::mix(ap.colors.colPrimaryContainer, hovBg, ef);
          double rad = 16.0 + 2.0 * ef;

          cairo_save(cr);
          lui::roundedRectPath(cr, row.x, row.y, row.w, row.h, rad);
          if (cardBg.a > 0.001) {
            lui::setColor(cr, cardBg);
            cairo_fill_preserve(cr);
          }
          cairo_clip(cr);

          bool highlighted = d.connected || d.paired;
          Color badgeBg = highlighted ? ap.colors.colPrimary
                                      : ap.colors.colSecondaryContainer;
          Color badgeFg = highlighted ? ap.colors.colOnPrimary
                                      : ap.colors.colOnSecondaryContainer;
          lui::drawRoundedRect(cr, row.x + 12.0, row.y + 12.0, 36.0, 36.0, 18.0,
                               badgeBg);
          ui::drawSymbol(cr, btDeviceMaterialIcon(d.icon), 19.0, badgeFg,
                         row.x + 30.0, row.y + 30.0, 0.0);

          Color titleCol = Color::mix(ap.colors.colOnPrimaryContainer,
                                      ap.colors.colOnLayer1, ef);
          Color subCol = Color::mix(
              ap.colors.colOnPrimaryContainer.withAlpha(0.85),
              ap.colors.colSubtext, ef);
          double textW = row.w - 60.0 - 40.0;
          ui::UiTextOptions nopts;
          nopts.family = ap.fontFamily.main;
          nopts.sizePx = 14.5;
          nopts.weight = 500;
          ui::drawUiText(cr, d.name.empty() ? d.address : d.name, titleCol,
                         Rect{row.x + 60.0, row.y + 11.0, textW, 20.0}, nopts);

          std::string sub = isBusy ? (btState.busyAction.empty()
                                          ? "Working…"
                                          : btState.busyAction)
                                   : (d.connected ? "Connected"
                                      : d.paired  ? "Paired"
                                                  : "Available");
          if (!isBusy && d.batteryPct >= 0)
            sub += " • " + std::to_string(d.batteryPct) + "%";
          nopts.sizePx = 12.5;
          nopts.weight = 400;
          ui::drawUiText(cr, sub, subCol,
                         Rect{row.x + 60.0, row.y + 31.0, textW, 18.0}, nopts);

          ui::drawSymbol(cr, "keyboard_arrow_down", 20.0, titleCol,
                         row.x + row.w - 24.0, row.y + 30.0, 0.0, -1,
                         ef * 3.14159265359);

          pushHit(vs, SrHitKind::DialogBtRow, Rect{row.x, row.y, row.w, 60.0},
                  static_cast<int>(i), d.path, aid);

          if (ef > 0.15) {
            double contentA = std::clamp((ef - 0.15) / 0.85, 0.0, 1.0);
            double btnH = 38.0;
            double btnGap = 8.0;
            double btnY = row.y + rowH - 50.0;
            double rx = row.x + row.w - 14.0;
            auto drawPillBtn = [&](const std::string &lbl, SrHitKind hk,
                                   int btnAid, bool disabled) {
              double tw = ui::measureUiText(cr, lbl, ap.fontFamily.main,
                                            ap.fontSize.small, 500)
                              .x;
              double bw = std::max(84.0, tw + 36.0);
              Rect br{rx - bw, btnY, bw, btnH};
              rx -= bw + btnGap;
              double bh = disabled ? 0.0 : vs.hoverAnims.hover(btnAid);
              double bp = disabled ? 0.0 : vs.hoverAnims.press(btnAid);
              Color bBg = stateBg(ap.colors.colPrimary,
                                  ap.colors.colPrimaryHover,
                                  ap.colors.colPrimaryActive, bh, bp);
              double ba = contentA * (disabled ? 0.65 : 1.0);
              lui::drawRoundedRect(cr, br.x, br.y, br.w, br.h, 19.0,
                                   bBg.withAlpha(bBg.a * ba));
              ui::UiTextOptions bopts;
              bopts.family = ap.fontFamily.main;
              bopts.sizePx = ap.fontSize.small;
              bopts.weight = 500;
              bopts.align = ui::Align::Center;
              bopts.alpha = ba;
              bopts.elideRight = false;
              ui::drawUiText(cr, lbl, ap.colors.colOnPrimary, br, bopts);
              if (!disabled && isExp && ef > 0.5)
                pushHit(vs, hk, br, static_cast<int>(i), d.path, btnAid);
            };

            int aid1 = kAnimDialogBtn1Base + static_cast<int>(i % 50);
            int aid2 = kAnimDialogBtn2Base + static_cast<int>(i % 50);
            if (isBusy) {
              drawPillBtn(btState.busyAction.empty() ? "Working…"
                                                     : btState.busyAction,
                          SrHitKind::DialogBtConnect, aid1, true);
            } else if (d.connected) {
              drawPillBtn("Forget", SrHitKind::DialogBtForget, aid2, false);
              drawPillBtn("Disconnect", SrHitKind::DialogBtConnect, aid1,
                          false);
            } else if (d.paired) {
              drawPillBtn("Forget", SrHitKind::DialogBtForget, aid2, false);
              drawPillBtn("Connect", SrHitKind::DialogBtConnect, aid1, false);
            } else {
              drawPillBtn("Pair & Connect", SrHitKind::DialogBtConnect, aid1,
                          false);
            }
          }
          cairo_restore(cr);
        }
        iy += rowH + cardGap;
      }
      cairo_restore(cr);
    }
  } else if (kind == RightDialogKind::AudioOutput ||
             kind == RightDialogKind::AudioInput) {
    bool isSink = (kind == RightDialogKind::AudioOutput);
    const auto &streams =
        isSink ? svc.audio.state().sinkStreams : svc.audio.state().sourceStreams;
    const auto &devices =
        isSink ? svc.audio.state().sinks : svc.audio.state().sources;

    double listH = body.h - 54.0;
    if (streams.empty()) {
      // Exact VolumeDialogContent.qml Cookie7Sided placeholder
      double cx = body.x + body.w * 0.5;
      double cy = body.y + listH * 0.5 - 16.0;
      ui::drawMaterialShape(cr, ui::MaterialShapeKind::Cookie7Sided, cx, cy,
                            80.0, ap.colors.colSecondaryContainer);
      ui::drawSymbol(cr, "widgets", 56.0, ap.colors.colOnSecondaryContainer, cx,
                     cy, 0.0);
      ui::UiTextOptions eopts;
      eopts.family = ap.fontFamily.title;
      eopts.sizePx = ap.fontSize.larger;
      eopts.weight = 500;
      eopts.align = ui::Align::Center;
      ui::drawUiText(cr, "No applications", ap.m3.m3outline,
                     Rect{body.x, cy + 48.0, body.w, 24.0}, eopts);
    } else {
      double iy = body.y + 8.0;
      for (size_t i = 0; i < streams.size(); ++i) {
        const auto &s = streams[i];
        if (iy + 64.0 > body.y + listH)
          break;
        ui::UiTextOptions nopts;
        nopts.family = ap.fontFamily.main;
        nopts.sizePx = ap.fontSize.small;
        nopts.weight = 500;
        ui::drawUiText(cr, s.name, ap.colors.colOnLayer1,
                       Rect{body.x + 8.0, iy, body.w - 48.0, 20.0}, nopts);
        int aid = kAnimDialogRowBase + static_cast<int>(i % 50);
        Rect muteR{body.x + body.w - 32.0, iy - 4.0, 28.0, 28.0};
        if (vs.hoverAnims.hover(aid) > 0.01) {
          lui::drawRoundedRect(
              cr, muteR.x, muteR.y, 28.0, 28.0, 14.0,
              ap.colors.colLayer3Hover.withAlpha(ap.colors.colLayer3Hover.a *
                                                 vs.hoverAnims.hover(aid)));
        }
        ui::drawSymbol(cr, s.muted ? "volume_off" : "volume_up", 18.0,
                       s.muted ? ap.colors.colError : ap.colors.colOnLayer1,
                       muteR.x + 14.0, muteR.y + 14.0, 0.0);
        pushHit(vs, SrHitKind::DialogAudioStreamMute, muteR, s.id, "", aid);

        ui::M3SliderProps sp;
        sp.rect = {body.x + 8.0, iy + 24.0, body.w - 16.0, 32.0};
        sp.trackHeight = 24.0;
        sp.handleHeight = 32.0;
        sp.value = std::clamp(s.volume, 0.0, 1.0);
        sp.pressed = vs.draggingSlider &&
                     vs.draggedSliderKind == SrHitKind::DialogAudioStreamSlider &&
                     vs.draggedSliderId == s.id;
        ui::drawM3Slider(cr, ap, sp);
        pushHit(vs, SrHitKind::DialogAudioStreamSlider, sp.rect, s.id);
        iy += 66.0;
      }
    }

    std::string defName = "Default device";
    for (const auto &d : devices) {
      if (d.isDefault) {
        defName = d.name;
        break;
      }
    }
    Rect devR{body.x + 6.0, body.y + body.h - 46.0, body.w - 12.0, 40.0};
    Color dBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                        ap.colors.colLayer2Active,
                        vs.hoverAnims.hover(kAnimDialogRowBase + 90),
                        vs.hoverAnims.press(kAnimDialogRowBase + 90));
    lui::drawRoundedRect(cr, devR.x, devR.y, devR.w, devR.h, 12.0, dBg,
                         ap.colors.colOutlineVariant, 1.0);
    ui::UiTextOptions dopts;
    dopts.family = ap.fontFamily.main;
    dopts.sizePx = ap.fontSize.small;
    dopts.weight = 450;
    ui::drawUiText(cr, defName, ap.colors.colOnLayer1,
                   Rect{devR.x + 12.0, devR.y, devR.w - 40.0, devR.h}, dopts);
    ui::drawSymbol(cr, "expand_more", 18.0, ap.colors.colSubtext,
                   devR.x + devR.w - 18.0, devR.y + devR.h * 0.5, 0.0);
    pushHit(vs, SrHitKind::DialogAudioDevice, devR, isSink ? 1 : 0, "",
            kAnimDialogRowBase + 90);
  } else if (kind == RightDialogKind::NightLight) {
    const auto &br = svc.brightness.state();
    const auto &cfg = svc.cfg.config();
    double sy = body.y + 8.0;
    auto section = [&](const char *lbl) {
      ui::UiTextOptions sopts;
      sopts.family = ap.fontFamily.main;
      sopts.sizePx = ap.fontSize.small;
      sopts.weight = 600;
      ui::drawUiText(cr, lbl, ap.colors.colPrimary,
                     Rect{body.x + 8.0, sy, body.w - 16.0, 20.0}, sopts);
      ui::drawDivider(cr, body.x + 6.0, sy + 22.0, body.w - 12.0, false,
                      ap.colors.colOutlineVariant);
      sy += 28.0;
    };

    section("Night Light");
    Rect sw1{body.x + 4.0, sy, body.w - 8.0, 38.0};
    drawSwitchRow(cr, ap, sw1, "check", "Enable now", br.tempActive,
                  vs.hoverAnims.hover(kAnimDialogRowBase + 0),
                  vs.hoverAnims.press(kAnimDialogRowBase + 0));
    pushHit(vs, SrHitKind::DialogNlEnable, sw1, -1, "", kAnimDialogRowBase + 0);
    sy += 40.0;

    Rect sw2{body.x + 4.0, sy, body.w - 8.0, 38.0};
    drawSwitchRow(cr, ap, sw2, "night_sight_auto", "Automatic",
                  cfg.nightLightAutomatic,
                  vs.hoverAnims.hover(kAnimDialogRowBase + 1),
                  vs.hoverAnims.press(kAnimDialogRowBase + 1));
    pushHit(vs, SrHitKind::DialogNlAuto, sw2, -1, "", kAnimDialogRowBase + 1);
    sy += 44.0;

    ui::UiTextOptions lopts;
    lopts.family = ap.fontFamily.main;
    lopts.sizePx = ap.fontSize.smaller;
    ui::drawUiText(
        cr, "Intensity (" + std::to_string(cfg.nightLightColorTemp) + "K)",
        ap.colors.colSubtext, Rect{body.x + 12.0, sy, body.w - 24.0, 16.0},
        lopts);
    sy += 18.0;
    double tempNorm =
        std::clamp((6500.0 - cfg.nightLightColorTemp) / 5300.0, 0.0, 1.0);
    ui::M3SliderProps tsp;
    tsp.rect = {body.x + 8.0, sy, body.w - 16.0, 36.0};
    tsp.trackHeight = 26.0;
    tsp.handleHeight = 34.0;
    tsp.value = tempNorm;
    tsp.pressed = vs.draggingSlider &&
                  vs.draggedSliderKind == SrHitKind::DialogNlTempSlider;
    ui::drawM3Slider(cr, ap, tsp);
    pushHit(vs, SrHitKind::DialogNlTempSlider, tsp.rect);
    sy += 48.0;

    section("Anti-flashbang (experimental)");
    Rect sw3{body.x + 4.0, sy, body.w - 8.0, 38.0};
    drawSwitchRow(cr, ap, sw3, "filter", "Content adjustment",
                  svc.quickToggles.extraState().antiFlashbangShader,
                  vs.hoverAnims.hover(kAnimDialogRowBase + 2),
                  vs.hoverAnims.press(kAnimDialogRowBase + 2));
    pushHit(vs, SrHitKind::DialogNlFlashShader, sw3, -1, "",
            kAnimDialogRowBase + 2);
    sy += 40.0;
    Rect sw4{body.x + 4.0, sy, body.w - 8.0, 38.0};
    drawSwitchRow(cr, ap, sw4, "light_mode", "Brightness adjustment",
                  cfg.antiFlashbangEnable,
                  vs.hoverAnims.hover(kAnimDialogRowBase + 3),
                  vs.hoverAnims.press(kAnimDialogRowBase + 3));
    pushHit(vs, SrHitKind::DialogNlFlashBright, sw4, -1, "",
            kAnimDialogRowBase + 3);
    sy += 48.0;

    section("Brightness");
    ui::M3SliderProps bsp;
    bsp.rect = {body.x + 8.0, sy, body.w - 16.0, 36.0};
    bsp.trackHeight = 26.0;
    bsp.handleHeight = 34.0;
    bsp.value = std::clamp(br.brightness, 0.0, 1.0);
    bsp.pressed = vs.draggingSlider &&
                  vs.draggedSliderKind == SrHitKind::DialogNlBrightSlider;
    ui::drawM3Slider(cr, ap, bsp);
    pushHit(vs, SrHitKind::DialogNlBrightSlider, bsp.rect);
    sy += 48.0;

    section("Gamma");
    ui::M3SliderProps gsp;
    gsp.rect = {body.x + 8.0, sy, body.w - 16.0, 36.0};
    gsp.trackHeight = 26.0;
    gsp.handleHeight = 34.0;
    gsp.value = std::clamp((br.gamma - 20.0) / 80.0, 0.0, 1.0);
    gsp.pressed = vs.draggingSlider &&
                  vs.draggedSliderKind == SrHitKind::DialogNlGammaSlider;
    ui::drawM3Slider(cr, ap, gsp);
    pushHit(vs, SrHitKind::DialogNlGammaSlider, gsp.rect);
  } else if (kind == RightDialogKind::KdeConnect) {
    const auto &kc = svc.quickToggles.extraState().kdeConnect;
    double sy = body.y + 8.0;
    Rect devCard{body.x + 4.0, sy, body.w - 8.0, 60.0};
    lui::drawRoundedRect(cr, devCard.x, devCard.y, devCard.w, devCard.h,
                         ap.rounding.normal, ap.colors.colLayer2);
    lui::drawRoundedRect(cr, devCard.x + 12.0, devCard.y + 11.0, 38.0, 38.0,
                         19.0, ap.colors.colLayer1);
    ui::drawSymbol(cr, kc.hasDevice ? "phone_android" : "phonelink_off", 22.0,
                   kc.hasDevice ? ap.colors.colPrimary : ap.colors.colSubtext,
                   devCard.x + 31.0, devCard.y + 30.0, 0.0);
    ui::UiTextOptions nopts;
    nopts.family = ap.fontFamily.main;
    nopts.sizePx = ap.fontSize.normal;
    nopts.weight = 600;
    ui::drawUiText(
        cr, kc.hasDevice ? kc.primaryDeviceName : "No device connected",
        ap.colors.colOnLayer2,
        Rect{devCard.x + 62.0, devCard.y + 10.0, devCard.w - 150.0, 22.0},
        nopts);
    nopts.sizePx = ap.fontSize.smaller;
    nopts.weight = 400;
    std::string sub =
        kc.hasDevice ? "Connected & Paired" : "Check Wi-Fi and device status";
    if (kc.hasDevice && kc.primaryBatteryCharge >= 0)
      sub += " • " + std::to_string(kc.primaryBatteryCharge) + "%";
    ui::drawUiText(
        cr, sub, ap.colors.colSubtext,
        Rect{devCard.x + 62.0, devCard.y + 31.0, devCard.w - 150.0, 18.0},
        nopts);
    if (kc.hasDevice) {
      Rect ringR{devCard.x + devCard.w - 82.0, devCard.y + 13.0, 34.0, 34.0};
      Rect pingR{devCard.x + devCard.w - 42.0, devCard.y + 13.0, 34.0, 34.0};
      lui::drawRoundedRect(
          cr, ringR.x, ringR.y, 34.0, 34.0, 17.0,
          stateBg(ap.colors.colLayer1, ap.colors.colLayer1Hover,
                  ap.colors.colLayer1Active,
                  vs.hoverAnims.hover(kAnimDialogRowBase + 10),
                  vs.hoverAnims.press(kAnimDialogRowBase + 10)));
      lui::drawRoundedRect(
          cr, pingR.x, pingR.y, 34.0, 34.0, 17.0,
          stateBg(ap.colors.colLayer1, ap.colors.colLayer1Hover,
                  ap.colors.colLayer1Active,
                  vs.hoverAnims.hover(kAnimDialogRowBase + 11),
                  vs.hoverAnims.press(kAnimDialogRowBase + 11)));
      ui::drawSymbol(cr, "ring_volume", 18.0, ap.colors.colOnLayer2,
                     ringR.x + 17.0, ringR.y + 17.0, 0.0);
      ui::drawSymbol(cr, "cell_tower", 18.0, ap.colors.colOnLayer2,
                     pingR.x + 17.0, pingR.y + 17.0, 0.0);
      pushHit(vs, SrHitKind::DialogKdeRing, ringR, -1, "",
              kAnimDialogRowBase + 10);
      pushHit(vs, SrHitKind::DialogKdePing, pingR, -1, "",
              kAnimDialogRowBase + 11);
    }
    sy += 70.0;

    Rect medCard{body.x + 4.0, sy, body.w - 8.0, 128.0};
    lui::drawRoundedRect(cr, medCard.x, medCard.y, medCard.w, medCard.h,
                         ap.rounding.normal, ap.colors.colLayer2);
    Rect swPill{medCard.x + 12.0, medCard.y + 12.0, 132.0, 24.0};
    lui::drawRoundedRect(cr, swPill.x, swPill.y, swPill.w, swPill.h, 12.0,
                         ap.colors.colLayer1);
    Rect phoneR{swPill.x + 2.0, swPill.y + 2.0, 62.0, 20.0};
    Rect pcR{phoneR.x + 64.0, swPill.y + 2.0, 62.0, 20.0};
    lui::drawRoundedRect(cr, phoneR.x, phoneR.y, 62.0, 20.0, 10.0,
                         !vs.kdeControlPc ? ap.colors.colPrimary
                                          : Color{0, 0, 0, 0});
    lui::drawRoundedRect(cr, pcR.x, pcR.y, 62.0, 20.0, 10.0,
                         vs.kdeControlPc ? ap.colors.colPrimary
                                         : Color{0, 0, 0, 0});
    ui::UiTextOptions swOpts;
    swOpts.family = ap.fontFamily.main;
    swOpts.sizePx = ap.fontSize.smaller;
    swOpts.weight = 500;
    swOpts.align = ui::Align::Center;
    ui::drawUiText(
        cr, "Phone",
        !vs.kdeControlPc ? ap.colors.colOnPrimary : ap.colors.colOnLayer2,
        phoneR, swOpts);
    ui::drawUiText(
        cr, "This PC",
        vs.kdeControlPc ? ap.colors.colOnPrimary : ap.colors.colOnLayer2, pcR,
        swOpts);
    pushHit(vs, SrHitKind::DialogKdeModePhone, phoneR);
    pushHit(vs, SrHitKind::DialogKdeModePc, pcR);

    std::string trk =
        vs.kdeControlPc ? svc.mpris.state().trackTitle : kc.mprisTitle;
    if (trk.empty())
      trk = vs.kdeControlPc ? "No media playing on PC" : "Device disconnected";
    nopts.sizePx = ap.fontSize.small;
    nopts.weight = 600;
    ui::drawUiText(
        cr, trk, ap.colors.colOnLayer2,
        Rect{medCard.x + 12.0, medCard.y + 44.0, medCard.w - 24.0, 20.0},
        nopts);

    double mcx = medCard.x + medCard.w * 0.5;
    double mcy = medCard.y + 92.0;
    Rect prevR{mcx - 66.0, mcy - 17.0, 34.0, 34.0};
    Rect playR{mcx - 21.0, mcy - 21.0, 42.0, 42.0};
    Rect nextR{mcx + 32.0, mcy - 17.0, 34.0, 34.0};
    lui::drawRoundedRect(cr, prevR.x, prevR.y, 34.0, 34.0, 17.0,
                         ap.colors.colLayer1);
    lui::drawRoundedRect(cr, playR.x, playR.y, 42.0, 42.0, 21.0,
                         ap.colors.colPrimary);
    lui::drawRoundedRect(cr, nextR.x, nextR.y, 34.0, 34.0, 17.0,
                         ap.colors.colLayer1);
    ui::drawSymbol(cr, "skip_previous", 20.0, ap.colors.colOnLayer2,
                   prevR.x + 17.0, prevR.y + 17.0, 0.0);
    bool playing =
        vs.kdeControlPc ? svc.mpris.state().isPlaying : kc.mprisIsPlaying;
    ui::drawSymbol(cr, playing ? "pause" : "play_arrow", 24.0,
                   ap.colors.colOnPrimary, playR.x + 21.0, playR.y + 21.0, 1.0);
    ui::drawSymbol(cr, "skip_next", 20.0, ap.colors.colOnLayer2,
                   nextR.x + 17.0, nextR.y + 17.0, 0.0);
    pushHit(vs, SrHitKind::DialogKdePrev, prevR);
    pushHit(vs, SrHitKind::DialogKdePlayPause, playR);
    pushHit(vs, SrHitKind::DialogKdeNext, nextR);
    sy += 138.0;

    const char *icons[3] = {"upload_file", "folder_shared", "content_paste_go"};
    const char *labels[3] = {"Send file", "Device files", "Send clipboard"};
    const char *subs[3] = {"Transfer files to device",
                           "Browse device storage via SFTP",
                           "Push current clipboard to device"};
    for (int i = 0; i < 3; ++i) {
      int aid = kAnimDialogRowBase + 20 + i;
      Rect ar{body.x + 4.0, sy, body.w - 8.0, 46.0};
      lui::drawRoundedRect(
          cr, ar.x, ar.y, ar.w, ar.h, ap.rounding.normal,
          stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                  ap.colors.colLayer2Active, vs.hoverAnims.hover(aid),
                  vs.hoverAnims.press(aid)));
      ui::drawSymbol(cr, icons[i], 20.0,
                     kc.hasDevice ? ap.colors.colPrimary : ap.colors.colSubtext,
                     ar.x + 22.0, ar.y + 23.0, 0.0);
      nopts.sizePx = ap.fontSize.small;
      nopts.weight = 600;
      ui::drawUiText(cr, labels[i], ap.colors.colOnLayer2,
                     Rect{ar.x + 44.0, ar.y + 6.0, ar.w - 76.0, 18.0}, nopts);
      nopts.sizePx = ap.fontSize.smaller;
      nopts.weight = 400;
      ui::drawUiText(cr, subs[i], ap.colors.colSubtext,
                     Rect{ar.x + 44.0, ar.y + 23.0, ar.w - 76.0, 18.0}, nopts);
      ui::drawSymbol(cr, "chevron_right", 18.0, ap.colors.colSubtext,
                     ar.x + ar.w - 18.0, ar.y + 23.0, 0.0);
      pushHit(vs, SrHitKind::DialogKdeAction, ar, i, "", aid);
      sy += 50.0;
    }
  }

  // Footer separator (omitted on unified Wi-Fi / Bluetooth dialogs) & buttons
  if (!isNetOrBt) {
    ui::drawDivider(cr, dlg.x, dlg.y + dlg.h - 58.0, dlg.w, false,
                    ap.colors.colOutlineVariant);
  }
  ui::UiTextOptions fopts;
  fopts.family = ap.fontFamily.main;
  fopts.sizePx = ap.fontSize.small;
  fopts.weight = 500;
  fopts.align = ui::Align::Center;

  if (kind == RightDialogKind::Wifi || kind == RightDialogKind::Bluetooth ||
      kind == RightDialogKind::KdeConnect) {
    const char *detLbl =
        (kind == RightDialogKind::KdeConnect) ? "Open KDE Connect" : "Details";
    double detW = (kind == RightDialogKind::KdeConnect) ? 142.0 : 82.0;
    double detH = isNetOrBt ? 38.0 : 34.0;
    Rect detR{footer.x, footer.y, detW, detH};
    double dhov = vs.hoverAnims.hover(kAnimDialogDetails);
    if (dhov > 0.01) {
      lui::drawRoundedRect(
          cr, detR.x, detR.y, detR.w, detR.h, detH * 0.5,
          ap.colors.colLayer3Hover.withAlpha(ap.colors.colLayer3Hover.a *
                                             dhov));
    }
    ui::drawUiText(cr, detLbl, ap.colors.colPrimary, detR, fopts);
    pushHit(vs, SrHitKind::DialogDetails, detR, -1, "", kAnimDialogDetails);
  }
  if (isNetOrBt) {
    double doneW = std::max(
        84.0,
        ui::measureUiText(cr, "Done", ap.fontFamily.main, ap.fontSize.small, 500)
                .x +
            36.0);
    Rect doneR{footer.x + footer.w - doneW, footer.y, doneW, 38.0};
    Color dBg = stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                        ap.colors.colPrimaryActive,
                        vs.hoverAnims.hover(kAnimDialogClose),
                        vs.hoverAnims.press(kAnimDialogClose));
    lui::drawRoundedRect(cr, doneR.x, doneR.y, doneR.w, doneR.h, 19.0, dBg);
    ui::drawUiText(cr, "Done", ap.colors.colOnPrimary, doneR, fopts);
    pushHit(vs, SrHitKind::DialogClose, doneR, -1, "", kAnimDialogClose);
  } else {
    Rect doneR{footer.x + footer.w - 76.0, footer.y, 76.0, 34.0};
    Color dBg = stateBg(ap.colors.colSecondaryContainer,
                        ap.colors.colSecondaryContainerHover,
                        ap.colors.colSecondaryContainerActive,
                        vs.hoverAnims.hover(kAnimDialogClose),
                        vs.hoverAnims.press(kAnimDialogClose));
    lui::drawRoundedRect(cr, doneR.x, doneR.y, doneR.w, doneR.h, 17.0, dBg);
    ui::drawUiText(cr, "Done", ap.colors.colOnSecondaryContainer, doneR, fopts);
    pushHit(vs, SrHitKind::DialogClose, doneR, -1, "", kAnimDialogClose);
  }
}

void drawActiveDialog(cairo_t *cr, const BarServices &svc, const Rect &card,
                      SidebarRightViewState &vs, uint64_t nowMs, double effSx,
                      double effSy) {
  const auto &ap = svc.cfg.appearance();
  RightDialogKind kind = (vs.activeDialog != RightDialogKind::None)
                             ? vs.activeDialog
                             : vs.renderedDialog;
  double dfRaw = vs.useLiveAnims
                     ? vs.dialogFrac
                     : (vs.activeDialog != RightDialogKind::None ? 1.0
                                                                 : vs.dialogFrac);
  double df = std::clamp(dfRaw, 0.0, 1.0);
  double dfSpatial = std::clamp(dfRaw, -0.04, 1.10);
  if (kind == RightDialogKind::None || df <= 0.01)
    return;

  size_t hitsBeforeDialog = vs.hits.size();

  // Animated scrim
  lui::drawRoundedRect(cr, card.x, card.y, card.w, card.h, 19.0,
                       ap.colors.colScrim.withAlpha(ap.colors.colScrim.a * df));
  if (vs.activeDialog != RightDialogKind::None)
    pushHit(vs, SrHitKind::DialogScrim, card);

  double dw = card.w - 32.0;
  double dh = (kind == RightDialogKind::NightLight) ? 620.0
              : (kind == RightDialogKind::KdeConnect) ? 480.0
                                                      : 560.0;
  dh = std::min(dh, card.h - 40.0);
  Rect dlg{card.x + 16.0, card.y + (card.h - dh) * 0.5, dw, dh};

  // Android Material 3 Container Transform (Tile -> Dialog) when origin rect is known
  bool useMorph = (vs.dialogOriginRect.w > 1.0 && vs.dialogOriginRect.h > 1.0);
  double t = df;
  double tSpatial = dfSpatial;
  double contentAlpha = useMorph ? std::clamp((t - 0.34) / 0.66, 0.0, 1.0) : t;
  double ghostAlpha = useMorph ? std::clamp(1.0 - t / 0.30, 0.0, 1.0) : 0.0;
  bool originWasBright =
      useMorph && (parseHexLuminance(vs.dialogOriginColor) > 0.25);

  Rect curRect = dlg;
  double curR = ap.rounding.large;
  Color curBg = ap.m3.m3surfaceContainerHigh;
  if (useMorph) {
    const auto &o = vs.dialogOriginRect;
    curRect = {o.x + (dlg.x - o.x) * tSpatial, o.y + (dlg.y - o.y) * tSpatial,
               std::max(10.0, o.w + (dlg.w - o.w) * tSpatial),
               std::max(10.0, o.h + (dlg.h - o.h) * tSpatial)};
    curR = std::max(8.0, vs.dialogOriginRadius +
                             (ap.rounding.large - vs.dialogOriginRadius) *
                                 tSpatial);
    // Avoid flooding the expanding dialog with bright colPrimary on toggled 1x tiles
    Color morphStartBg =
        originWasBright ? ap.colors.colLayer2 : vs.dialogOriginColor;
    curBg = Color::mix(ap.m3.m3surfaceContainerHigh, morphStartBg,
                       std::clamp(t * 2.4, 0.0, 1.0));
  }
  curBg.a = 1.0;

  cairo_save(cr);
  if (!useMorph) {
    double sc = 0.94 + 0.06 * tSpatial;
    cairo_translate(cr, dlg.x + dlg.w * 0.5, dlg.y + dlg.h * 0.5);
    cairo_scale(cr, sc, sc);
    cairo_translate(cr, -(dlg.x + dlg.w * 0.5), -(dlg.y + dlg.h * 0.5));
  }

  double tShadow0 = steadyNowMsF();
  lui::drawSoftShadow(cr, curRect.x, curRect.y, curRect.w, curRect.h, curR,
                      ap.colors.colShadow.withAlpha(ap.colors.colShadow.a * t),
                      14.0, 4.0);
  vs.dlgShadowMs = steadyNowMsF() - tShadow0;
  lui::roundedRectPath(cr, curRect.x, curRect.y, curRect.w, curRect.h, curR);
  lui::setColor(cr, curBg);
  cairo_fill_preserve(cr);
  cairo_clip(cr);

  // Fade out originating tile icon/title ghost over t in [0..0.30]
  if (ghostAlpha > 0.01 && !vs.dialogOriginIcon.empty()) {
    double gcx = curRect.x + curRect.w * 0.5;
    double gcy = curRect.y + curRect.h * 0.5;
    if (curRect.w > 100.0 && !vs.dialogOriginTitle.empty()) {
      if (originWasBright) {
        lui::drawRoundedRect(
            cr, curRect.x + 10.0, gcy - 18.0, 36.0, 36.0, 18.0,
            vs.dialogOriginColor.withAlpha(ghostAlpha));
      }
      Color icoCol =
          originWasBright ? ap.colors.colOnPrimary : ap.colors.colOnLayer2;
      ui::drawSymbol(cr, vs.dialogOriginIcon, 22.0,
                     icoCol.withAlpha(ghostAlpha), curRect.x + 28.0, gcy, 1.0);
      ui::UiTextOptions go;
      go.family = ap.fontFamily.main;
      go.sizePx = ap.fontSize.smallie;
      go.weight = 600;
      go.alpha = ghostAlpha;
      ui::drawUiText(cr, vs.dialogOriginTitle, ap.colors.colOnLayer2,
                     Rect{curRect.x + 56.0, curRect.y,
                          std::max(10.0, curRect.w - 68.0), curRect.h},
                     go);
    } else {
      if (originWasBright) {
        lui::drawRoundedRect(
            cr, gcx - 18.0, gcy - 18.0, 36.0, 36.0, 18.0,
            vs.dialogOriginColor.withAlpha(ghostAlpha));
      }
      Color icoCol =
          originWasBright ? ap.colors.colOnPrimary : ap.colors.colOnLayer2;
      ui::drawSymbol(cr, vs.dialogOriginIcon, 24.0,
                     icoCol.withAlpha(ghostAlpha), gcx, gcy, 1.0);
    }
  }

  // Transform & fade dialog body scaled to fit cleanly inside curRect
  cairo_save(cr);
  if (useMorph) {
    double fitSc = std::min(curRect.w / std::max(1.0, dlg.w),
                            curRect.h / std::max(1.0, dlg.h));
    double sc = std::clamp(fitSc, 0.45, 1.0);
    cairo_translate(cr, curRect.x + curRect.w * 0.5,
                    curRect.y + curRect.h * 0.5);
    cairo_scale(cr, sc, sc);
    cairo_translate(cr, -(dlg.x + dlg.w * 0.5), -(dlg.y + dlg.h * 0.5));
  }

  bool useContentCache =
      vs.useLiveAnims && (vs.dialogAnimRunning || contentAlpha < 0.999);
  if (useContentCache) {
    double tPush0 = steadyNowMsF();
    vs.dlgPushGroupMs = 0.0;
    if (contentAlpha > 0.001 &&
        ensureCachedSurface(vs.dialogContentCache, dlg.w, dlg.h, effSx,
                            effSy)) {
      uint64_t key =
          computeDialogContentKey(svc, dlg, kind, effSx, effSy, vs, nowMs);
      if (!vs.dialogContentCache.valid || vs.dialogContentCacheKey != key) {
        size_t hitsStart = vs.hits.size();
        cairo_t *dcr = cairo_create(vs.dialogContentCache.surface);
        cairo_set_operator(dcr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(dcr);
        cairo_set_operator(dcr, CAIRO_OPERATOR_OVER);
        cairo_translate(dcr, -dlg.x, -dlg.y);
        drawActiveDialogContent(dcr, svc, dlg, kind, vs, nowMs, true);
        cairo_destroy(dcr);
        cairo_surface_flush(vs.dialogContentCache.surface);
        vs.dialogContentHits.assign(vs.hits.begin() +
                                        static_cast<ptrdiff_t>(hitsStart),
                                    vs.hits.end());
        vs.dialogContentCacheKey = key;
        vs.dialogContentCache.valid = true;
      } else {
        vs.hits.insert(vs.hits.end(), vs.dialogContentHits.begin(),
                       vs.dialogContentHits.end());
      }
      double tPop0 = steadyNowMsF();
      vs.dlgContentMs = tPop0 - tPush0;
      cairo_set_source_surface(cr, vs.dialogContentCache.surface, dlg.x, dlg.y);
      cairo_paint_with_alpha(cr, contentAlpha);
      if (kind == RightDialogKind::Wifi || kind == RightDialogKind::Bluetooth) {
        bool isWifi = (kind == RightDialogKind::Wifi);
        bool radioOn = isWifi ? svc.network.state().wifiEnabled
                              : svc.bluetooth.state().enabled;
        bool busyOrScan =
            isWifi ? (radioOn && (svc.network.state().wifiScanning ||
                                  !svc.network.state().connectingSsid.empty()))
                   : (radioOn &&
                      (svc.bluetooth.state().discovering ||
                       !svc.bluetooth.state().busyDevicePath.empty()));
        double barW = dlg.w * 0.56;
        drawIndeterminateProgressBar(cr, ap, dlg.x + (dlg.w - barW) * 0.5,
                                     dlg.y + 76.0, barW, busyOrScan, nowMs,
                                     contentAlpha);
      }
      vs.dlgPopPaintMs = steadyNowMsF() - tPop0;
    } else {
      vs.dlgContentMs = 0.0;
      vs.dlgPopPaintMs = 0.0;
    }
  } else {
    double tPush0 = steadyNowMsF();
    if (contentAlpha < 0.999)
      cairo_push_group(cr);
    double tContent0 = steadyNowMsF();
    vs.dlgPushGroupMs = tContent0 - tPush0;
    drawActiveDialogContent(cr, svc, dlg, kind, vs, nowMs, false);
    double tPop0 = steadyNowMsF();
    vs.dlgContentMs = tPop0 - tContent0;
    if (contentAlpha < 0.999) {
      cairo_pop_group_to_source(cr);
      cairo_paint_with_alpha(cr, contentAlpha);
    }
    vs.dlgPopPaintMs = steadyNowMsF() - tPop0;
  }
  cairo_restore(cr); // content transform/alpha
  cairo_restore(cr); // clip
  lui::drawRoundedRect(cr, curRect.x, curRect.y, curRect.w, curRect.h, curR,
                       Color{0, 0, 0, 0},
                       ap.colors.colLayer0Border.withAlpha(t), 1.0);
  if (vs.activeDialog == RightDialogKind::None)
    vs.hits.resize(hitsBeforeDialog);
}

} // namespace

void renderSidebarRight(cairo_t *cr, const BarServices &svc, int winW, int winH,
                        SidebarRightViewState &vs, uint64_t nowMs) {
  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  vs.hits.clear();
  double tBackdrop0 = steadyNowMsF();
  vs.dlgBackdropMs = 0.0;
  vs.dlgShadowMs = 0.0;
  vs.dlgPushGroupMs = 0.0;
  vs.dlgContentMs = 0.0;
  vs.dlgPopPaintMs = 0.0;

  double effSx = 1.0, effSy = 1.0;
  getEffectiveScale(cr, effSx, effSy);

  bool dialogVisible =
      (vs.activeDialog != RightDialogKind::None || vs.dialogFrac > 0.01);
  if (!dialogVisible &&
      (vs.backdropCache.surface || vs.dialogContentCache.surface)) {
    vs.releaseRenderCaches();
  }

  Rect card{kCardInsetLeft + vs.slideOffsetX, kCardInsetEdge,
            std::max(100.0, static_cast<double>(winW) - kCardInsetLeft -
                                kCardInsetEdge),
            std::max(200.0, static_cast<double>(winH) - kCardInsetEdge * 2.0)};

  auto drawBackdrop = [&](cairo_t *bcr) {
    lui::drawSoftShadow(bcr, card.x, card.y, card.w, card.h, 19.0,
                        ap.colors.colShadow, 10.0, 2.0);
    lui::drawRoundedRect(bcr, card.x, card.y, card.w, card.h, 19.0,
                         ap.colors.colLayer0, ap.colors.colLayer0Border, 1.0);
    pushHit(vs, SrHitKind::Card, card);

    double ix = card.x + kSidebarPad;
    double iy = card.y + kSidebarPad + 5.0;
    double iw = card.w - kSidebarPad * 2.0;

    // 1. SystemButtonRow (40px tall)
    double sysH = 40.0;
    drawSystemButtonRow(bcr, svc, Rect{ix, iy, iw, sysH}, vs);
    iy += sysH + kSidebarPad;

    // 2. QuickSliders (optional)
    double slidersH = drawQuickSliders(bcr, svc, ix, iy, iw, vs);
    if (slidersH > 0.0)
      iy += slidersH + kSidebarPad;

    // 3. QuickPanel (Android or Classic)
    double panelH = (cfg.quickTogglesStyle == "classic")
                        ? drawClassicQuickPanel(bcr, svc, ix, iy, iw, vs)
                        : drawAndroidQuickPanel(bcr, svc, ix, iy, iw, vs);
    iy += panelH + kSidebarPad;

    // 4. Widgets container (CenterWidgetGroup + BottomWidgetGroup)
    double widgetsH = std::max(60.0, card.y + card.h - kSidebarPad - iy);
    vs.widgetsAreaRect = {ix, iy, iw, widgetsH};

    double targetBottomH = vs.bottomCollapsed
                               ? 54.0
                               : (vs.bottomExpanded ? std::max(350.0, widgetsH)
                                                    : std::min(350.0, widgetsH));
    targetBottomH = std::min(targetBottomH, widgetsH);
    double bottomH = (vs.bottomHeightPx >= 0.0)
                         ? std::clamp(vs.bottomHeightPx, 54.0, widgetsH)
                         : targetBottomH;
    Rect bottomR{ix, card.y + card.h - kSidebarPad - bottomH, iw, bottomH};

    double centerH = std::max(0.0, bottomR.y - kSidebarPad - iy);
    double centerOp = vs.bottomExpanded && !vs.bottomCollapsed
                          ? std::clamp(vs.centerOpacity, 0.0, 1.0)
                          : std::clamp(vs.centerOpacity, 0.0, 1.0);
    if (vs.bottomHeightPx < 0.0)
      centerOp = (vs.bottomExpanded && !vs.bottomCollapsed) ? 0.0 : 1.0;

    if (centerOp > 0.01 && centerH > 55.0) {
      drawCenterNotifications(bcr, svc, Rect{ix, iy, iw, centerH}, vs, centerOp,
                              nowMs);
    }
    drawBottomWidgetGroup(bcr, svc, bottomR, vs);
  };

  if (dialogVisible && vs.useLiveAnims &&
      ensureCachedSurface(vs.backdropCache, static_cast<double>(winW),
                          static_cast<double>(winH), effSx, effSy)) {
    uint64_t bkey =
        computeBackdropKey(svc, winW, winH, effSx, effSy, vs);
    if (!vs.backdropCache.valid || vs.backdropCacheKey != bkey) {
      cairo_t *bcr = cairo_create(vs.backdropCache.surface);
      cairo_set_operator(bcr, CAIRO_OPERATOR_CLEAR);
      cairo_paint(bcr);
      cairo_set_operator(bcr, CAIRO_OPERATOR_OVER);
      drawBackdrop(bcr);
      cairo_destroy(bcr);
      cairo_surface_flush(vs.backdropCache.surface);
      vs.backdropHits = vs.hits;
      vs.backdropCacheKey = bkey;
      vs.backdropCache.valid = true;
    } else {
      vs.hits = vs.backdropHits;
    }
    cairo_set_source_surface(cr, vs.backdropCache.surface, 0.0, 0.0);
    cairo_paint(cr);
  } else {
    drawBackdrop(cr);
  }

  // 5. Modal dialog overlay
  vs.dlgBackdropMs = steadyNowMsF() - tBackdrop0;
  if (dialogVisible) {
    drawActiveDialog(cr, svc, card, vs, nowMs, effSx, effSy);
  }
}

SrHitZone hitTestSidebarRight(const SidebarRightViewState &vs, double x,
                              double y) {
  for (int i = static_cast<int>(vs.hits.size()) - 1; i >= 0; --i) {
    if (vs.hits[i].rect.contains(x, y))
      return vs.hits[i];
  }
  return {};
}

} // namespace lbar::sr
