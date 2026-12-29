#include "sidebar_right/SidebarRightRenderInternal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace lbar::sr::detail {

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
                                  uint64_t nowMs, double alpha) {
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


} // namespace lbar::sr::detail
