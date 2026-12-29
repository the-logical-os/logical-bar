#include "sidebar_right/SidebarRightRenderInternal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace lbar::sr {

using namespace detail;

namespace detail {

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


void drawSwitchRow(ltk::Painter &p, const AppearancePalette &ap, const Rect &r,
                   const std::string &icon, const std::string &label,
                   bool checked, double hov, double press) {
  if (hov > 0.01) {
    p.fillRoundedRect(
        r, ltk::CornerRadii(ap.rounding.small),
        ap.colors.colLayer2Hover.withAlpha(ap.colors.colLayer2Hover.a * hov));
  }
  ui::drawSymbol(p, icon, ap.fontSize.larger, ap.colors.colOnLayer1,
                 r.x + 18.0, r.y + r.h * 0.5, 0.0);
  ui::UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.normal;
  topts.weight = 450;
  ui::drawUiText(p, label, ap.colors.colOnLayer1,
                 Rect{r.x + 40.0, r.y, r.w - 104.0, r.h}, topts);

  double sw = 48.0, sh = 28.0;
  double sx = r.x + r.w - sw - 6.0;
  double sy = r.y + (r.h - sh) * 0.5;
  Color trackCol = checked ? ap.colors.colPrimary : ap.colors.colLayer3;
  p.fillRoundedRect(Rect{sx, sy, sw, sh}, ltk::CornerRadii(sh * 0.5), trackCol);
  if (!checked) {
    p.strokeRoundedRect(Rect{sx, sy, sw, sh}, ltk::CornerRadii(sh * 0.5),
                        ap.colors.colOutlineVariant, 1.5);
  }
  double knobSz = checked ? (20.0 + press * 2.0) : (14.0 + press * 2.0);
  double kx = checked ? (sx + sw - knobSz - 4.0) : (sx + 7.0);
  double ky = sy + (sh - knobSz) * 0.5;
  Color knobCol = checked ? ap.colors.colOnPrimary : ap.m3.m3outline;
  p.fillRoundedRect(Rect{kx, ky, knobSz, knobSz},
                    ltk::CornerRadii(knobSz * 0.5), knobCol);
  if (checked) {
    ui::drawSymbol(p, "check", 13.0, ap.colors.colPrimary, kx + knobSz * 0.5,
                   ky + knobSz * 0.5, 0.0, 600);
  }
}


} // namespace detail

namespace {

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


void drawSystemButtonRow(ltk::Painter &p, const BarServices &svc, const Rect &area,
                         SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  const auto &cfg = svc.cfg.config();

  // Left uptime pill
  std::string upText = "Up " + (svc.resources.data().uptimeFormatted.empty()
                                    ? std::string("0m")
                                    : svc.resources.data().uptimeFormatted);
  double tw = ui::measureUiText(&p, upText, ap.fontFamily.main,
                                ap.fontSize.normal, 450)
                  .x;
  double upW = 24.0 + 25.0 + 8.0 + tw;
  Rect upRect{area.x, area.y, std::min(upW, area.w - 170.0), area.h};
  p.fillRoundedRect(upRect, ltk::CornerRadii(upRect.h * 0.5),
                    ap.colors.colLayer1);

  std::string distroSym = svc.sysInfo.data().distroIcon.empty()
                              ? "linux-symbolic"
                              : svc.sysInfo.data().distroIcon;
  ltk::Image ico =
      const_cast<IconTheme &>(svc.icons)
          .getTintedSymbolicAsset(distroSym, 50, ap.colors.colOnLayer0);
  double ix = upRect.x + 12.0;
  double iy = upRect.y + (upRect.h - 25.0) * 0.5;
  if (ico.valid()) {
    p.drawImage(ico, Rect{ix, iy, 25.0, 25.0}, ltk::ImageFit::Contain,
                ltk::CornerRadii(0.0));
  } else {
    ui::drawSymbol(p, "computer", 20.0, ap.colors.colOnLayer0, ix + 12.5,
                   upRect.y + upRect.h * 0.5, 0.0);
  }
  ui::UiTextOptions uopts;
  uopts.family = ap.fontFamily.main;
  uopts.sizePx = ap.fontSize.normal;
  uopts.weight = 450;
  ui::drawUiText(p, upText, ap.colors.colOnLayer0,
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
  p.fillRoundedRect(grpRect, ltk::CornerRadii(grpRect.h * 0.5),
                    ap.colors.colLayer1);

  double bx = grpRect.x + 4.0;
  for (size_t i = 0; i < btns.size(); ++i) {
    const auto &b = btns[i];
    int aid = kAnimSysBase + static_cast<int>(i);
    double h = vs.hoverAnims.hover(aid);
    double pr = vs.hoverAnims.press(aid);
    Rect br{bx, grpRect.y + 4.0, btnSz, btnSz};
    Color bg = b.toggled
                   ? stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                             ap.colors.colPrimaryActive, h, pr)
                   : stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer1Hover,
                             ap.colors.colLayer1Active, h, pr);
    double rad = std::clamp(btnSz * 0.5 - pr * 4.0, 6.0, btnSz * 0.5);
    if (bg.a > 0.001) {
      p.fillRoundedRect(br, ltk::CornerRadii(std::max(6.0, rad)), bg);
    }
    Color fg = b.toggled ? ap.colors.colOnPrimary : ap.colors.colOnLayer1;
    ui::drawSymbol(p, b.icon, 19.0, fg, br.x + br.w * 0.5, br.y + br.h * 0.5,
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

double drawQuickSliders(ltk::Painter &p, const BarServices &svc, double x,
                        double y, double w, SidebarRightViewState &vs) {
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
  p.fillRoundedRect(Rect{x, y, w, cardH}, ltk::CornerRadii(ap.rounding.normal),
                    ap.colors.colLayer1);

  double sy = y + vPad;
  double sw = w - hPad * 2.0;
  auto drawDragTooltip = [&](const Rect &sr, double normVal,
                             const std::string &lbl) {
    double cx = sr.x + 4.0 + std::clamp(normVal, 0.0, 1.0) * (sr.w - 8.0);
    ui::drawStyledTooltip(p, ap, lbl, cx, sr.y - 6.0, false, 160.0, 1.0);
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
    ui::drawM3Slider(p, ap, sp);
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
    ui::drawM3Slider(p, ap, sp);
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
    ui::drawM3Slider(p, ap, sp);
    if (drag) {
      drawDragTooltip(
          sp.rect, sp.value,
          std::to_string(static_cast<int>(std::round(sp.value * 100.0))) + "%");
    }
    pushHit(vs, SrHitKind::SliderMic, sp.rect);
  }
  return cardH;
}

double drawAndroidQuickPanel(ltk::Painter &p, const BarServices &svc, double x,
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

  Rect panelRect{x, y, w, cardH};
  p.save();
  p.fillRoundedRect(panelRect, ltk::CornerRadii(ap.rounding.normal),
                    ap.colors.colLayer1);
  p.clipRoundedRect(panelRect, ltk::CornerRadii(ap.rounding.normal));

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

    p.save();
    if (isFloating) {
      double tcx = tile.x + tile.w * 0.5;
      double tcy = tile.y + tile.h * 0.5;
      p.translate(tcx, tcy);
      p.scale(1.05, 1.05);
      p.translate(-tcx, -tcy);
    }

    if (isFloating) {
      p.drawShadow(drawTile, ltk::CornerRadii(r), ap.colors.colShadow, 14.0,
                   5.0);
    }
    p.fillRoundedRect(drawTile, ltk::CornerRadii(r),
                      bg.withAlpha(bg.a * alpha));
    if (isFloating) {
      p.strokeRoundedRect(drawTile, ltk::CornerRadii(r), ap.colors.colPrimary,
                          1.5);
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
        p.fillRoundedRect(iconBox, ltk::CornerRadii(iconR),
                          ibg.withAlpha(ibg.a * alpha));
      }
      Color iconFg =
          Color::mix(ap.colors.colOnPrimary,
                     hasSplit ? ap.colors.colOnLayer3 : ap.colors.colOnLayer2,
                     togColorT);
      ui::drawSymbol(p, tm.icon, 22.0, iconFg.withAlpha(iconFg.a * alpha),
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
        ui::drawUiText(p, tm.name, textFg,
                       Rect{tx, tTopY + 11.0, textW, 18.0}, nameOpts);
        ui::UiTextOptions subOpts;
        subOpts.family = ap.fontFamily.main;
        subOpts.sizePx = ap.fontSize.smaller;
        subOpts.weight = 400;
        subOpts.alpha = alpha * 0.9;
        ui::drawUiText(p, tm.statusText, textFg,
                       Rect{tx, tTopY + 28.0, textW, 17.0}, subOpts);
      } else {
        ui::drawUiText(p, tm.name, textFg,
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
      ui::drawSymbol(p, tm.icon, 24.0, fg.withAlpha(fg.a * alpha),
                     drawTile.x + drawTile.w * 0.5,
                     drawTile.y + drawTile.h * 0.5, togColorT);
      if (!isFloating) {
        pushHit(vs, SrHitKind::ToggleTile, tile, globalIdx, entry.type,
                tileAnimId);
      }
    }
    p.restore();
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
        ui::drawDashedRoundedRect(
            p,
            Rect{targetRect.x + 1.0, targetRect.y + 1.0, targetRect.w - 2.0,
                 targetRect.h - 2.0},
            ap.rounding.large, ap.colors.colPrimary.withAlpha(0.12),
            ap.colors.colPrimary.withAlpha(0.7), 1.5, 5.0, 4.0);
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
    ui::drawDivider(p, x + cellH * 0.5, divY, w - cellH, false,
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
  p.restore();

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

double drawClassicQuickPanel(ltk::Painter &p, const BarServices &svc, double x,
                             double y, double w, SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  const auto &types = svc.quickToggles.classicTypes();
  double pad = 5.0;
  double gap = 5.0;
  double btnSz = 42.0;
  double grpW = types.size() * btnSz + (types.size() - 1) * gap + pad * 2.0;
  double gx = x + (w - grpW) * 0.5;
  double grpH = btnSz + pad * 2.0;
  p.fillRoundedRect(Rect{gx, y, grpW, grpH}, ltk::CornerRadii(grpH * 0.5),
                    ap.colors.colLayer1);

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
    p.fillRoundedRect(drawR, ltk::CornerRadii(rad), bg);
    ui::drawSymbol(p, tm.icon, 20.0, fg, drawR.x + drawR.w * 0.5,
                   drawR.y + drawR.h * 0.5, togColorT);
    pushHit(vs, SrHitKind::ToggleTile, br, static_cast<int>(i), types[i], aid);
    bx += btnSz + gap;
  }
  return grpH;
}


} // namespace

void renderSidebarRight(ltk::Painter &p, const BarServices &svc, int winW,
                        int winH, SidebarRightViewState &vs, uint64_t nowMs,
                        double scale) {
  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  vs.hits.clear();
  double tBackdrop0 = steadyNowMsF();
  vs.dlgBackdropMs = 0.0;
  vs.dlgShadowMs = 0.0;
  vs.dlgPushGroupMs = 0.0;
  vs.dlgContentMs = 0.0;
  vs.dlgPopPaintMs = 0.0;

  double effScale = std::max(0.5, scale);

  bool dialogVisible =
      (vs.activeDialog != RightDialogKind::None || vs.dialogFrac > 0.01);
  if (!dialogVisible &&
      (vs.backdropCache.image.valid() || vs.dialogContentCache.image.valid())) {
    vs.releaseRenderCaches();
  }

  Rect card{kCardInsetLeft + vs.slideOffsetX, kCardInsetEdge,
            std::max(100.0, static_cast<double>(winW) - kCardInsetLeft -
                                kCardInsetEdge),
            std::max(200.0, static_cast<double>(winH) - kCardInsetEdge * 2.0)};

  auto drawBackdrop = [&](ltk::Painter &bp) {
    bp.drawShadow(card, ltk::CornerRadii(19.0), ap.colors.colShadow, 10.0, 2.0);
    bp.fillRoundedRect(card, ltk::CornerRadii(19.0), ap.colors.colLayer0);
    bp.strokeRoundedRect(card, ltk::CornerRadii(19.0),
                         ap.colors.colLayer0Border, 1.0);
    pushHit(vs, SrHitKind::Card, card);

    double ix = card.x + kSidebarPad;
    double iy = card.y + kSidebarPad + 5.0;
    double iw = card.w - kSidebarPad * 2.0;

    // 1. SystemButtonRow (40px tall)
    double sysH = 40.0;
    drawSystemButtonRow(bp, svc, Rect{ix, iy, iw, sysH}, vs);
    iy += sysH + kSidebarPad;

    // 2. QuickSliders (optional)
    double slidersH = drawQuickSliders(bp, svc, ix, iy, iw, vs);
    if (slidersH > 0.0)
      iy += slidersH + kSidebarPad;

    // 3. QuickPanel (Android or Classic)
    double panelH = (cfg.quickTogglesStyle == "classic")
                        ? drawClassicQuickPanel(bp, svc, ix, iy, iw, vs)
                        : drawAndroidQuickPanel(bp, svc, ix, iy, iw, vs);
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
    double centerOp = std::clamp(vs.centerOpacity, 0.0, 1.0);
    if (vs.bottomHeightPx < 0.0)
      centerOp = (vs.bottomExpanded && !vs.bottomCollapsed) ? 0.0 : 1.0;

    if (centerOp > 0.01 && centerH > 55.0) {
      drawCenterNotifications(bp, svc, Rect{ix, iy, iw, centerH}, vs, centerOp,
                              nowMs);
    }
    drawBottomWidgetGroup(bp, svc, bottomR, vs, effScale);
  };

  if (dialogVisible && vs.useLiveAnims && winW > 0 && winH > 0) {
    uint64_t bkey = computeBackdropKey(svc, winW, winH, effScale, vs);
    int reqW = std::max(1, static_cast<int>(std::ceil(winW * effScale)));
    int reqH = std::max(1, static_cast<int>(std::ceil(winH * effScale)));
    bool cacheOk = vs.backdropCache.valid && vs.backdropCache.image.valid() &&
                   vs.backdropCacheKey == bkey &&
                   vs.backdropCache.pixW == reqW &&
                   vs.backdropCache.pixH == reqH &&
                   std::abs(vs.backdropCache.scale - effScale) < 1e-4;
    if (!cacheOk) {
      ltk::Painter bp = ltk::Painter::createOffscreen(winW, winH, effScale);
      if (bp.valid()) {
        bp.clear();
        drawBackdrop(bp);
        vs.backdropCache.image = bp.snapshotImage();
        vs.backdropCache.pixW = reqW;
        vs.backdropCache.pixH = reqH;
        vs.backdropCache.scale = effScale;
        vs.backdropCache.logicalW = winW;
        vs.backdropCache.logicalH = winH;
        vs.backdropHits = vs.hits;
        vs.backdropCacheKey = bkey;
        vs.backdropCache.valid = vs.backdropCache.image.valid();
      } else {
        drawBackdrop(p);
      }
    } else {
      vs.hits = vs.backdropHits;
    }
    if (vs.backdropCache.image.valid()) {
      p.drawImage(vs.backdropCache.image,
                  Rect{0.0, 0.0, static_cast<double>(winW),
                       static_cast<double>(winH)},
                  ltk::ImageFit::Fill, ltk::CornerRadii(0.0));
    }
  } else {
    drawBackdrop(p);
  }

  // 5. Modal dialog overlay
  vs.dlgBackdropMs = steadyNowMsF() - tBackdrop0;
  if (dialogVisible) {
    drawActiveDialog(p, svc, card, vs, nowMs, effScale);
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
