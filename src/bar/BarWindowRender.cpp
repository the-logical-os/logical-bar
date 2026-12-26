#include "bar/BarWindowRender.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

namespace lbar::bar {

const std::vector<std::string> &knownBarWidgetIds() {
  static const std::vector<std::string> kIds = {
      "sidebarLeft", "activeWindow", "resources", "media",
      "workspaces",  "clock",        "utilButtons", "battery",
      "weather",     "tray",         "recording", "sidebarRight",
      "spacer",
  };
  return kIds;
}

bool isKnownBarWidgetId(const std::string &id) {
  const auto &ids = knownBarWidgetIds();
  return std::find(ids.begin(), ids.end(), id) != ids.end();
}

namespace {

constexpr double kWsButtonW = 26.0;
constexpr double kWsActiveMargin = 2.0;
constexpr double kWsActiveSize = kWsButtonW - kWsActiveMargin * 2.0; // 22
constexpr double kWsIconSize = kWsButtonW * 0.69;                    // 17.94
constexpr double kWsIconSizeShrinked = kWsButtonW * 0.55;            // 14.3
constexpr double kWsIconMarginShrinked = -1.5;
constexpr double kBarGroupPad = 5.0;

void drawScrollHint(cairo_t *cr, const AppearancePalette &ap, double x,
                    double cy, const std::string &icon, bool alignRight,
                    double alpha) {
  if (alpha <= 0.01)
    return;
  double iconX = alignRight ? (x - 7.0) : (x + 7.0);
  Color col = ap.colors.colSubtext.withAlpha(alpha);
  ui::drawSymbol(cr, "keyboard_arrow_up", 14.0, col, iconX, cy - 9.0, 0.0);
  ui::drawSymbol(cr, icon, 14.0, col, iconX, cy, 0.0);
  ui::drawSymbol(cr, "keyboard_arrow_down", 14.0, col, iconX, cy + 9.0, 0.0);
}

void drawBarGroupBg(cairo_t *cr, const AppearancePalette &ap, const Rect &r,
                    bool borderless) {
  if (borderless || r.w <= 1.0)
    return;
  lui::drawRoundedRect(cr, r.x, r.y + 4.0, r.w, std::max(0.0, r.h - 8.0),
                       ap.rounding.small, ap.colors.colLayer1);
}

void drawVerticalSeparator(cairo_t *cr, const AppearancePalette &ap, double x,
                           double barY, double barH) {
  double margin = ap.sizes.baseBarHeight / 3.0;
  ui::drawDivider(cr, x, barY + margin, barH - margin * 2.0, true,
                  ap.colors.colOutlineVariant);
}

double effPresenceRaw(double snapVal, bool cond) {
  if (snapVal < 0.0)
    return cond ? 1.0 : 0.0;
  return std::max(0.0, snapVal);
}

double effPresence(double snapVal, bool cond) {
  return std::clamp(effPresenceRaw(snapVal, cond), 0.0, 1.0);
}

void boxBlurArgb32Pass(const std::vector<uint8_t> &src,
                       std::vector<uint8_t> &dst, int w, int h, int radius,
                       bool horizontal) {
  if (radius <= 0) {
    dst = src;
    return;
  }
  const int win = radius * 2 + 1;
  const int outer = horizontal ? h : w;
  const int inner = horizontal ? w : h;
  for (int o = 0; o < outer; ++o) {
    int sum[4] = {0, 0, 0, 0};
    for (int k = -radius; k <= radius; ++k) {
      int i = std::clamp(k, 0, inner - 1);
      int idx = horizontal ? ((o * w + i) * 4) : ((i * w + o) * 4);
      sum[0] += src[idx + 0];
      sum[1] += src[idx + 1];
      sum[2] += src[idx + 2];
      sum[3] += src[idx + 3];
    }
    for (int i = 0; i < inner; ++i) {
      int dstIdx = horizontal ? ((o * w + i) * 4) : ((i * w + o) * 4);
      dst[dstIdx + 0] = static_cast<uint8_t>((sum[0] + radius) / win);
      dst[dstIdx + 1] = static_cast<uint8_t>((sum[1] + radius) / win);
      dst[dstIdx + 2] = static_cast<uint8_t>((sum[2] + radius) / win);
      dst[dstIdx + 3] = static_cast<uint8_t>((sum[3] + radius) / win);

      int remI = std::clamp(i - radius, 0, inner - 1);
      int addI = std::clamp(i + radius + 1, 0, inner - 1);
      int remIdx = horizontal ? ((o * w + remI) * 4) : ((remI * w + o) * 4);
      int addIdx = horizontal ? ((o * w + addI) * 4) : ((addI * w + o) * 4);
      sum[0] += src[addIdx + 0] - src[remIdx + 0];
      sum[1] += src[addIdx + 1] - src[remIdx + 1];
      sum[2] += src[addIdx + 2] - src[remIdx + 2];
      sum[3] += src[addIdx + 3] - src[remIdx + 3];
    }
  }
}

void boxBlur2Pass(std::vector<uint8_t> &buf, std::vector<uint8_t> &tmp, int w,
                  int h, int radius) {
  if (radius <= 0)
    return;
  for (int pass = 0; pass < 2; ++pass) {
    boxBlurArgb32Pass(buf, tmp, w, h, radius, true);
    boxBlurArgb32Pass(tmp, buf, w, h, radius, false);
  }
}

void blurArgb32Surface(cairo_surface_t *surf, double radiusPx) {
  if (!surf || radiusPx <= 0.05)
    return;
  cairo_surface_flush(surf);
  int w = cairo_image_surface_get_width(surf);
  int h = cairo_image_surface_get_height(surf);
  int stride = cairo_image_surface_get_stride(surf);
  uint8_t *data = cairo_image_surface_get_data(surf);
  if (!data || w <= 0 || h <= 0)
    return;

  const size_t rowBytes = static_cast<size_t>(w) * 4;
  const size_t totalBytes = rowBytes * static_cast<size_t>(h);
  thread_local std::vector<uint8_t> buf0;
  thread_local std::vector<uint8_t> buf1;
  thread_local std::vector<uint8_t> tmp;
  buf0.resize(totalBytes);
  tmp.resize(totalBytes);
  for (int y = 0; y < h; ++y) {
    std::memcpy(buf0.data() + static_cast<size_t>(y) * rowBytes,
                data + y * stride, rowBytes);
  }

  int r0 = std::max(0, static_cast<int>(std::floor(radiusPx)));
  double frac = radiusPx - static_cast<double>(r0);
  if (frac < 0.02) {
    boxBlur2Pass(buf0, tmp, w, h, r0);
  } else {
    buf1 = buf0;
    boxBlur2Pass(buf0, tmp, w, h, r0);
    boxBlur2Pass(buf1, tmp, w, h, r0 + 1);
    for (size_t i = 0; i < totalBytes; ++i) {
      buf0[i] = static_cast<uint8_t>(
          std::round(buf0[i] * (1.0 - frac) + buf1[i] * frac));
    }
  }
  for (int y = 0; y < h; ++y) {
    std::memcpy(data + y * stride,
                buf0.data() + static_cast<size_t>(y) * rowBytes, rowBytes);
  }
  cairo_surface_mark_dirty(surf);
}

bool isFlexibleWidget(const std::string &id) {
  return id == "media" || id == "clock" || id == "activeWindow" ||
         id == "tray" || id == "spacer";
}

bool isStandalonePillWidget(const std::string &id) {
  return id == "resources" || id == "media" || id == "workspaces" ||
         id == "clock" || id == "utilButtons" || id == "battery" ||
         id == "weather";
}

bool hasWidgetInList(const std::vector<std::string> &list,
                     const std::string &id) {
  return std::find(list.begin(), list.end(), id) != list.end();
}

} // namespace

BarLayoutMetrics computeBarLayout(cairo_t *cr, BarServices &svc,
                                  const std::string &monitorName, int winW,
                                  int winH, const BarAnimSnapshot &anim) {
  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  const auto &lay = cfg.barLayout;
  BarLayoutMetrics m{};
  m.winW = winW;
  m.winH = winH;

  if (winW <= static_cast<int>(ap.sizes.barHellaShortenScreenWidthThreshold))
    m.useShortenedForm = 2;
  else if (winW <= static_cast<int>(ap.sizes.barShortenScreenWidthThreshold))
    m.useShortenedForm = 1;
  else
    m.useShortenedForm = 0;

  m.barContentH = ap.sizes.barHeight;
  m.barContentY =
      cfg.bottom ? (winH - m.barContentH - anim.barSlideOffset)
                 : anim.barSlideOffset;

  double bgMargin = (cfg.cornerStyle == 1) ? ap.sizes.hyprlandGapsOut : 0.0;
  m.barBgRect = {bgMargin, m.barContentY + bgMargin, winW - bgMargin * 2.0,
                 m.barContentH - bgMargin * 2.0};

  m.centerSideW = (m.useShortenedForm == 2)
                      ? ap.sizes.barCenterSideModuleWidthHellaShortened
                      : (m.useShortenedForm == 1)
                            ? ap.sizes.barCenterSideModuleWidthShortened
                            : (cfg.verbose ? 360.0 : 140.0);

  // Active workspace / monitor metadata
  int activeWs = svc.hyprland.activeWorkspaceForMonitor(monitorName);
  m.wsShown = std::max(1, cfg.wsShown);
  m.wsGroup = (std::max(1, activeWs) - 1) / m.wsShown;
  m.activeWsIndex = (std::max(1, activeWs) - 1) % m.wsShown;
  m.wsButtonW = kWsButtonW;
  m.specialWsName = svc.hyprland.specialWorkspaceName(monitorName);

  // --- Intrinsic widget measurements ---
  const auto &res = svc.resources.data();
  const auto &mpris = svc.mpris.state();
  bool hasTrack = !mpris.trackTitle.empty();
  m.showSwap = (cfg.resourcesAlwaysShowSwap && res.swapUsedPct > 0.0) ||
               !hasTrack || (m.useShortenedForm == 2);
  m.showCpu =
      cfg.resourcesAlwaysShowCpu || !hasTrack || (m.useShortenedForm == 2);
  m.showMedia = (m.useShortenedForm < 2);
  m.showDate = cfg.verbose && (m.useShortenedForm < 2);
  m.showUtilButtons = cfg.verbose && (m.useShortenedForm == 0);
  m.showBattery = (m.useShortenedForm < 2) && svc.battery.state().available;
  m.showLeftBtn =
      (cfg.policyAi != 0) || cfg.translatorEnable || (cfg.policyWeeb != 0);
  m.showActiveWindow = (m.useShortenedForm == 0);

  double num100W = ui::measureUiText(cr, "100", ap.fontFamily.main,
                                     ap.fontSize.small, 450, 100)
                       .x;
  double oneResW = 20.0 + 2.0 + num100W;
  int resCount = 1 + (m.showSwap ? 1 : 0) + (m.showCpu ? 1 : 0);
  double resInnerW = resCount * oneResW + (resCount - 1) * 6.0;
  double resTotalW = resInnerW + 4.0 * 2.0;

  double wsContentW = m.wsShown * kWsButtonW;

  std::vector<BarHitKind> enabledUtils;
  if (m.showUtilButtons) {
    if (cfg.showScreenSnip)
      enabledUtils.push_back(BarHitKind::UtilScreenSnip);
    if (cfg.showColorPicker)
      enabledUtils.push_back(BarHitKind::UtilColorPicker);
    if (cfg.showKeyboardToggle)
      enabledUtils.push_back(BarHitKind::UtilKeyboard);
    if (cfg.showMicToggle)
      enabledUtils.push_back(BarHitKind::UtilMic);
    if (cfg.showDarkModeToggle)
      enabledUtils.push_back(BarHitKind::UtilDarkMode);
    if (cfg.showPerformanceProfileToggle)
      enabledUtils.push_back(BarHitKind::UtilPowerProfile);
  }
  double utilBtnSz = 26.0;
  double utilBtnGap = 4.0;
  double utilTotalW =
      enabledUtils.empty()
          ? 0.0
          : (enabledUtils.size() * utilBtnSz +
             (enabledUtils.size() - 1) * utilBtnGap + utilBtnGap * 2.0);

  double leftBtnSz = 19.5 + 5.0 * 2.0; // 29.5

  // rightSidebarButton indicators width (presence-scaled)
  double sinkP = effPresence(anim.sinkMutedPresence, svc.audio.state().sinkMuted);
  double srcP =
      effPresence(anim.sourceMutedPresence, svc.audio.state().sourceMuted);
  double notifP = effPresence(
      anim.notifPresence,
      svc.notifications.silent() || svc.notifications.unread() > 0);
  double btP =
      effPresence(anim.bluetoothPresence, svc.bluetooth.state().available);
  double recP =
      effPresence(anim.recordingPresence, svc.recording.state().active);

  const auto &xkb = svc.hyprland.xkb();
  bool showLayout = (xkb.layoutCodes.size() > 1) ||
                    (xkb.layoutCodes.empty() && !xkb.currentLayoutCode.empty());
  std::string layoutCode =
      !xkb.currentLayoutCode.empty()
          ? xkb.currentLayoutCode
          : (xkb.layoutCodes.empty() ? "" : xkb.layoutCodes.front());
  std::string layoutAbbr = showLayout ? abbreviateLayoutCode(layoutCode) : "";
  double layoutFsz = (layoutAbbr.find('\n') != std::string::npos)
                         ? ap.fontSize.smallie
                         : ap.fontSize.small;
  double layoutW = 0.0;
  if (showLayout) {
    layoutW = std::max(
        16.0,
        std::ceil(
            ui::measureUiText(cr, layoutAbbr, ap.fontFamily.main, layoutFsz, 450)
                .x) +
            2.0);
    if (anim.layoutAnimatedW >= 0.0)
      layoutW = std::max(16.0, anim.layoutAnimatedW);
  }

  double indGap = 15.0;
  double indW = 0.0;
  double layoutRelX = 0.0;
  auto addInd = [&](double w, double p) {
    if (p <= 0.005)
      return;
    if (indW > 0.0)
      indW += indGap * p;
    indW += w * p;
  };
  addInd(ap.fontSize.larger, sinkP);
  addInd(ap.fontSize.larger, srcP);
  if (showLayout) {
    if (indW > 0.0)
      indW += indGap;
    layoutRelX = indW;
    indW += layoutW;
  }
  addInd(ap.fontSize.larger, notifP);
  addInd(ap.fontSize.larger, 1.0); // Network always shown
  addInd(ap.fontSize.larger, btP);
  double rBtnW = indW + 10.0 * 2.0;
  double rBtnH = ap.fontSize.larger + 5.0 * 2.0; // 29px

  double recW = 0.0;
  if (recP > 0.01) {
    double dw =
        ui::measureUiText(cr, svc.recording.state().formattedDuration,
                          ap.fontFamily.numbers, ap.fontSize.small, 500, 0)
            .x;
    recW = ((svc.recording.state().paused ? 16.0 : 8.0) + 6.0 + dw + 16.0) *
           recP;
  }

  double weatherW = 0.0;
  if (cfg.weatherEnable) {
    const auto &wd = svc.weather.data();
    double tw = ui::measureUiText(cr, wd.temp, ap.fontFamily.main,
                                  ap.fontSize.small, 450)
                    .x;
    weatherW = ap.fontSize.large + 4.0 + tw + 10.0 * 2.0 + kBarGroupPad * 2.0;
  }

  auto widgetVisible = [&](const std::string &id) -> bool {
    if (!isKnownBarWidgetId(id))
      return false;
    if (id == "sidebarLeft")
      return m.showLeftBtn;
    if (id == "activeWindow")
      return m.showActiveWindow;
    if (id == "resources")
      return true;
    if (id == "media")
      return m.showMedia;
    if (id == "workspaces")
      return true;
    if (id == "clock")
      return true;
    if (id == "utilButtons")
      return !enabledUtils.empty();
    if (id == "battery")
      return m.showBattery;
    if (id == "weather")
      return cfg.weatherEnable && weatherW > 0.0;
    if (id == "tray")
      return m.useShortenedForm == 0;
    if (id == "recording")
      return recP > 0.01 && recW > 0.0;
    if (id == "sidebarRight")
      return true;
    return false;
  };

  auto widgetFixedWidth = [&](const std::string &id) -> double {
    if (id == "sidebarLeft")
      return leftBtnSz;
    if (id == "resources")
      return resTotalW;
    if (id == "workspaces")
      return wsContentW;
    if (id == "utilButtons")
      return utilTotalW;
    if (id == "battery")
      return 30.0;
    if (id == "weather")
      return weatherW;
    if (id == "recording")
      return recW;
    if (id == "sidebarRight")
      return rBtnW;
    return 0.0;
  };

  auto populateTrayInRect = [&](const Rect &alloc, bool alignRight) {
    m.showTray = false;
    m.pinnedTray.clear();
    m.unpinnedTray.clear();
    m.trayItemRects.clear();
    m.trayOverflowRect = {};
    m.trayBoundsRect = {};
    if (m.useShortenedForm != 0 || alloc.w <= 4.0)
      return;

    const auto &trayOrd = anim.trayOrderOverride.empty()
                              ? cfg.trayOrder
                              : anim.trayOrderOverride;
    auto pinned = svc.tray.pinnedItems(
        cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
        trayOrd);
    auto unpinned = svc.tray.unpinnedItems(
        cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
        cfg.trayOrder);
    bool wantOverflow = !unpinned.empty() || anim.trayDragging;
    double ovP = effPresence(anim.trayOverflowPresence, wantOverflow);
    if (pinned.empty() && ovP <= 0.01 && anim.disappearingTray.empty())
      return;

    double dotW = ui::measureUiText(cr, "•", ap.fontFamily.main,
                                    ap.fontSize.larger, 450)
                      .x;
    double leftLimit = alloc.x;
    double tCursor = alloc.x + alloc.w - dotW;
    if (!alignRight) {
      // Compute needed width so left-aligned tray hugs leftLimit cleanly
      double need = dotW + 15.0;
      for (size_t i = 0; i < pinned.size(); ++i) {
        double ip = 1.0;
        auto pit = anim.trayPresenceByService.find(pinned[i]->service);
        if (pit != anim.trayPresenceByService.end())
          ip = std::clamp(pit->second, 0.0, 1.0);
        else if (i < anim.trayPresence.size())
          ip = std::clamp(anim.trayPresence[i], 0.0, 1.0);
        need += 20.0 * ip + 15.0 * ip;
      }
      if (ovP > 0.01)
        need += 24.0 * ovP;
      tCursor = std::min(alloc.x + alloc.w, leftLimit + need) - dotW;
    }
    if (tCursor < leftLimit)
      return;

    tCursor -= 15.0;
    std::vector<TrayItemInfo> fitPinned;
    std::vector<Rect> fitRects;
    for (int i = static_cast<int>(pinned.size()) - 1; i >= 0; --i) {
      double ip = 1.0;
      auto pit = anim.trayPresenceByService.find(pinned[i]->service);
      if (pit != anim.trayPresenceByService.end()) {
        ip = std::clamp(pit->second, 0.0, 1.0);
      } else if (static_cast<size_t>(i) < anim.trayPresence.size()) {
        ip = std::clamp(anim.trayPresence[i], 0.0, 1.0);
      }
      double slotW = 20.0 * ip;
      double ix = tCursor - slotW;
      if (ix < leftLimit)
        break;
      double iy = m.barContentY + (m.barContentH - 20.0) * 0.5;
      TrayItemInfo copy = *pinned[i];
      copy.pixmap = nullptr;
      fitPinned.insert(fitPinned.begin(), std::move(copy));
      fitRects.insert(fitRects.begin(), Rect{ix, iy, 20.0, 20.0});
      tCursor = ix - 15.0 * ip;
    }
    bool showOverflow = false;
    if (ovP > 0.01) {
      double ow = 24.0 * ovP;
      double ox = tCursor - ow;
      if (ox >= leftLimit) {
        double oy = m.barContentY + (m.barContentH - 24.0) * 0.5;
        m.trayOverflowRect = {ox, oy, 24.0, 24.0};
        showOverflow = true;
      }
    }
    if (!fitPinned.empty() || showOverflow || !anim.disappearingTray.empty()) {
      m.pinnedTray = std::move(fitPinned);
      m.trayItemRects = std::move(fitRects);
      if (showOverflow) {
        m.unpinnedTray.reserve(unpinned.size());
        for (const auto *u : unpinned) {
          TrayItemInfo copy = *u;
          copy.pixmap = nullptr;
          m.unpinnedTray.push_back(std::move(copy));
        }
      }
      double dotRight = alignRight ? (alloc.x + alloc.w)
                                   : std::min(alloc.x + alloc.w,
                                              (m.trayItemRects.empty()
                                                   ? (m.trayOverflowRect.x +
                                                      m.trayOverflowRect.w)
                                                   : (m.trayItemRects.back().x +
                                                      m.trayItemRects.back().w)) +
                                                  15.0 + dotW);
      double trayMinX = dotRight;
      if (showOverflow && m.trayOverflowRect.w > 0.0)
        trayMinX = std::min(trayMinX, m.trayOverflowRect.x);
      if (!m.trayItemRects.empty())
        trayMinX = std::min(trayMinX, m.trayItemRects.front().x);
      if (dotRight > trayMinX) {
        m.trayBoundsRect = {trayMinX, m.barContentY, dotRight - trayMinX,
                            m.barContentH};
      }
      m.showTray = true;
    }
  };

  auto recordPlacement = [&](const std::string &id, BarZone zone,
                             const Rect &r) {
    m.placements.push_back({id, zone, r});
    if (id == "sidebarLeft") {
      m.leftBtnRect = {r.x, m.barContentY + (m.barContentH - leftBtnSz) * 0.5,
                       leftBtnSz, leftBtnSz};
    } else if (id == "activeWindow") {
      m.activeWindowRect = r;
    } else if (id == "resources") {
      m.resourcesRect = r;
    } else if (id == "media") {
      m.mediaRect = r;
    } else if (id == "workspaces") {
      m.workspacesRect = r;
    } else if (id == "clock") {
      m.clockRect = r;
    } else if (id == "utilButtons") {
      m.utilButtons.clear();
      double ux = r.x + utilBtnGap;
      double uy = m.barContentY + (m.barContentH - utilBtnSz) * 0.5;
      for (auto k : enabledUtils) {
        m.utilButtons.push_back({k, Rect{ux, uy, utilBtnSz, utilBtnSz}});
        ux += utilBtnSz + utilBtnGap;
      }
    } else if (id == "battery") {
      m.batteryRect = r;
    } else if (id == "weather") {
      m.showWeather = true;
      m.weatherGroupRect = r;
    } else if (id == "recording") {
      double rh = 26.0;
      m.recordingRect = {r.x, m.barContentY + (m.barContentH - rh) * 0.5, r.w,
                         rh};
    } else if (id == "sidebarRight") {
      m.rightSidebarBtnRect = {
          r.x, m.barContentY + (m.barContentH - rBtnH) * 0.5, rBtnW, rBtnH};
      if (showLayout) {
        m.layoutIndicatorRect = {m.rightSidebarBtnRect.x + 10.0 + layoutRelX,
                                 m.rightSidebarBtnRect.y, layoutW,
                                 m.rightSidebarBtnRect.h};
      }
    } else if (id == "tray") {
      populateTrayInRect(r, zone == BarZone::Right);
    }
  };

  auto layoutGroupStrip = [&](const std::vector<std::string> &ids, BarZone zone,
                              double startX, double availW, double baseGap) {
    std::vector<std::string> active;
    for (const auto &id : ids) {
      if (id == "spacer" || widgetVisible(id))
        active.push_back(id);
    }
    if (active.empty() || availW <= 0.0)
      return;

    double fixedSum = 0.0;
    int flexCount = 0;
    for (const auto &id : active) {
      if (isFlexibleWidget(id))
        ++flexCount;
      else
        fixedSum += widgetFixedWidth(id);
    }
    double gapsSum = 0.0;
    for (size_t i = 1; i < active.size(); ++i) {
      double g = (zone == BarZone::Left && active[i - 1] == "sidebarLeft" &&
                  active[i] == "activeWindow")
                     ? 10.0
                     : baseGap;
      gapsSum += g;
    }
    double flexW =
        (flexCount > 0)
            ? std::max(0.0, (availW - fixedSum - gapsSum) / flexCount)
            : 0.0;

    double cursor = startX;
    for (size_t i = 0; i < active.size(); ++i) {
      const auto &id = active[i];
      double w = isFlexibleWidget(id) ? flexW : widgetFixedWidth(id);
      if (id != "spacer" && w > 0.0) {
        recordPlacement(id, zone, Rect{cursor, m.barContentY, w, m.barContentH});
      }
      cursor += w;
      if (i + 1 < active.size()) {
        double g = (zone == BarZone::Left && id == "sidebarLeft" &&
                    active[i + 1] == "activeWindow")
                       ? 10.0
                       : baseGap;
        cursor += g;
      }
    }
  };

  // --- Middle section (centerLeft | center | centerRight) ---
  auto hasVisibleIn = [&](const std::vector<std::string> &ids) {
    for (const auto &id : ids) {
      if (widgetVisible(id))
        return true;
    }
    return false;
  };
  m.showLeftCenterGroup = hasVisibleIn(lay.centerLeft);
  m.showCenterGroup = hasVisibleIn(lay.center);
  m.showRightCenterGroup = hasVisibleIn(lay.centerRight);

  double middleGap = 4.0;
  double sepW = cfg.borderless ? (1.0 + middleGap * 2.0) : middleGap;

  double centerInnerW = 0.0;
  int centerVisCnt = 0;
  for (const auto &id : lay.center) {
    if (!widgetVisible(id))
      continue;
    if (centerVisCnt > 0)
      centerInnerW += 4.0;
    centerInnerW += isFlexibleWidget(id) ? 80.0 : widgetFixedWidth(id);
    ++centerVisCnt;
  }
  double centerGroupW =
      m.showCenterGroup ? (centerInnerW + kBarGroupPad * 2.0) : 0.0;
  double leftCenterW = m.showLeftCenterGroup ? m.centerSideW : 0.0;
  double rightCenterW = m.showRightCenterGroup ? m.centerSideW : 0.0;

  double totalMiddleW = 0.0;
  int grpCnt = 0;
  auto addGrpW = [&](double w) {
    if (w <= 0.0)
      return;
    if (grpCnt > 0)
      totalMiddleW += sepW;
    totalMiddleW += w;
    ++grpCnt;
  };
  addGrpW(leftCenterW);
  addGrpW(centerGroupW);
  addGrpW(rightCenterW);

  double midX = (winW - totalMiddleW) * 0.5;
  m.middleRect = {midX, m.barContentY, totalMiddleW, m.barContentH};

  double curMid = midX;
  if (m.showLeftCenterGroup) {
    m.leftCenterGroupRect = {curMid, m.barContentY, leftCenterW, m.barContentH};
    layoutGroupStrip(lay.centerLeft, BarZone::CenterLeft,
                     m.leftCenterGroupRect.x + kBarGroupPad,
                     std::max(0.0, leftCenterW - kBarGroupPad * 2.0), 4.0);
    curMid += leftCenterW + sepW;
  }
  if (m.showCenterGroup) {
    m.workspacesGroupRect = {curMid, m.barContentY, centerGroupW,
                             m.barContentH};
    layoutGroupStrip(lay.center, BarZone::Center,
                     m.workspacesGroupRect.x + kBarGroupPad,
                     std::max(0.0, centerGroupW - kBarGroupPad * 2.0), 4.0);
    curMid += centerGroupW + sepW;
  }
  if (m.showRightCenterGroup) {
    m.rightCenterGroupRect = {curMid, m.barContentY, rightCenterW,
                              m.barContentH};
    layoutGroupStrip(lay.centerRight, BarZone::CenterRight,
                     m.rightCenterGroupRect.x + kBarGroupPad,
                     std::max(0.0, rightCenterW - kBarGroupPad * 2.0), 4.0);
  }

  // --- Left region (0 .. midX) ---
  m.leftAreaRect = {0.0, m.barContentY, std::max(0.0, midX), m.barContentH};
  {
    double lStart = ap.rounding.screenRounding;
    double lEnd = std::max(lStart, m.leftAreaRect.w - ap.rounding.screenRounding);
    // Preserve exact offset when activeWindow is shown without sidebarLeft
    if (!hasWidgetInList(lay.left, "sidebarLeft") &&
        hasWidgetInList(lay.left, "activeWindow")) {
      lStart += 10.0;
    }
    double availL = std::max(0.0, lEnd - lStart);
    layoutGroupStrip(lay.left, BarZone::Left, lStart, availL, 4.0);
  }

  // --- Right region (rightStart .. winW) ---
  double rightStart = m.middleRect.x + m.middleRect.w;
  m.rightAreaRect = {rightStart, m.barContentY,
                     std::max(0.0, static_cast<double>(winW) - rightStart),
                     m.barContentH};
  {
    auto spIt = std::find(lay.right.begin(), lay.right.end(), "spacer");
    std::vector<std::string> leftCluster;
    std::vector<std::string> rightCluster;
    if (spIt != lay.right.end()) {
      leftCluster.assign(lay.right.begin(), spIt);
      rightCluster.assign(spIt + 1, lay.right.end());
    } else {
      rightCluster = lay.right;
    }

    // Place right-aligned cluster first (right-to-left) so left cluster can check remaining room
    double rCursor = static_cast<double>(winW) - ap.rounding.screenRounding;
    // Measure minimum left edge of leftCluster if present (e.g. weather)
    double leftClusterReserve = 0.0;
    for (const auto &id : leftCluster) {
      if (widgetVisible(id) && !isFlexibleWidget(id)) {
        leftClusterReserve += widgetFixedWidth(id) + 4.0;
      }
    }
    double leftLimitForTray =
        rightStart + 8.0 +
        (leftClusterReserve > 0.0 ? (leftClusterReserve + 4.0) : 0.0);

    bool placedRightEdge = false;
    for (int i = static_cast<int>(rightCluster.size()) - 1; i >= 0; --i) {
      const auto &id = rightCluster[static_cast<size_t>(i)];
      if (id == "spacer" || !widgetVisible(id))
        continue;
      if (id == "tray") {
        double trayRight = rCursor;
        double trayLeft = std::min(trayRight, leftLimitForTray);
        if (trayRight > trayLeft) {
          recordPlacement(id, BarZone::Right,
                          Rect{trayLeft, m.barContentY, trayRight - trayLeft,
                               m.barContentH});
          // Only push cursor if tray actually took items
          if (m.showTray) {
            double minX = trayRight;
            if (m.trayOverflowRect.w > 0.0)
              minX = std::min(minX, m.trayOverflowRect.x);
            if (!m.trayItemRects.empty())
              minX = std::min(minX, m.trayItemRects.front().x);
            rCursor = minX - 5.0;
          }
        }
        continue;
      }
      double w = isFlexibleWidget(id) ? 120.0 : widgetFixedWidth(id);
      if (id == "recording") {
        if (rCursor - w >= rightStart + 4.0) {
          recordPlacement(
              id, BarZone::Right,
              Rect{rCursor - w, m.barContentY, w, m.barContentH});
          rCursor = m.recordingRect.x - 5.0 * recP;
          placedRightEdge = true;
        }
      } else {
        if (rCursor - w >= rightStart + 4.0 || !placedRightEdge) {
          double px = std::max(rightStart + 4.0, rCursor - w);
          recordPlacement(id, BarZone::Right,
                          Rect{px, m.barContentY, w, m.barContentH});
          rCursor = px - 5.0;
          placedRightEdge = true;
        }
      }
    }

    // Place left cluster left-to-right (hiding weather cleanly if insufficient room)
    double lCursor = rightStart + 4.0;
    double lLimit = rCursor;
    // Allow weather if there's room before the first non-tray right widget
    if (m.showTray && !leftCluster.empty()) {
      // Keep original rule: weather checks against rCursor before tray!
      double beforeTray = static_cast<double>(winW) - ap.rounding.screenRounding;
      for (const auto &id : rightCluster) {
        if (id == "recording" && recP > 0.01)
          beforeTray -= recW + 5.0 * recP;
        else if (id == "sidebarRight")
          beforeTray -= rBtnW + 5.0;
      }
      lLimit = beforeTray;
    }
    for (const auto &id : leftCluster) {
      if (id == "spacer" || !widgetVisible(id))
        continue;
      double w = isFlexibleWidget(id) ? std::max(0.0, lLimit - lCursor - 4.0)
                                      : widgetFixedWidth(id);
      if (id == "weather") {
        if (lCursor + w + 4.0 <= lLimit) {
          recordPlacement(id, BarZone::Right,
                          Rect{lCursor, m.barContentY, w, m.barContentH});
          lCursor += w + 4.0;
        } else {
          m.showWeather = false;
          m.weatherGroupRect = {};
        }
      } else if (lCursor + w <= lLimit) {
        recordPlacement(id, BarZone::Right,
                        Rect{lCursor, m.barContentY, w, m.barContentH});
        lCursor += w + 4.0;
      }
    }
  }

  // Recompute outer sidebar click areas strictly outside all non-sidebar widgets
  {
    double minContentX = m.middleRect.x;
    double maxContentRight = m.middleRect.x + m.middleRect.w;
    bool hasNonSidebar = false;
    auto includeSpan = [&](double x0, double x1) {
      if (x1 <= x0)
        return;
      if (!hasNonSidebar) {
        minContentX = x0;
        maxContentRight = x1;
        hasNonSidebar = true;
      } else {
        minContentX = std::min(minContentX, x0);
        maxContentRight = std::max(maxContentRight, x1);
      }
    };
    for (const auto &pl : m.placements) {
      if (pl.id == "sidebarLeft" || pl.id == "sidebarRight")
        continue;
      if (pl.id == "tray") {
        if (m.showTray && m.trayBoundsRect.w > 0.0) {
          includeSpan(m.trayBoundsRect.x,
                      m.trayBoundsRect.x + m.trayBoundsRect.w);
        }
      } else {
        includeSpan(pl.rect.x, pl.rect.x + pl.rect.w);
      }
    }
    m.leftAreaRect = {0.0, m.barContentY, std::max(0.0, minContentX),
                      m.barContentH};
    m.rightAreaRect = {
        maxContentRight, m.barContentY,
        std::max(0.0, static_cast<double>(winW) - maxContentRight),
        m.barContentH};
  }

  m.showLeftScrollHint = (anim.leftAreaHover > 0.02);
  m.showRightScrollHint = (anim.rightAreaHover > 0.02);
  return m;
}

void renderBar(cairo_t *cr, BarServices &svc, const std::string &monitorName,
               int winW, int winH, const BarAnimSnapshot &anim,
               BarLayoutMetrics *outLayout) {
  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  BarLayoutMetrics m =
      computeBarLayout(cr, svc, monitorName, winW, winH, anim);
  if (outLayout)
    *outLayout = m;

  // 1. Background (Hug / Float / Plain)
  if (cfg.showBackground) {
    if (cfg.cornerStyle == 1) {
      if (cfg.floatStyleShadow) {
        lui::drawSoftShadow(cr, m.barBgRect.x, m.barBgRect.y, m.barBgRect.w,
                            m.barBgRect.h, ap.rounding.windowRounding,
                            ap.colors.colShadow, 9.0, 1.0);
      }
      lui::drawRoundedRect(cr, m.barBgRect.x, m.barBgRect.y, m.barBgRect.w,
                           m.barBgRect.h, ap.rounding.windowRounding,
                           ap.colors.colLayer0, ap.colors.colLayer0Border, 1.0);
    } else {
      lui::drawRoundedRect(cr, m.barBgRect.x, m.barBgRect.y, m.barBgRect.w,
                           m.barBgRect.h, 0.0, ap.colors.colLayer0);
    }

    // Concave round corner decorators (cornerStyle == 0: Hug)
    if (cfg.cornerStyle == 0) {
      double rs = ap.rounding.screenRounding;
      if (!cfg.bottom) {
        double cy = m.barContentY + m.barContentH;
        ui::drawRoundCorner(cr, 0.0, cy, rs, ui::CornerKind::TopLeft,
                            ap.colors.colLayer0);
        ui::drawRoundCorner(cr, winW - rs, cy, rs, ui::CornerKind::TopRight,
                            ap.colors.colLayer0);
      } else {
        double cy = m.barContentY - rs;
        ui::drawRoundCorner(cr, 0.0, cy, rs, ui::CornerKind::BottomLeft,
                            ap.colors.colLayer0);
        ui::drawRoundCorner(cr, winW - rs, cy, rs, ui::CornerKind::BottomRight,
                            ap.colors.colLayer0);
      }
    }
  }

  // Scroll hints along outer edges
  if (m.showLeftScrollHint) {
    std::string scIcon =
        (svc.brightness.state().gamma == 100) ? "light_mode" : "wb_twilight";
    drawScrollHint(cr, ap, 4.0, m.barContentY + m.barContentH * 0.5, scIcon,
                   false, anim.leftAreaHover);
  }
  if (m.showRightScrollHint) {
    drawScrollHint(cr, ap, winW - 4.0, m.barContentY + m.barContentH * 0.5,
                   "volume_up", true, anim.rightAreaHover);
  }

  // Center group backgrounds & borderless separators
  if (m.showLeftCenterGroup) {
    drawBarGroupBg(cr, ap, m.leftCenterGroupRect, cfg.borderless);
    if (cfg.borderless && (m.showCenterGroup || m.showRightCenterGroup)) {
      drawVerticalSeparator(
          cr, ap, m.leftCenterGroupRect.x + m.leftCenterGroupRect.w + 4.0,
          m.barContentY, m.barContentH);
    }
  }
  if (m.showCenterGroup) {
    drawBarGroupBg(cr, ap, m.workspacesGroupRect, cfg.borderless);
    if (cfg.borderless && m.showRightCenterGroup) {
      drawVerticalSeparator(
          cr, ap, m.workspacesGroupRect.x + m.workspacesGroupRect.w + 4.0,
          m.barContentY, m.barContentH);
    }
  }
  if (m.showRightCenterGroup) {
    drawBarGroupBg(cr, ap, m.rightCenterGroupRect, cfg.borderless);
  }

  // --- Modular widget draw helpers ---
  const TrayItemInfo *draggedTrayPtr = nullptr;

  auto drawTrayItemGlyph = [&](const TrayItemInfo &item, double cx, double cy,
                               double sz, double alpha) {
    if (alpha <= 0.01)
      return;
    if (item.useSymbolFallback && !item.fallbackSymbol.empty()) {
      ui::drawSymbol(cr, item.fallbackSymbol, sz * 0.9,
                     ap.colors.colOnLayer0.withAlpha(alpha), cx, cy, 1.0);
      return;
    }
    const TrayItemInfo *live = svc.tray.findByService(item.service);
    cairo_surface_t *surf = nullptr;
    if (!item.iconName.empty()) {
      surf = svc.icons.getTrayIconSurface(item.iconName, 20,
                                          cfg.trayMonochromeIcons,
                                          ap.colors.colOnLayer0,
                                          item.iconThemePath);
    }
    if (!surf && live && live->pixmap) {
      std::string cacheKey =
          item.service + ":" + std::to_string(live->pixmapGen);
      surf = svc.icons.getTrayFromRawSurface(live->pixmap, cacheKey, 20,
                                             cfg.trayMonochromeIcons,
                                             ap.colors.colOnLayer0);
    }
    if (surf) {
      cairo_save(cr);
      cairo_translate(cr, cx - sz * 0.5, cy - sz * 0.5);
      double sc = sz / static_cast<double>(cairo_image_surface_get_width(surf));
      cairo_scale(cr, sc, sc);
      cairo_set_source_surface(cr, surf, 0, 0);
      cairo_paint_with_alpha(cr, std::clamp(alpha, 0.0, 1.0));
      cairo_restore(cr);
    } else {
      ui::drawSymbol(cr, "apps", 16.0, ap.colors.colOnLayer0.withAlpha(alpha),
                     cx, cy, 0.0);
    }
  };

  auto drawSidebarLeftBtn = [&]() {
    if (!m.showLeftBtn)
      return;
    Color baseBg = Color::mix(ap.colors.colLayer1Hover, Color{0, 0, 0, 0},
                              anim.leftAreaHover);
    Color hovBg = ap.colors.colLayer1Hover;
    Color togBg = ap.colors.colSecondaryContainer;
    Color togHovBg = ap.colors.colSecondaryContainerHover;
    Color btnCol =
        Color::mix(Color::mix(togHovBg, togBg, anim.leftBtnHover),
                   Color::mix(hovBg, baseBg, anim.leftBtnHover),
                   anim.leftBtnToggled);
    if (btnCol.a > 0.001) {
      lui::drawRoundedRect(cr, m.leftBtnRect.x, m.leftBtnRect.y,
                           m.leftBtnRect.w, m.leftBtnRect.h,
                           m.leftBtnRect.h * 0.5, btnCol);
    }

    std::string symName = (cfg.topLeftIcon == "distro")
                              ? svc.sysInfo.data().distroIcon
                              : (cfg.topLeftIcon + "-symbolic");
    double iconSz = 20.0;
    cairo_surface_t *ico = svc.icons.getTintedSymbolicAsset(
        symName, static_cast<int>(iconSz * 2), ap.colors.colOnLayer0);
    double ix = m.leftBtnRect.x + (m.leftBtnRect.w - 19.5) * 0.5;
    double iy = m.leftBtnRect.y + (m.leftBtnRect.h - 19.5) * 0.5;
    if (ico) {
      cairo_save(cr);
      cairo_translate(cr, ix, iy);
      double sc =
          19.5 / static_cast<double>(cairo_image_surface_get_width(ico));
      cairo_scale(cr, sc, sc);
      cairo_set_source_surface(cr, ico, 0, 0);
      cairo_paint(cr);
      cairo_restore(cr);
    } else {
      ui::drawSymbol(cr, "auto_awesome", 19.0, ap.colors.colOnLayer0,
                     m.leftBtnRect.x + m.leftBtnRect.w * 0.5,
                     m.leftBtnRect.y + m.leftBtnRect.h * 0.5, 1.0);
    }
  };

  auto drawActiveWindow = [&]() {
    if (!m.showActiveWindow || m.activeWindowRect.w <= 20.0)
      return;
    int activeWs = svc.hyprland.activeWorkspaceForMonitor(monitorName);
    const auto *big = svc.hyprland.biggestWindowForWorkspace(activeWs);
    const auto &aw = svc.hyprland.activeWindow();
    bool focusThisMon =
        (svc.hyprland.activeWorkspaceMonitor() == monitorName);

    std::string appLine = "Desktop";
    std::string titleLine = "Workspace " + std::to_string(activeWs);
    if (focusThisMon && aw.activated && big) {
      appLine = aw.appId.empty() ? big->className : aw.appId;
      titleLine = aw.title.empty() ? big->title : aw.title;
    } else if (big) {
      appLine = big->className;
      titleLine = big->title;
    }

    double cy = m.activeWindowRect.y + m.activeWindowRect.h * 0.5;
    ui::UiTextOptions topOpts;
    topOpts.family = ap.fontFamily.main;
    topOpts.sizePx = ap.fontSize.smaller;
    topOpts.weight = 450;
    ui::drawUiText(cr, appLine, ap.colors.colSubtext,
                   Rect{m.activeWindowRect.x, cy - 14.0, m.activeWindowRect.w,
                        15.0},
                   topOpts);

    ui::UiTextOptions botOpts;
    botOpts.family = ap.fontFamily.main;
    botOpts.sizePx = ap.fontSize.small;
    botOpts.weight = 450;
    ui::drawUiText(cr, titleLine, ap.colors.colOnLayer0,
                   Rect{m.activeWindowRect.x, cy - 1.0, m.activeWindowRect.w,
                        19.0},
                   botOpts);
  };

  auto drawResources = [&]() {
    const auto &res = svc.resources.data();
    double rx = m.resourcesRect.x + 4.0;
    double cy = m.barContentY + m.barContentH * 0.5;
    double numW = ui::measureUiText(cr, "100", ap.fontFamily.main,
                                    ap.fontSize.small, 450, 100)
                      .x;
    auto drawResItem = [&](const char *icon, double pct, int warnThresh) {
      bool warn = (pct * 100.0 >= warnThresh);
      Color prim = warn ? ap.colors.colError : ap.colors.colOnSecondaryContainer;
      Color sec = Color::transparentize(prim, 0.5);
      ui::drawClippedFilledCircularProgress(cr, rx + 10.0, cy, 20.0,
                                            ap.rounding.unsharpen, pct, prim,
                                            sec, icon, ap.fontSize.normal, !warn);
      char buf[16];
      std::snprintf(buf, sizeof(buf), "%d",
                    static_cast<int>(std::round(pct * 100.0)));
      ui::UiTextOptions topts;
      topts.family = ap.fontFamily.main;
      topts.sizePx = ap.fontSize.small;
      topts.weight = 450;
      topts.align = ui::Align::Center;
      topts.elideRight = false;
      ui::drawUiText(cr, buf, ap.colors.colOnLayer1,
                     Rect{rx + 22.0, m.barContentY, numW, m.barContentH}, topts);
      rx += 22.0 + numW + 6.0;
    };
    drawResItem("memory", res.memoryUsedPct, cfg.memoryWarningThreshold);
    if (m.showSwap)
      drawResItem("swap_horiz", res.swapUsedPct, cfg.swapWarningThreshold);
    if (m.showCpu)
      drawResItem("planner_review", res.cpuUsage, cfg.cpuWarningThreshold);
  };

  auto drawMedia = [&]() {
    if (!m.showMedia || m.mediaRect.w <= 24.0)
      return;
    const auto &mp = svc.mpris.state();
    double cy = m.barContentY + m.barContentH * 0.5;
    double prog = (mp.lengthSec > 0.0) ? (mp.positionSec / mp.lengthSec) : 0.0;
    Color prim = ap.colors.colOnSecondaryContainer;
    Color sec = Color::transparentize(prim, 0.5);
    ui::drawClippedFilledCircularProgress(
        cr, m.mediaRect.x + 10.0, cy, 20.0, ap.rounding.unsharpen, prog, prim,
        sec, mp.isPlaying ? "pause" : "music_note", ap.fontSize.normal, true);

    if (cfg.verbose) {
      std::string title = cleanMusicTitle(mp.trackTitle);
      if (title.empty())
        title = "No media";
      if (!mp.trackArtist.empty())
        title += " • " + mp.trackArtist;
      ui::UiTextOptions topts;
      topts.family = ap.fontFamily.main;
      topts.sizePx = ap.fontSize.small;
      topts.weight = 450;
      topts.align = ui::Align::Center;
      ui::drawUiText(cr, title, ap.colors.colOnLayer1,
                     Rect{m.mediaRect.x + 24.0, m.barContentY,
                          std::max(0.0, m.mediaRect.w - 28.0), m.barContentH},
                     topts);
    }
  };

  auto drawWorkspaces = [&](const Rect &groupClipRect) {
    double wx = m.workspacesRect.x;
    double cy = m.barContentY + m.barContentH * 0.5;
    double actY = cy - kWsActiveSize * 0.5;
    int activeWs = svc.hyprland.activeWorkspaceForMonitor(monitorName);
    bool hasWinOnActive =
        (svc.hyprland.biggestWindowForWorkspace(activeWs) != nullptr);
    int fakeWs = hasWinOnActive ? -9999 : activeWs;

    double spFrac = (anim.specialBlurFrac >= 0.0)
                        ? std::clamp(anim.specialBlurFrac, 0.0, 1.0)
                        : (!m.specialWsName.empty() ? 1.0 : 0.0);
    double wsAlpha = std::clamp(1.0 - std::pow(spFrac, 1.35), 0.0, 1.0);

    auto drawRegularWorkspaces = [&](cairo_t *targetCr) {
      // Occupied continuous pill backgrounds
      Color occCol = Color::transparentize(ap.m3.m3secondaryContainer, 0.4);
      int runStart = -1;
      for (int i = 0; i <= m.wsShown; ++i) {
        int wsId = m.wsGroup * m.wsShown + i + 1;
        bool occ = (i < m.wsShown) && svc.hyprland.workspaceOccupied(wsId) &&
                   wsId != fakeWs;
        if (occ && runStart < 0)
          runStart = i;
        if (!occ && runStart >= 0) {
          double rx = wx + runStart * kWsButtonW;
          double rw = (i - runStart) * kWsButtonW;
          lui::drawRoundedRect(targetCr, rx, cy - kWsButtonW * 0.5, rw,
                               kWsButtonW, kWsButtonW * 0.5, occCol);
          runStart = -1;
        }
      }

      // Active trailing indicator pill (M3E bouncy stretchy indicator)
      double indMin = std::min(anim.wsIdx1, anim.wsIdx2);
      double indMax = std::max(anim.wsIdx1, anim.wsIdx2);
      double actX = wx + indMin * kWsButtonW + kWsActiveMargin;
      double actW = (indMax - indMin) * kWsButtonW + kWsActiveSize;
      lui::drawRoundedRect(targetCr, actX, actY, actW, kWsActiveSize,
                           kWsActiveSize * 0.5, ap.colors.colPrimary);

      // Hover / press state overlay
      if (anim.wsHoverIndex >= 0 && anim.wsHoverIndex < m.wsShown) {
        double hx = wx + anim.wsHoverIndex * kWsButtonW + kWsActiveMargin;
        double op = anim.wsPressed ? 0.16 : 0.08;
        lui::drawRoundedRect(targetCr, hx, actY, kWsActiveSize, kWsActiveSize,
                             kWsActiveSize * 0.5,
                             ap.colors.colPrimary.withAlpha(op));
      }

      // Dots or Numbers (recolored to colOnPrimary inside active pill)
      auto drawSlotMark = [&](int i, const Color &col) {
        int wsId = m.wsGroup * m.wsShown + i + 1;
        bool occ = svc.hyprland.workspaceOccupied(wsId) && wsId != fakeWs;
        const auto *big = svc.hyprland.biggestWindowForWorkspace(wsId);
        bool showNum = (anim.superNumberFrac > 0.5) ||
                       (cfg.wsAlwaysShowNumbers && (!cfg.wsShowAppIcons || !big));
        double cx = wx + i * kWsButtonW + kWsButtonW * 0.5;
        if (showNum) {
          std::string label =
              (wsId >= 1 &&
               static_cast<size_t>(wsId - 1) < cfg.wsNumberMap.size() &&
               !cfg.wsNumberMap[wsId - 1].empty())
                  ? cfg.wsNumberMap[wsId - 1]
                  : std::to_string(wsId);
          double fsz = ap.fontSize.small -
                       ((label.size() > 1 && label != "10")
                            ? (label.size() - 1) * 2.0
                            : 0.0);
          ui::UiTextOptions topts;
          topts.family = cfg.wsUseNerdFont ? ap.fontFamily.iconNerd
                                           : ap.fontFamily.main;
          topts.sizePx = fsz;
          topts.weight = 450;
          topts.align = ui::Align::Center;
          topts.elideRight = false;
          ui::drawUiText(targetCr, label, col,
                         Rect{wx + i * kWsButtonW, m.barContentY, kWsButtonW,
                              m.barContentH},
                         topts);
        } else {
          double dr = kWsButtonW * 0.18 * 0.5;
          cairo_new_path(targetCr);
          cairo_arc(targetCr, cx, cy, dr, 0.0, 2.0 * 3.14159265359);
          lui::setColor(targetCr, col);
          cairo_fill(targetCr);
          (void)occ;
        }
      };

      for (int i = 0; i < m.wsShown; ++i) {
        int wsId = m.wsGroup * m.wsShown + i + 1;
        bool occ = svc.hyprland.workspaceOccupied(wsId) && wsId != fakeWs;
        Color c = occ ? ap.colors.colOnSecondaryContainer
                      : ap.colors.colOnLayer1Inactive;
        drawSlotMark(i, c);
      }
      cairo_save(targetCr);
      lui::roundedRectPath(targetCr, actX, actY, actW, kWsActiveSize,
                           kWsActiveSize * 0.5);
      cairo_clip(targetCr);
      for (int i = 0; i < m.wsShown; ++i) {
        drawSlotMark(i, ap.colors.colOnPrimary);
      }
      cairo_restore(targetCr);

      // App icons
      if (cfg.wsShowAppIcons) {
        double shrinkT = anim.superNumberFrac;
        double curSz =
            kWsIconSize * (1.0 - shrinkT) + kWsIconSizeShrinked * shrinkT;
        double restMargin = (kWsButtonW - kWsIconSize) * 0.5;
        double curMargin =
            restMargin * (1.0 - shrinkT) + kWsIconMarginShrinked * shrinkT;
        int pxSz = static_cast<int>(std::round(kWsIconSize));
        if (pxSz % 2 != 0)
          ++pxSz;
        Color tint = ap.m3.darkmode ? ap.colors.colOnSecondaryContainer
                                    : ap.colors.colOnPrimary;
        double colz = cfg.wsMonochromeIcons ? 0.8 : 0.5;

        auto drawWsIcon = [&](int slotIdx, const std::string &icoName,
                              double alpha, double extraScale) {
          if (icoName.empty() || alpha <= 0.01)
            return;
          cairo_surface_t *surf =
              svc.icons.getWorkspaceIconSurface(icoName, pxSz, tint, colz);
          if (!surf)
            return;
          double slotRight = wx + (slotIdx + 1) * kWsButtonW;
          double slotBot = cy + kWsButtonW * 0.5;
          double scSz = curSz * extraScale;
          double off = (curSz - scSz) * 0.5;
          double drawX = slotRight - curMargin - curSz + off;
          double drawY = slotBot - curMargin - curSz + off;
          cairo_save(targetCr);
          cairo_translate(targetCr, drawX, drawY);
          double sc = scSz / static_cast<double>(pxSz);
          cairo_scale(targetCr, sc, sc);
          cairo_set_source_surface(targetCr, surf, 0, 0);
          cairo_paint_with_alpha(targetCr, std::clamp(alpha, 0.0, 1.0));
          cairo_restore(targetCr);
        };

        for (int i = 0; i < m.wsShown; ++i) {
          if (static_cast<size_t>(i) < anim.wsIconAnims.size()) {
            const auto &wa = anim.wsIconAnims[i];
            double p = std::clamp(wa.presence, 0.0, 1.0);
            if (p <= 0.01)
              continue;
            double sf = std::clamp(wa.swapFrac, 0.0, 1.0);
            if (sf < 0.999 && !wa.prevIconName.empty() &&
                wa.prevIconName != wa.iconName) {
              drawWsIcon(i, wa.prevIconName, p * (1.0 - sf),
                         (0.45 + 0.55 * p) * (1.0 - 0.25 * sf));
            }
            std::string curName =
                wa.iconName.empty() ? wa.prevIconName : wa.iconName;
            double popSc =
                (sf < 0.999 && !wa.prevIconName.empty() &&
                 wa.prevIconName != wa.iconName)
                    ? (0.75 + 0.25 * sf)
                    : 1.0;
            double curAlpha =
                (sf < 0.999 && !wa.prevIconName.empty() &&
                 wa.prevIconName != wa.iconName && !wa.iconName.empty())
                    ? p * sf
                    : p;
            drawWsIcon(i, curName, curAlpha, (0.45 + 0.55 * p) * popSc);
            continue;
          }
          int wsId = m.wsGroup * m.wsShown + i + 1;
          const auto *big = svc.hyprland.biggestWindowForWorkspace(wsId);
          if (!big || big->className.empty())
            continue;
          std::string icoName = svc.desktop.guessIcon(
              big->className,
              [&](const std::string &n) { return svc.icons.iconExists(n); });
          drawWsIcon(i, icoName, 1.0, 1.0);
        }
      }
    };

    if (spFrac <= 0.01) {
      drawRegularWorkspaces(cr);
    } else if (wsAlpha > 0.01) {
      // Fast 1.0x logical resolution offscreen blur with reused thread_local buffers
      double pad = 12.0;
      double ox = m.workspacesRect.x - pad;
      double oy = m.workspacesRect.y - pad;
      int bufW = std::max(1, static_cast<int>(std::ceil(m.workspacesRect.w + pad * 2.0)));
      int bufH = std::max(1, static_cast<int>(std::ceil(m.workspacesRect.h + pad * 2.0)));
      // Reuse one offscreen surface across frames: allocating a fresh surface
      // every animation frame fragments the glibc heap (never returned to OS).
      static cairo_surface_t *sBlurSurf = nullptr;
      if (sBlurSurf && (cairo_image_surface_get_width(sBlurSurf) != bufW ||
                        cairo_image_surface_get_height(sBlurSurf) != bufH)) {
        cairo_surface_destroy(sBlurSurf);
        sBlurSurf = nullptr;
      }
      if (!sBlurSurf)
        sBlurSurf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, bufW, bufH);
      cairo_surface_t *offSurf = sBlurSurf;
      if (offSurf && cairo_surface_status(offSurf) == CAIRO_STATUS_SUCCESS) {
        cairo_t *offCr = cairo_create(offSurf);
        cairo_set_operator(offCr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(offCr);
        cairo_set_operator(offCr, CAIRO_OPERATOR_OVER);
        cairo_translate(offCr, -ox, -oy);
        drawRegularWorkspaces(offCr);
        cairo_destroy(offCr);
        blurArgb32Surface(offSurf, spFrac * 5.0);

        cairo_save(cr);
        if (!cfg.borderless) {
          lui::roundedRectPath(cr, groupClipRect.x, groupClipRect.y + 4.0,
                               groupClipRect.w,
                               std::max(0.0, groupClipRect.h - 8.0),
                               ap.rounding.small);
          cairo_clip(cr);
        } else {
          cairo_rectangle(cr, groupClipRect.x, groupClipRect.y, groupClipRect.w,
                          groupClipRect.h);
          cairo_clip(cr);
        }
        cairo_set_source_surface(cr, offSurf, ox, oy);
        cairo_paint_with_alpha(cr, wsAlpha);
        cairo_restore(cr);
      }
    }

    // Special workspace pill overlay (expressive M3E spring slide + scale + crisp alpha)
    std::string spName = !m.specialWsName.empty() ? m.specialWsName
                                                  : anim.specialWsNameOverride;
    double pillSpatial =
        (anim.specialPillFrac > -1.5) ? anim.specialPillFrac : spFrac;
    double pillAlpha = std::clamp(
        (anim.specialPillAlpha >= 0.0) ? anim.specialPillAlpha : spFrac, 0.0,
        1.0);
    if (!spName.empty() && pillAlpha > 0.01) {
      double tw = ui::measureUiText(cr, spName, ap.fontFamily.main,
                                    kWsButtonW * 0.5, 450)
                      .x;
      double pw = tw + kWsActiveSize;
      double px = m.workspacesRect.x + (m.workspacesRect.w - pw) * 0.5;
      double pcx = px + pw * 0.5;
      double pcy = actY + kWsActiveSize * 0.5;
      double psc = std::clamp(0.72 + 0.28 * pillSpatial, 0.45, 1.12);
      double dy = (1.0 - pillSpatial) * (cfg.bottom ? -4.0 : 4.0);

      cairo_save(cr);
      if (!cfg.borderless) {
        lui::roundedRectPath(cr, groupClipRect.x, groupClipRect.y + 4.0,
                             groupClipRect.w,
                             std::max(0.0, groupClipRect.h - 8.0),
                             ap.rounding.small);
        cairo_clip(cr);
      } else {
        cairo_rectangle(cr, groupClipRect.x, groupClipRect.y, groupClipRect.w,
                        groupClipRect.h);
        cairo_clip(cr);
      }
      cairo_translate(cr, pcx, pcy + dy);
      cairo_scale(cr, psc, psc);
      cairo_translate(cr, -pcx, -pcy);
      lui::drawRoundedRect(cr, px, actY, pw, kWsActiveSize,
                           kWsActiveSize * 0.5,
                           ap.colors.colPrimary.withAlpha(
                               ap.colors.colPrimary.a * pillAlpha));
      ui::UiTextOptions sopts;
      sopts.family = ap.fontFamily.main;
      sopts.sizePx = kWsButtonW * 0.5;
      sopts.align = ui::Align::Center;
      sopts.alpha = pillAlpha;
      ui::drawUiText(cr, spName, ap.colors.colOnPrimary,
                     Rect{px, actY, pw, kWsActiveSize}, sopts);
      cairo_restore(cr);
    }
  };

  auto drawClock = [&]() {
    std::tm nowTm = svc.state.currentLocalTime();
    std::string timeStr = formatTimeFromQtPattern(nowTm, cfg.timeFormat);
    std::string dateStr = formatTimeFromQtPattern(nowTm, cfg.dateFormat);

    double tw = ui::measureUiText(cr, timeStr, ap.fontFamily.main,
                                  ap.fontSize.large, 450)
                    .x;
    double dw = 0.0, bw = 0.0;
    if (m.showDate) {
      bw = ui::measureUiText(cr, "•", ap.fontFamily.main, ap.fontSize.small, 450)
               .x;
      dw = ui::measureUiText(cr, dateStr, ap.fontFamily.main, ap.fontSize.small,
                             450)
               .x;
    }
    double totW = m.showDate ? (tw + 4.0 + bw + 4.0 + dw) : tw;
    double sx = m.clockRect.x + (m.clockRect.w - totW) * 0.5;

    ui::UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.large;
    topts.weight = 450;
    topts.elideRight = false;
    ui::drawUiText(cr, timeStr, ap.colors.colOnLayer1,
                   Rect{sx, m.barContentY, tw + 2.0, m.barContentH}, topts);
    if (m.showDate) {
      topts.sizePx = ap.fontSize.small;
      ui::drawUiText(cr, "•", ap.colors.colOnLayer1,
                     Rect{sx + tw + 4.0, m.barContentY, bw + 2.0, m.barContentH},
                     topts);
      ui::drawUiText(cr, dateStr, ap.colors.colOnLayer1,
                     Rect{sx + tw + 4.0 + bw + 4.0, m.barContentY, dw + 2.0,
                          m.barContentH},
                     topts);
    }
  };

  auto drawUtilButtons = [&]() {
    for (size_t i = 0; i < m.utilButtons.size(); ++i) {
      const auto &[kind, br] = m.utilButtons[i];
      double hov = (i < anim.utilHovers.size()) ? anim.utilHovers[i] : 0.0;
      if (hov > 0.01) {
        lui::drawRoundedRect(cr, br.x, br.y, br.w, br.h, br.h * 0.5,
                             ap.colors.colLayer1Hover.withAlpha(
                                 ap.colors.colLayer1Hover.a * hov));
      }
      std::string icon;
      double fill = 0.0;
      switch (kind) {
      case BarHitKind::UtilScreenSnip:
        icon = "screenshot_region";
        fill = 1.0;
        break;
      case BarHitKind::UtilColorPicker:
        icon = "colorize";
        fill = 1.0;
        break;
      case BarHitKind::UtilKeyboard:
        icon = "keyboard";
        fill = 0.0;
        break;
      case BarHitKind::UtilMic:
        icon = svc.audio.state().sourceMuted ? "mic_off" : "mic";
        fill = 0.0;
        break;
      case BarHitKind::UtilDarkMode:
        icon = ap.m3.darkmode ? "light_mode" : "dark_mode";
        fill = 0.0;
        break;
      case BarHitKind::UtilPowerProfile:
        icon = (svc.state.powerProfile == PowerProfileKind::PowerSaver)
                   ? "energy_savings_leaf"
                   : (svc.state.powerProfile == PowerProfileKind::Performance)
                         ? "local_fire_department"
                         : "airwave";
        fill = 0.0;
        break;
      default:
        break;
      }
      ui::drawSymbol(cr, icon, ap.fontSize.large, ap.colors.colOnLayer2,
                     br.x + br.w * 0.5, br.y + br.h * 0.5, fill);
    }
  };

  auto drawBattery = [&]() {
    if (!m.showBattery)
      return;
    const auto &bat = svc.battery.state();
    bool isLow = (bat.percentage <= cfg.batteryLow / 100.0);
    Color hi =
        (isLow && !bat.isCharging) ? ap.m3.m3error : ap.colors.colOnSecondaryContainer;
    Color tr = Color::transparentize(hi, 0.5);
    std::string pctStr =
        std::to_string(static_cast<int>(std::round(bat.percentage * 100.0)));
    double by = m.barContentY + (m.barContentH - 18.0) * 0.5;
    ui::drawClippedProgressBar(cr, m.batteryRect.x, by, 30.0, 18.0,
                               bat.percentage, hi, tr, pctStr,
                               bat.isCharging && bat.percentage < 1.0,
                               ap.fontFamily.main, ap.fontFamily.iconMaterial);
  };

  auto drawWeather = [&]() {
    if (!m.showWeather || m.weatherGroupRect.w <= 0.0)
      return;
    if (anim.weatherHover > 0.01 && !cfg.borderless) {
      lui::drawRoundedRect(
          cr, m.weatherGroupRect.x, m.weatherGroupRect.y + 4.0,
          m.weatherGroupRect.w, std::max(0.0, m.weatherGroupRect.h - 8.0),
          ap.rounding.small,
          ap.colors.colLayer1Hover.withAlpha(ap.colors.colLayer1Hover.a *
                                             anim.weatherHover));
    }
    const auto &wd = svc.weather.data();
    std::string sym = weatherIconForCode(wd.wCode);
    double cy = m.barContentY + m.barContentH * 0.5;
    double wx = m.weatherGroupRect.x + kBarGroupPad + 10.0;
    ui::drawSymbol(cr, sym, ap.fontSize.large, ap.colors.colOnLayer1,
                   wx + ap.fontSize.large * 0.5, cy, 0.0);
    ui::UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.small;
    topts.weight = 450;
    topts.elideRight = false;
    ui::drawUiText(cr, wd.temp, ap.colors.colOnLayer1,
                   Rect{wx + ap.fontSize.large + 4.0, m.barContentY, 80.0,
                        m.barContentH},
                   topts);
  };

  auto drawTray = [&]() {
    if (!m.showTray)
      return;
    bool wantOv = !m.unpinnedTray.empty() || anim.trayDragging;
    double ovRaw = effPresenceRaw(anim.trayOverflowPresence, wantOv);
    double ovP = std::clamp(ovRaw, 0.0, 1.0);
    if (ovP > 0.01 && m.trayOverflowRect.w > 0.0) {
      double ocx = m.trayOverflowRect.x + 12.0;
      double ocy = m.trayOverflowRect.y + 12.0;
      double osc = std::max(0.1, 0.55 + 0.45 * ovRaw);
      cairo_save(cr);
      cairo_translate(cr, ocx, ocy);
      cairo_scale(cr, osc, osc);
      cairo_translate(cr, -ocx, -ocy);

      Color baseBg = ap.colors.colLayer1Hover.withAlpha(
          ap.colors.colLayer1Hover.a * anim.trayOverflowHover);
      Color bg = anim.trayDragOverOverflow
                     ? ap.colors.colPrimaryContainer
                     : (anim.trayOverflowOpen ? ap.colors.colSecondaryContainer
                                              : baseBg);
      Color border = anim.trayDragOverOverflow ? ap.colors.colPrimary
                                               : Color{0, 0, 0, 0};
      if (bg.a > 0.001 || border.a > 0.001) {
        lui::drawRoundedRect(cr, m.trayOverflowRect.x, m.trayOverflowRect.y,
                             m.trayOverflowRect.w, m.trayOverflowRect.h, 12.0,
                             bg.withAlpha(bg.a * ovP),
                             border.withAlpha(border.a * ovP),
                             anim.trayDragOverOverflow ? 1.5 : 0.0);
      }
      Color fg = anim.trayDragOverOverflow
                     ? ap.colors.colOnPrimaryContainer
                     : (anim.trayOverflowOpen
                            ? ap.colors.colOnSecondaryContainer
                            : ap.colors.colOnLayer2);
      double rot = anim.trayChevronRot + (cfg.bottom ? 3.14159265359 : 0.0);
      ui::drawSymbol(cr, "expand_more", ap.fontSize.larger,
                     fg.withAlpha(fg.a * ovP), ocx, ocy, 0.0, -1, rot);
      cairo_restore(cr);
    }

    for (const auto &g : anim.disappearingTray) {
      double gp = std::clamp(g.presence, 0.0, 1.0);
      if (gp <= 0.01)
        continue;
      drawTrayItemGlyph(g.item, g.x + 10.0, g.y + 10.0,
                        20.0 * (0.55 + 0.45 * gp), gp);
    }

    for (size_t i = 0; i < m.pinnedTray.size(); ++i) {
      const auto &item = m.pinnedTray[i];
      Rect tr = m.trayItemRects[i];
      auto xit = anim.trayAnimXByService.find(item.service);
      if (xit != anim.trayAnimXByService.end() && xit->second > -1e7) {
        tr.x = xit->second;
      } else if (i < anim.trayAnimX.size() && anim.trayAnimX[i] > -1e7) {
        tr.x = anim.trayAnimX[i];
      }
      bool isDragged =
          anim.trayDragging &&
          (!anim.trayDragService.empty() ? (item.service == anim.trayDragService)
                                         : (item.id == anim.trayDragItemId));
      if (isDragged) {
        draggedTrayPtr = &item;
        if (!anim.trayDragOverOverflow) {
          cairo_save(cr);
          double dash[2] = {3.0, 2.5};
          cairo_set_dash(cr, dash, 2, 0.0);
          lui::roundedRectPath(cr, tr.x - 1.0, tr.y - 1.0, tr.w + 2.0,
                               tr.h + 2.0, 11.0);
          lui::setColor(cr, ap.colors.colPrimary.withAlpha(0.14));
          cairo_fill_preserve(cr);
          lui::setColor(cr, ap.colors.colPrimary.withAlpha(0.65));
          cairo_set_line_width(cr, 1.0);
          cairo_stroke(cr);
          cairo_restore(cr);
        }
        continue;
      }
      double ipRaw = 1.0;
      auto pit = anim.trayPresenceByService.find(item.service);
      if (pit != anim.trayPresenceByService.end()) {
        ipRaw = std::max(0.0, pit->second);
      } else if (i < anim.trayPresence.size()) {
        ipRaw = std::max(0.0, anim.trayPresence[i]);
      }
      double ip = std::clamp(ipRaw, 0.0, 1.0);
      if (ip <= 0.01)
        continue;
      double thov = (i < anim.trayHovers.size()) ? anim.trayHovers[i] : 0.0;
      if (thov > 0.01 && !anim.trayDragging) {
        lui::drawRoundedRect(cr, tr.x - 3.0, tr.y - 3.0, tr.w + 6.0, tr.h + 6.0,
                             13.0,
                             ap.colors.colLayer1Hover.withAlpha(
                                 ap.colors.colLayer1Hover.a * thov * ip));
      }
      drawTrayItemGlyph(item, tr.x + 10.0, tr.y + 10.0,
                        20.0 * (0.55 + 0.45 * ipRaw), ip);
    }

    double dotP = effPresence(
        anim.trayDotPresence,
        !m.pinnedTray.empty() || !m.unpinnedTray.empty() || anim.trayDragging);
    if (dotP > 0.01) {
      double dotW = ui::measureUiText(cr, "•", ap.fontFamily.main,
                                      ap.fontSize.larger, 450)
                        .x;
      double dotAnchor =
          (m.recordingRect.w > 0.0 && m.recordingRect.x > m.trayOverflowRect.x
               ? m.recordingRect.x
               : m.rightSidebarBtnRect.x) -
          5.0;
      // Find the allocated tray rect right edge when moved to non-default zone
      for (const auto &pl : m.placements) {
        if (pl.id == "tray") {
          dotAnchor = pl.rect.x + pl.rect.w;
          break;
        }
      }
      double dotX = dotAnchor - dotW;
      ui::UiTextOptions dopts;
      dopts.family = ap.fontFamily.main;
      dopts.sizePx = ap.fontSize.larger;
      dopts.weight = 450;
      dopts.alpha = dotP;
      dopts.elideRight = false;
      ui::drawUiText(cr, "•", ap.colors.colSubtext,
                     Rect{dotX, m.barContentY, dotW + 2.0, m.barContentH},
                     dopts);
    }
  };

  auto drawRecording = [&]() {
    double recRaw =
        effPresenceRaw(anim.recordingPresence, svc.recording.state().active);
    double recP = std::clamp(recRaw, 0.0, 1.0);
    if (recP <= 0.01 || m.recordingRect.w <= 0.0)
      return;
    const auto &rs = svc.recording.state();
    double rcx = m.recordingRect.x + m.recordingRect.w * 0.5;
    double rcy = m.recordingRect.y + m.recordingRect.h * 0.5;
    double rsc = std::max(0.2, 0.85 + 0.15 * recRaw);
    cairo_save(cr);
    cairo_translate(cr, rcx, rcy);
    cairo_scale(cr, rsc, rsc);
    cairo_translate(cr, -rcx, -rcy);
    if (recP < 0.999)
      cairo_push_group(cr);
    Color bg = rs.paused ? ap.colors.colSecondaryContainer
                         : ap.colors.colErrorContainer;
    if (anim.recordingHover > 0.01) {
      Color hov = rs.paused ? ap.colors.colSecondaryContainerHover
                            : ap.colors.colErrorContainerHover;
      bg = Color::mix(hov, bg, anim.recordingHover);
    }
    Color fg = rs.paused ? ap.colors.colOnSecondaryContainer
                         : ap.colors.colOnErrorContainer;
    lui::roundedRectPath(cr, m.recordingRect.x, m.recordingRect.y,
                         m.recordingRect.w, m.recordingRect.h,
                         m.recordingRect.h * 0.5);
    lui::setColor(cr, bg);
    cairo_fill_preserve(cr);
    cairo_clip(cr);
    double cy = m.recordingRect.y + m.recordingRect.h * 0.5;
    double ix = m.recordingRect.x + 8.0;
    if (rs.paused) {
      ui::drawSymbol(cr, "pause", ap.fontSize.normal, fg, ix + 8.0, cy, 1.0);
      ix += 22.0;
    } else {
      lui::drawRoundedRect(cr, ix, cy - 4.0, 8.0, 8.0, 4.0,
                           ap.colors.colError.withAlpha(anim.recPulseAlpha));
      ix += 14.0;
    }
    ui::UiTextOptions topts;
    topts.family = ap.fontFamily.numbers;
    topts.sizePx = ap.fontSize.small;
    topts.weight = 500;
    topts.width = 0;
    topts.elideRight = false;
    ui::drawUiText(
        cr, rs.formattedDuration, fg,
        Rect{ix, m.recordingRect.y,
             std::max(0.0, m.recordingRect.x + m.recordingRect.w - ix),
             m.recordingRect.h},
        topts);
    if (recP < 0.999) {
      cairo_pop_group_to_source(cr);
      cairo_paint_with_alpha(cr, recP);
    }
    cairo_restore(cr);
  };

  auto drawSidebarRightBtn = [&]() {
    Color baseBg = Color::mix(ap.colors.colLayer1Hover, Color{0, 0, 0, 0},
                              anim.rightAreaHover);
    Color hovBg = ap.colors.colLayer1Hover;
    Color togBg = ap.colors.colSecondaryContainer;
    Color togHovBg = ap.colors.colSecondaryContainerHover;
    Color btnCol =
        Color::mix(Color::mix(togHovBg, togBg, anim.rightBtnHover),
                   Color::mix(hovBg, baseBg, anim.rightBtnHover),
                   anim.rightBtnToggled);
    if (btnCol.a > 0.001) {
      lui::drawRoundedRect(cr, m.rightSidebarBtnRect.x, m.rightSidebarBtnRect.y,
                           m.rightSidebarBtnRect.w, m.rightSidebarBtnRect.h,
                           m.rightSidebarBtnRect.h * 0.5, btnCol);
    }

    Color fg = Color::mix(ap.m3.m3onSecondaryContainer, ap.colors.colOnLayer0,
                          anim.rightBtnToggled);
    double cy = m.rightSidebarBtnRect.y + m.rightSidebarBtnRect.h * 0.5;
    double ix = m.rightSidebarBtnRect.x + 10.0;
    double gap = 15.0;

    auto drawPresenceSym = [&](const std::string &sym, double sz, double rawP,
                               bool addTrailingGap = true) {
      double p = std::clamp(rawP, 0.0, 1.0);
      if (p <= 0.01)
        return;
      double slotW = sz * p;
      double sc = std::max(0.1, 0.55 + 0.45 * rawP);
      double cx = ix + slotW * 0.5;
      ui::drawSymbol(cr, sym, sz * sc, fg.withAlpha(fg.a * p), cx, cy, 0.0);
      ix += slotW + (addTrailingGap ? gap * p : 0.0);
    };

    double sinkRaw =
        effPresenceRaw(anim.sinkMutedPresence, svc.audio.state().sinkMuted);
    double srcRaw =
        effPresenceRaw(anim.sourceMutedPresence, svc.audio.state().sourceMuted);
    double notifRaw = effPresenceRaw(
        anim.notifPresence,
        svc.notifications.silent() || svc.notifications.unread() > 0);
    double notifP = std::clamp(notifRaw, 0.0, 1.0);
    double badgeRaw = effPresenceRaw(
        anim.notifBadgePresence,
        !svc.notifications.silent() && svc.notifications.unread() > 0);
    double badgeP = std::clamp(badgeRaw, 0.0, 1.0);
    double btRaw = effPresenceRaw(anim.bluetoothPresence,
                                  svc.bluetooth.state().available);
    double btP = std::clamp(btRaw, 0.0, 1.0);

    drawPresenceSym("volume_off", ap.fontSize.larger, sinkRaw);
    drawPresenceSym("mic_off", ap.fontSize.larger, srcRaw);

    const auto &xkb = svc.hyprland.xkb();
    bool showLayout = (xkb.layoutCodes.size() > 1) ||
                      (xkb.layoutCodes.empty() && !xkb.currentLayoutCode.empty());
    if (showLayout) {
      std::string code =
          !xkb.currentLayoutCode.empty()
              ? xkb.currentLayoutCode
              : (xkb.layoutCodes.empty() ? "" : xkb.layoutCodes.front());
      std::string abbr = abbreviateLayoutCode(code);
      double fsz = (abbr.find('\n') != std::string::npos) ? ap.fontSize.smallie
                                                          : ap.fontSize.small;
      double lw = std::max(
          16.0,
          std::ceil(ui::measureUiText(cr, abbr, ap.fontFamily.main, fsz, 450).x) +
              2.0);
      if (anim.layoutAnimatedW >= 0.0)
        lw = std::max(16.0, anim.layoutAnimatedW);
      Rect layoutR{ix, m.rightSidebarBtnRect.y, lw, m.rightSidebarBtnRect.h};
      double sfRaw = anim.layoutSwitchFrac;
      double sf = std::clamp(sfRaw, 0.0, 1.0);
      int dir = (anim.layoutSwitchDir >= 0) ? 1 : -1;
      cairo_save(cr);
      cairo_rectangle(cr, layoutR.x - 2.0, layoutR.y + 1.0, layoutR.w + 4.0,
                      layoutR.h - 2.0);
      cairo_clip(cr);
      if (sf < 0.999 && !anim.prevLayoutAbbr.empty()) {
        double pfsz = (anim.prevLayoutAbbr.find('\n') != std::string::npos)
                          ? ap.fontSize.smallie
                          : ap.fontSize.small;
        ui::UiTextOptions oldOpts;
        oldOpts.family = ap.fontFamily.main;
        oldOpts.sizePx = pfsz;
        oldOpts.weight = 450;
        oldOpts.align = ui::Align::Center;
        oldOpts.alpha = 1.0 - sf;
        oldOpts.elideRight = false;
        ui::drawUiText(
            cr, anim.prevLayoutAbbr, fg,
            Rect{layoutR.x, layoutR.y - dir * 12.0 * sfRaw, layoutR.w,
                 layoutR.h},
            oldOpts);
      }
      ui::UiTextOptions lopts;
      lopts.family = ap.fontFamily.main;
      lopts.sizePx = fsz;
      lopts.weight = 450;
      lopts.align = ui::Align::Center;
      lopts.alpha = (sf < 0.999 && !anim.prevLayoutAbbr.empty()) ? sf : 1.0;
      lopts.elideRight = false;
      double dy = (sf < 0.999 && !anim.prevLayoutAbbr.empty())
                      ? (dir * 12.0 * (1.0 - sfRaw))
                      : 0.0;
      ui::drawUiText(cr, abbr, fg,
                     Rect{layoutR.x, layoutR.y + dy, layoutR.w, layoutR.h},
                     lopts);
      cairo_restore(cr);
      ix += lw + gap;
    }

    if (notifP > 0.01) {
      double sz = ap.fontSize.larger;
      double slotW = sz * notifP;
      double sc = std::max(0.1, 0.55 + 0.45 * notifRaw);
      std::string nSym = svc.notifications.silent() ? "notifications_paused"
                                                    : "notifications";
      ui::drawSymbol(cr, nSym, sz * sc, fg.withAlpha(fg.a * notifP),
                     ix + slotW * 0.5, cy, 0.0);
      double bAlpha = badgeP * notifP;
      if (bAlpha > 0.01 && !svc.notifications.silent()) {
        if (cfg.notificationsShowUnreadCount &&
            svc.notifications.unread() > 0) {
          std::string cnt = std::to_string(svc.notifications.unread());
          Vec2 csz = ui::measureUiText(cr, cnt, ap.fontFamily.main,
                                       ap.fontSize.smallest, 500, 0);
          double bd = std::max(csz.x + 4.0, csz.y) *
                      std::max(0.1, 0.55 + 0.45 * badgeRaw);
          double bx = ix + slotW - bd;
          double by = cy - sz * 0.5;
          lui::drawRoundedRect(cr, bx, by, bd, bd, bd * 0.5,
                               ap.colors.colOnLayer0.withAlpha(bAlpha));
          ui::UiTextOptions copts;
          copts.family = ap.fontFamily.main;
          copts.sizePx = ap.fontSize.smallest;
          copts.weight = 500;
          copts.width = 0;
          copts.align = ui::Align::Center;
          copts.alpha = bAlpha;
          copts.elideRight = false;
          ui::drawUiText(cr, cnt, ap.colors.colLayer0, Rect{bx, by, bd, bd},
                         copts);
        } else {
          double dsz = 8.0 * std::max(0.1, 0.55 + 0.45 * badgeRaw);
          lui::drawRoundedRect(
              cr, ix + slotW - 9.0 + (8.0 - dsz) * 0.5,
              cy - sz * 0.5 + 3.0 + (8.0 - dsz) * 0.5, dsz, dsz, dsz * 0.5,
              ap.colors.colOnLayer0.withAlpha(bAlpha));
        }
      }
      ix += slotW + gap * notifP;
    }

    ui::drawSymbol(cr, svc.network.state().materialSymbol(), ap.fontSize.larger,
                   fg, ix + ap.fontSize.larger * 0.5, cy, 0.0);
    ix += ap.fontSize.larger + gap;

    if (btP > 0.01) {
      std::string btSym = svc.bluetooth.state().connected
                              ? "bluetooth_connected"
                              : (svc.bluetooth.state().enabled
                                     ? "bluetooth"
                                     : "bluetooth_disabled");
      drawPresenceSym(btSym, ap.fontSize.larger, btRaw, false);
    }
  };

  // --- Dispatch all placed widgets ---
  for (const auto &pl : m.placements) {
    bool inOuter = (pl.zone == BarZone::Left || pl.zone == BarZone::Right);
    if (inOuter && isStandalonePillWidget(pl.id)) {
      drawBarGroupBg(cr, ap, pl.rect, cfg.borderless);
    }
    if (pl.id == "sidebarLeft") {
      drawSidebarLeftBtn();
    } else if (pl.id == "activeWindow") {
      drawActiveWindow();
    } else if (pl.id == "resources") {
      drawResources();
    } else if (pl.id == "media") {
      drawMedia();
    } else if (pl.id == "workspaces") {
      drawWorkspaces(inOuter ? pl.rect : m.workspacesGroupRect);
    } else if (pl.id == "clock") {
      drawClock();
    } else if (pl.id == "utilButtons") {
      drawUtilButtons();
    } else if (pl.id == "battery") {
      drawBattery();
    } else if (pl.id == "weather") {
      drawWeather();
    } else if (pl.id == "tray") {
      drawTray();
    } else if (pl.id == "recording") {
      drawRecording();
    } else if (pl.id == "sidebarRight") {
      drawSidebarRightBtn();
    }
  }

  // Floating dragged tray icon always drawn last on top
  if (draggedTrayPtr) {
    double dx = anim.trayDragX;
    double dy = anim.trayDragY;
    double fsz = 28.0;
    lui::drawSoftShadow(cr, dx - fsz * 0.5, dy - fsz * 0.5, fsz, fsz, 14.0,
                        ap.colors.colShadow, 8.0, 2.0);
    lui::drawRoundedRect(cr, dx - fsz * 0.5, dy - fsz * 0.5, fsz, fsz, 14.0,
                         ap.colors.colSecondaryContainer, ap.colors.colPrimary,
                         1.4);
    drawTrayItemGlyph(*draggedTrayPtr, dx, dy, 22.0,
                      anim.trayDragOverOverflow ? 0.72 : 1.0);
  }

  if (std::getenv("LBAR_DEBUG") != nullptr) {
    static std::string sLastDebug;
    char buf[512];
    const auto &xkb = svc.hyprland.xkb();
    std::snprintf(
        buf, sizeof(buf),
        "tray(show=%d,pinned=%zu,unpinned=%zu,ov=(%.1f,%.1f,%.1f,%.1f)) "
        "layout(codes=%zu,cur=%s,rect=(%.1f,%.1f,%.1f,%.1f)) "
        "rightBtn=(%.1f,%.1f,%.1f,%.1f)",
        m.showTray ? 1 : 0, m.pinnedTray.size(), m.unpinnedTray.size(),
        m.trayOverflowRect.x, m.trayOverflowRect.y, m.trayOverflowRect.w,
        m.trayOverflowRect.h, xkb.layoutCodes.size(),
        xkb.currentLayoutCode.c_str(), m.layoutIndicatorRect.x,
        m.layoutIndicatorRect.y, m.layoutIndicatorRect.w,
        m.layoutIndicatorRect.h, m.rightSidebarBtnRect.x,
        m.rightSidebarBtnRect.y, m.rightSidebarBtnRect.w,
        m.rightSidebarBtnRect.h);
    std::string cur(buf);
    if (cur != sLastDebug) {
      sLastDebug = cur;
      std::cerr << "[LBAR_DEBUG] " << cur << "\n";
    }
  }
}

BarHitResult hitTestBar(const BarLayoutMetrics &m, double x, double y) {
  auto hitRect = [](const Rect &r, double px, double py) {
    return r.w > 0.0 && r.h > 0.0 && px >= r.x && px <= r.x + r.w &&
           py >= r.y && py <= r.y + r.h;
  };
  if (m.showLeftBtn && hitRect(m.leftBtnRect, x, y))
    return {BarHitKind::LeftSidebarBtn, -1, m.leftBtnRect};
  if (hitRect(m.rightSidebarBtnRect, x, y))
    return {BarHitKind::RightSidebarBtn, -1, m.rightSidebarBtnRect};
  if (hitRect(m.resourcesRect, x, y))
    return {BarHitKind::Resources, -1, m.resourcesRect};
  if (m.showMedia && hitRect(m.mediaRect, x, y))
    return {BarHitKind::Media, -1, m.mediaRect};
  if (hitRect(m.workspacesRect, x, y)) {
    int idx = static_cast<int>((x - m.workspacesRect.x) / m.wsButtonW);
    idx = std::clamp(idx, 0, m.wsShown - 1);
    return {BarHitKind::Workspaces, idx, m.workspacesRect};
  }
  if (m.showBattery && hitRect(m.batteryRect, x, y))
    return {BarHitKind::Battery, -1, m.batteryRect};
  for (size_t i = 0; i < m.utilButtons.size(); ++i) {
    if (hitRect(m.utilButtons[i].second, x, y))
      return {m.utilButtons[i].first, static_cast<int>(i),
              m.utilButtons[i].second};
  }
  if (hitRect(m.clockRect, x, y))
    return {BarHitKind::Clock, -1, m.clockRect};
  if (m.showWeather && hitRect(m.weatherGroupRect, x, y))
    return {BarHitKind::Weather, -1, m.weatherGroupRect};
  if (hitRect(m.recordingRect, x, y))
    return {BarHitKind::Recording, -1, m.recordingRect};
  if (hitRect(m.trayOverflowRect, x, y))
    return {BarHitKind::TrayOverflow, -1, m.trayOverflowRect};
  for (size_t i = 0; i < m.trayItemRects.size(); ++i) {
    if (hitRect(m.trayItemRects[i], x, y))
      return {BarHitKind::TrayItem, static_cast<int>(i), m.trayItemRects[i]};
  }
  if (m.showActiveWindow && hitRect(m.activeWindowRect, x, y))
    return {BarHitKind::ActiveWindow, -1, m.activeWindowRect};
  if (m.showTray && hitRect(m.trayBoundsRect, x, y))
    return {BarHitKind::TrayArea, -1, m.trayBoundsRect};
  if (hitRect(m.leftAreaRect, x, y))
    return {BarHitKind::LeftArea, -1, m.leftAreaRect};
  if (hitRect(m.rightAreaRect, x, y))
    return {BarHitKind::RightArea, -1, m.rightAreaRect};
  if (y >= m.barContentY && y <= m.barContentY + m.barContentH &&
      m.middleRect.w > 0.0) {
    if (x >= 0.0 && x < m.middleRect.x)
      return {BarHitKind::LeftArea, -1,
              {0.0, m.barContentY, m.middleRect.x, m.barContentH}};
    double midRight = m.middleRect.x + m.middleRect.w;
    if (x >= midRight && x <= m.rightAreaRect.x + m.rightAreaRect.w)
      return {BarHitKind::RightArea, -1,
              {midRight, m.barContentY,
               m.rightAreaRect.x + m.rightAreaRect.w - midRight,
               m.barContentH}};
  }
  return {};
}

} // namespace lbar::bar
