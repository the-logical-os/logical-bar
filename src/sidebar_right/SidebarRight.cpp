#include "sidebar_right/SidebarRight.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <linux/input-event-codes.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace lbar::sr {

namespace {
constexpr int32_t kSidebarWidth = 460;
constexpr double kCardInsetEdge = 8.0;

std::string logicalSettingsSocketPath() {
  const char *xdg = std::getenv("XDG_RUNTIME_DIR");
  if (xdg && *xdg)
    return std::string(xdg) + "/logical-settings.sock";
  return "/tmp/logical-settings-" + std::to_string(getuid()) + ".sock";
}

std::string hyprlandSocketPath() {
  const char *sig = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
  if (!sig || !*sig)
    return {};
  const char *xdg = std::getenv("XDG_RUNTIME_DIR");
  if (xdg && *xdg)
    return std::string(xdg) + "/hypr/" + sig + "/.socket.sock";
  return "/tmp/hypr/" + std::string(sig) + "/.socket.sock";
}

bool sendUnixCommand(const std::string &sockPath, const std::string &cmd,
                     int &errnoOut) {
  errnoOut = 0;
  if (sockPath.empty()) {
    errnoOut = ENOENT;
    return false;
  }
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    errnoOut = errno;
    return false;
  }
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (sockPath.size() >= sizeof(addr.sun_path)) {
    close(fd);
    errnoOut = ENAMETOOLONG;
    return false;
  }
  std::strncpy(addr.sun_path, sockPath.c_str(), sizeof(addr.sun_path) - 1);

  timeval tv{};
  tv.tv_sec = 0;
  tv.tv_usec = 250000;
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

  if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    errnoOut = errno;
    close(fd);
    return false;
  }
  std::string payload = cmd;
  if (payload.empty() || payload.back() != '\n')
    payload.push_back('\n');
  size_t off = 0;
  while (off < payload.size()) {
    ssize_t w = write(fd, payload.data() + off, payload.size() - off);
    if (w > 0) {
      off += static_cast<size_t>(w);
    } else if (w < 0 && errno == EINTR) {
      continue;
    } else {
      errnoOut = errno;
      close(fd);
      return false;
    }
  }
  close(fd);
  return true;
}

bool sendHyprDispatch(const std::string &sockPath, const std::string &cmd) {
  if (sockPath.empty())
    return false;
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    return false;
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (sockPath.size() >= sizeof(addr.sun_path)) {
    close(fd);
    return false;
  }
  std::strncpy(addr.sun_path, sockPath.c_str(), sizeof(addr.sun_path) - 1);
  timeval tv{};
  tv.tv_sec = 0;
  tv.tv_usec = 300000;
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    close(fd);
    return false;
  }
  std::string full = "dispatch " + cmd;
  size_t off = 0;
  while (off < full.size()) {
    ssize_t w = write(fd, full.data() + off, full.size() - off);
    if (w > 0)
      off += static_cast<size_t>(w);
    else if (w < 0 && errno == EINTR)
      continue;
    else
      break;
  }
  char resp[128]{};
  ssize_t n = read(fd, resp, sizeof(resp) - 1);
  close(fd);
  return n > 0 && std::strncmp(resp, "ok", 2) == 0;
}
} // namespace

SidebarRight::SidebarRight(ltk::wayland::AppLoop &wl, BarServices &svc)
    : wl_(wl), svc_(svc), surface_(wl), host_(wl, surface_, svc.cfg.theme()) {
  host_.setBuild([this](ltk::UiContext &ui) {
    ui.canvas(
        ltk::SizeSpec::Fill(), ltk::SizeSpec::Fill(),
        [this](ltk::Painter &p, ltk::Rect r) {
          render(p, static_cast<int>(std::round(r.w)),
                 static_cast<int>(std::round(r.h)));
        },
        "sidebar_right_canvas");
  });
  auto hostPaint = surface_.onPaint;
  surface_.onPaint = [this, hostPaint = std::move(hostPaint)](
                         const ltk::wayland::PixelBufferView &buf) {
    if (hostPaint)
      hostPaint(buf);
    if (pointerInside_)
      wl_.setCursor(desiredCursor_);
  };
  surface_.onConfigured = [this](int, int) {
    if (open_) {
      wl_.addDismissableSurface(surface_.wlSurface(), [this]() { close(); });
    }
    host_.requestRedraw();
  };
  surface_.onPointerEnter = [this](double x, double y) {
    pointerInside_ = true;
    handleMotion(x, y);
  };
  host_.onBeforePointerMotion = [this](double x, double y) {
    pointerInside_ = true;
    handleMotion(x, y);
    return true;
  };
  host_.onBeforePointerLeave = [this]() { handleLeave(); };
  host_.onBeforePointerButton =
      [this](const ltk::wayland::PointerButtonEvent &ev) {
        handleButton(ev.button, ev.pressed, ev.x, ev.y);
        return true;
      };
  host_.onBeforePointerScroll =
      [this](const ltk::wayland::PointerScrollEvent &ev) {
        double dy = (std::abs(ev.dy) > 1e-4) ? ev.dy : (ev.discreteY * 15.0);
        handleAxis(ev.dx, dy);
        return true;
      };
  host_.onBeforeKey = [this](const ltk::wayland::KeyEvent &ev) {
    if (!ev.pressed)
      return true;
    handleKey(ev.keysym, ev.mods, ev.utf8);
    return true;
  };
  svc_.quickToggles.onRequestCloseSidebar = [this]() { close(); };
}

SidebarRight::~SidebarRight() {
  // Drop the callback capturing `this` so the service can't call into a dead
  // object.
  svc_.quickToggles.onRequestCloseSidebar = nullptr;
  vs_.releaseRenderCaches();
  if (surface_.wlSurface())
    wl_.removeDismissableSurface(surface_.wlSurface());
  surface_.destroy();
}

void SidebarRight::open() {
  if (open_)
    return;
  if (!output_ && !wl_.outputs().empty())
    output_ = wl_.outputs().front().get();
  if (!output_)
    return;

  open_ = true;
  svc_.state.sidebarRightOpen = true;
  svc_.notifications.markAllRead();
  svc_.quickToggles.refreshExternal();
  vs_.slideOffsetX = 0.0;
  vs_.useLiveAnims = true;
  vs_.tilePosAnims.clear();
  cancelEditDrag();
  railIndicatorAnim_.setImmediate(static_cast<double>(vs_.bottomTab));
  vs_.railIndicatorIdx = static_cast<double>(vs_.bottomTab);
  todoTabIdx1_.setImmediate(static_cast<double>(vs_.todoTab));
  todoTabIdx2_.setImmediate(static_cast<double>(vs_.todoTab));
  vs_.todoTabIdx1 = static_cast<double>(vs_.todoTab);
  vs_.todoTabIdx2 = static_cast<double>(vs_.todoTab);
  timerTabIdx1_.setImmediate(static_cast<double>(vs_.timerTab));
  timerTabIdx2_.setImmediate(static_cast<double>(vs_.timerTab));
  vs_.timerTabIdx1 = static_cast<double>(vs_.timerTab);
  vs_.timerTabIdx2 = static_cast<double>(vs_.timerTab);
  dndToggledAnim_.setImmediate(svc_.notifications.silent() ? 1.0 : 0.0);
  vs_.dndToggledFrac = dndToggledAnim_.value();
  dndBounceAnim_.setImmediate(0.0);
  clearBounceAnim_.setImmediate(0.0);
  dndWobbleAnim_.setImmediate(0.0);
  clearSweepAnim_.setImmediate(0.0);
  clearCascadeAnim_.setImmediate(0.0);
  clearingAll_ = false;
  emptyPlaceholderAnim_.setImmediate(svc_.notifications.list().empty() ? 1.0 : 0.0);
  vs_.emptyPlaceholderFrac = emptyPlaceholderAnim_.value();

  // Match Hyprland layer rule namespace "quickshell:sidebarRight" for native slide right
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  int32_t m = ap.sizes.panelMarginFromBar(svc_.state.barOpen, cfg.cornerStyle,
                                          kCardInsetEdge);
  int32_t top = cfg.bottom ? 0 : m;
  int32_t bottom = cfg.bottom ? m : 0;
  ltk::wayland::LayerSurfaceConfig lcfg;
  lcfg.output = output_->output;
  lcfg.layer = ltk::wayland::Layer::Overlay;
  lcfg.anchor = ltk::wayland::Anchor::Top | ltk::wayland::Anchor::Right |
                ltk::wayland::Anchor::Bottom;
  lcfg.width = kSidebarWidth;
  lcfg.height = 0;
  lcfg.ns = "quickshell:sidebarRight";
  lcfg.keyboard = ltk::wayland::KeyboardInteractivity::OnDemand;
  lcfg.exclusiveZone = -1;
  lcfg.marginTop = top;
  lcfg.marginBottom = bottom;
  surface_.create(lcfg);
  requestRedraw();
  if (onStateChanged)
    onStateChanged();
}

void SidebarRight::applyConfig() {
  if (!open_ || !surface_.isCreated())
    return;
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  int32_t m = ap.sizes.panelMarginFromBar(svc_.state.barOpen, cfg.cornerStyle,
                                          kCardInsetEdge);
  int32_t top = cfg.bottom ? 0 : m;
  int32_t bottom = cfg.bottom ? m : 0;
  surface_.setExclusiveZone(-1);
  surface_.setMargins(top, 0, bottom, 0);
  surface_.commit();
  requestRedraw();
}

void SidebarRight::close() {
  if (!open_)
    return;
  open_ = false;
  pointerInside_ = false;
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  wl_.setCursor(desiredCursor_);
  svc_.state.sidebarRightOpen = false;
  closeDialog();
  vs_.bottomExpanded = false;
  vs_.showTodoAddDialog = false;
  vs_.draggingSlider = false;
  cancelEditDrag();
  notifSwipeCandidate_ = false;
  notifSwipeApp_.clear();
  vs_.notifSwipingGroup.clear();
  vs_.hoverAnims.clear();
  flushPendingNotifDismissals();
  double now = steadyNowMsF();
  centerOpacityAnim_.animateTo(1.0, motion::effectsDefault(), now);
  todoModalAnim_.animateTo(0.0, motion::spatialDefault(), now);
  dialogAnim_.animateTo(0.0, motion::spatialDefault(), now);
  vs_.releaseRenderCaches();
  if (surface_.wlSurface())
    wl_.removeDismissableSurface(surface_.wlSurface());
  // Destroy immediately so Hyprland plays native slide right exit animation
  surface_.destroy();
  if (nightLightSavePending_) {
    nightLightSavePending_ = false;
    svc_.cfg.setNightLight(svc_.cfg.config().nightLightAutomatic,
                           svc_.cfg.config().nightLightColorTemp, true);
  }
  if (onStateChanged)
    onStateChanged();
}

void SidebarRight::launchLogicalSettings(const std::string &appId) {
  if (open_) {
    close();
    wl_.flush();
  }
  std::string settingsSock = logicalSettingsSocketPath();
  std::string hyprSock = hyprlandSocketPath();
  svc_.runner.runJob(
      [appId, settingsSock = std::move(settingsSock),
       hyprSock = std::move(hyprSock)]() {
        int err = 0;
        if (sendUnixCommand(settingsSock, "open", err)) {
          int err2 = 0;
          if (!appId.empty())
            sendUnixCommand(settingsSock, "open app " + appId, err2);
          if (!hyprSock.empty()) {
            sendHyprDispatch(hyprSock,
                             "focuswindow class:^(logical-settings)$");
          }
          return;
        }
        if (err == ECONNREFUSED) {
          unlink(settingsSock.c_str());
        }
        std::vector<std::string> args = {"logical-settings"};
        if (!appId.empty()) {
          args.push_back("--app");
          args.push_back(appId);
        }
        std::string spawnErr;
        if (!ProcessRunner::spawnDetached(args, &spawnErr)) {
          std::string execCmd = "exec logical-settings";
          if (!appId.empty())
            execCmd += " --app " + appId;
          if (hyprSock.empty() || !sendHyprDispatch(hyprSock, execCmd)) {
            std::cerr << "logical-bar: failed to open logical-settings"
                      << (spawnErr.empty() ? "" : (": " + spawnErr)) << "\n";
          }
        }
      },
      {});
}

void SidebarRight::toggle() {
  if (open_)
    close();
  else
    open();
}

void SidebarRight::switchBottomTab(int nextTab) {
  nextTab = std::clamp(nextTab, 0, 2);
  if (nextTab == vs_.bottomTab)
    return;
  double now = steadyNowMsF();
  int dir = (nextTab > vs_.bottomTab) ? 1 : -1;
  vs_.bottomTab = nextTab;
  vs_.showTodoAddDialog = false;
  todoModalAnim_.animateTo(0.0, motion::spatialDefault(), now);
  railIndicatorAnim_.animateTo(static_cast<double>(nextTab),
                               motion::spatialFast(), now);
  bottomTabFadeAnim_.setImmediate(0.0);
  bottomTabFadeAnim_.animateTo(1.0, motion::effectsDefault(), now);
  bottomTabSlideAnim_.setImmediate(12.0 * dir);
  bottomTabSlideAnim_.animateTo(0.0, motion::pixelSpatialDefault(), now);
  requestRedraw();
}

void SidebarRight::switchTodoTab(int nextTab) {
  nextTab = std::clamp(nextTab, 0, 1);
  if (nextTab == vs_.todoTab)
    return;
  double now = steadyNowMsF();
  vs_.todoTab = nextTab;
  todoScrollAnim_.setImmediate(0.0);
  vs_.todoScrollY = 0.0;
  todoTabIdx1_.animateTo(nextTab, motion::spatialFast(), now);
  todoTabIdx2_.animateTo(nextTab, motion::spatialDefault(), now);
  requestRedraw();
}

void SidebarRight::switchTimerTab(int nextTab) {
  nextTab = std::clamp(nextTab, 0, 1);
  if (nextTab == vs_.timerTab)
    return;
  double now = steadyNowMsF();
  vs_.timerTab = nextTab;
  timerTabIdx1_.animateTo(nextTab, motion::spatialFast(), now);
  timerTabIdx2_.animateTo(nextTab, motion::spatialDefault(), now);
  requestRedraw();
}

void SidebarRight::tick(double nowMs) {
  if (!surface_.isCreated())
    return;
  lastTickMs_ = nowMs;

  if (nightLightSavePending_ && nowMs >= nightLightSaveAtMs_) {
    nightLightSavePending_ = false;
    svc_.cfg.setNightLight(svc_.cfg.config().nightLightAutomatic,
                           svc_.cfg.config().nightLightColorTemp, true);
  }

  bool dirty = false;

  // Target bottom height based on current widgets container height
  double widgetsH = vs_.widgetsAreaRect.h > 60.0 ? vs_.widgetsAreaRect.h : 450.0;
  double targetBottomH = vs_.bottomCollapsed
                             ? 54.0
                             : (vs_.bottomExpanded ? std::max(350.0, widgetsH)
                                                  : std::min(350.0, widgetsH));
  targetBottomH = std::min(targetBottomH, widgetsH);
  if (!bottomHeightInit_ && vs_.widgetsAreaRect.h > 60.0) {
    bottomHeightInit_ = true;
    bottomHeightAnim_.setImmediate(targetBottomH);
  } else if (bottomHeightInit_) {
    dirty |= motion::driveSpring(bottomHeightAnim_, targetBottomH,
                                 motion::pixelSpatialDefault(), nowMs);
  }
  double targetCenterOp =
      (vs_.bottomExpanded && !vs_.bottomCollapsed) ? 0.0 : 1.0;
  dirty |= motion::driveSpring(centerOpacityAnim_, targetCenterOp,
                               motion::effectsDefault(), nowMs);
  dirty |= motion::driveSpring(editModeAnim_, vs_.editMode ? 1.0 : 0.0,
                               motion::spatialDefault(), nowMs);
  dirty |= motion::driveSpring(dialogAnim_,
                               vs_.activeDialog != RightDialogKind::None ? 1.0
                                                                         : 0.0,
                               motion::spatialDefault(), nowMs);
  dirty |= motion::driveSpring(todoModalAnim_, vs_.showTodoAddDialog ? 1.0 : 0.0,
                               motion::spatialDefault(), nowMs);
  dirty |= motion::driveSpring(dndToggledAnim_,
                               svc_.notifications.silent() ? 1.0 : 0.0,
                               motion::effectsDefault(), nowMs);
  dirty |= motion::driveSpring(emptyPlaceholderAnim_,
                               svc_.notifications.list().empty() ? 1.0 : 0.0,
                               motion::effectsDefault(), nowMs);

  dirty |= railIndicatorAnim_.update(nowMs);
  dirty |= bottomTabFadeAnim_.update(nowMs);
  dirty |= bottomTabSlideAnim_.update(nowMs);
  dirty |= todoTabIdx1_.update(nowMs);
  dirty |= todoTabIdx2_.update(nowMs);
  dirty |= timerTabIdx1_.update(nowMs);
  dirty |= timerTabIdx2_.update(nowMs);
  dirty |= notifScrollAnim_.update(nowMs);
  dirty |= todoScrollAnim_.update(nowMs);
  dirty |= lapScrollAnim_.update(nowMs);
  dirty |= dialogScrollAnim_.update(nowMs);
  dirty |= dndBounceAnim_.update(nowMs);
  dirty |= dndWobbleAnim_.update(nowMs);
  dirty |= clearBounceAnim_.update(nowMs);
  dirty |= clearSweepAnim_.update(nowMs);
  dirty |= clearCascadeAnim_.update(nowMs);
  dirty |= vs_.hoverAnims.tick(nowMs);

  // Sync per-toggle toggledColorT, toggledShapeT & bounceT springs
  for (const auto &type : svc_.quickToggles.availableTypes()) {
    bool isToggled = svc_.quickToggles.isToggled(type, svc_);
    auto &ta = vs_.toggleAnims[type];
    if (!ta.initialized) {
      ta.initialized = true;
      double init = isToggled ? 1.0 : 0.0;
      ta.toggledColorT.setImmediate(init);
      ta.toggledShapeT.setImmediate(init);
      ta.bounceT.setImmediate(0.0);
    } else {
      double tgt = isToggled ? 1.0 : 0.0;
      dirty |= motion::driveSpring(ta.toggledColorT, tgt,
                                   motion::effectsDefault(), nowMs);
      dirty |= motion::driveSpring(ta.toggledShapeT, tgt, motion::spatialFast(),
                                   nowMs);
      dirty |= ta.bounceT.update(nowMs);
    }
  }

  // Smooth per-tile layout position springs (reorder / resize glide)
  const auto &activeList =
      (vs_.editDragging && !vs_.editPreviewToggles.empty())
          ? vs_.editPreviewToggles
          : svc_.cfg.config().androidToggles;
  SpringSpec tilePosSpec = vs_.editDragging ? motion::pixelSpatialFast()
                                            : motion::pixelSpatialDefault();
  for (const auto &[idx, slotRect] : vs_.activeSlotRects) {
    if (idx >= 0 && static_cast<size_t>(idx) < activeList.size()) {
      const auto &type = activeList[idx].type;
      auto &pa = vs_.tilePosAnims[type];
      if (!pa.initialized) {
        pa.initialized = true;
        pa.x.setImmediate(slotRect.x);
        pa.y.setImmediate(slotRect.y);
        pa.w.setImmediate(slotRect.w);
      } else {
        dirty |= motion::driveSpring(pa.x, slotRect.x, tilePosSpec, nowMs);
        dirty |= motion::driveSpring(pa.y, slotRect.y, tilePosSpec, nowMs);
        dirty |= motion::driveSpring(pa.w, slotRect.w, tilePosSpec, nowMs);
      }
    }
  }

  // Notification group/item expand/collapse & swipe/dismiss animations
  for (auto &[app, anim] : vs_.notifGroupExpandAnim) {
    dirty |= anim.update(nowMs);
  }
  for (auto &[id, anim] : vs_.notifItemExpandAnim) {
    dirty |= anim.update(nowMs);
  }
  for (auto &[app, anim] : vs_.notifGroupSwipeX) {
    dirty |= anim.update(nowMs);
  }
  for (auto &[id, anim] : vs_.notifItemDismissX) {
    dirty |= anim.update(nowMs);
  }
  for (auto &[key, anim] : vs_.dialogRowExpandAnim) {
    dirty |= anim.update(nowMs);
  }
  if (vs_.activeDialog == RightDialogKind::Wifi &&
      !vs_.dialogExpandedKey.empty() &&
      svc_.network.state().lastErrorSsid == vs_.dialogExpandedKey &&
      !vs_.wifiForcePasswordEntry) {
    vs_.wifiForcePasswordEntry = true;
    vs_.wifiPassFocused = true;
    dirty = true;
  }
  bool btAnimActive =
      (vs_.activeDialog == RightDialogKind::Bluetooth &&
       svc_.bluetooth.state().enabled &&
       (svc_.bluetooth.state().discovering ||
        !svc_.bluetooth.state().busyDevicePath.empty()));
  bool wifiAnimActive =
      (vs_.activeDialog == RightDialogKind::Wifi &&
       svc_.network.state().wifiEnabled &&
       (svc_.network.state().wifiScanning ||
        !svc_.network.state().connectingSsid.empty()));
  if (btAnimActive || wifiAnimActive) {
    dirty = true;
    dlgDirtyReason_ = btAnimActive ? "btDiscovering" : "wifiScanning";
  }
  if (vs_.activeDialog == RightDialogKind::Wifi && vs_.wifiPassFocused) {
    bool caretVis = ((static_cast<uint64_t>(nowMs) / 530) % 2) == 0;
    if (caretVis != lastWifiCaretVisible_) {
      lastWifiCaretVisible_ = caretVis;
      dirty = true;
    }
  }

  // Finalize pending single-item dismissals once slid out
  if (!pendingDismissIds_.empty()) {
    for (auto it = pendingDismissIds_.begin();
         it != pendingDismissIds_.end();) {
      int id = *it;
      auto dit = vs_.notifItemDismissX.find(id);
      if (dit == vs_.notifItemDismissX.end() || !dit->second.running() ||
          std::abs(dit->second.value()) > 320.0) {
        vs_.notifItemDismissX.erase(id);
        vs_.notifItemExpanded.erase(id);
        vs_.notifItemExpandAnim.erase(id);
        svc_.notifications.discard(id);
        it = pendingDismissIds_.erase(it);
        dirty = true;
      } else {
        ++it;
      }
    }
  }

  // Finalize pending group dismissals once slid out
  if (!pendingDismissGroups_.empty()) {
    for (auto it = pendingDismissGroups_.begin();
         it != pendingDismissGroups_.end();) {
      const std::string app = *it;
      auto sit = vs_.notifGroupSwipeX.find(app);
      if (sit == vs_.notifGroupSwipeX.end() || !sit->second.running() ||
          std::abs(sit->second.value()) > 340.0) {
        std::vector<int> ids;
        for (const auto &n : svc_.notifications.list()) {
          std::string key = n.appName.empty() ? "System" : n.appName;
          if (key == app)
            ids.push_back(n.id);
        }
        vs_.notifGroupSwipeX.erase(app);
        vs_.notifGroupExpanded.erase(app);
        vs_.notifGroupExpandAnim.erase(app);
        for (int id : ids) {
          vs_.notifItemDismissX.erase(id);
          vs_.notifItemExpanded.erase(id);
          vs_.notifItemExpandAnim.erase(id);
          svc_.notifications.discard(id);
        }
        it = pendingDismissGroups_.erase(it);
        dirty = true;
      } else {
        ++it;
      }
    }
  }

  // Finalize Clear-All staggered cascade
  if (clearingAll_ && clearCascadeAnim_.value() >= 0.99) {
    clearingAll_ = false;
    clearCascadeAnim_.setImmediate(0.0);
    vs_.notifGroupExpanded.clear();
    vs_.notifGroupExpandAnim.clear();
    vs_.notifItemExpanded.clear();
    vs_.notifItemExpandAnim.clear();
    vs_.notifGroupSwipeX.clear();
    vs_.notifItemDismissX.clear();
    svc_.notifications.discardAll();
    dirty = true;
  }

  // Prune stale notification animation maps for removed items/groups once settled
  if (!vs_.notifItemDismissX.empty() || !vs_.notifGroupExpanded.empty() ||
      !vs_.notifGroupExpandAnim.empty() || !vs_.notifItemExpanded.empty() ||
      !vs_.notifItemExpandAnim.empty() || !vs_.notifGroupSwipeX.empty()) {
    std::unordered_set<int> liveIds;
    std::unordered_set<std::string> liveApps;
    for (const auto &n : svc_.notifications.list()) {
      liveIds.insert(n.id);
      liveApps.insert(n.appName.empty() ? "System" : n.appName);
    }
    for (auto it = vs_.notifItemDismissX.begin();
         it != vs_.notifItemDismissX.end();) {
      if (liveIds.count(it->first) == 0 && !it->second.running())
        it = vs_.notifItemDismissX.erase(it);
      else
        ++it;
    }
    for (auto it = vs_.notifItemExpandAnim.begin();
         it != vs_.notifItemExpandAnim.end();) {
      if (liveIds.count(it->first) == 0 && !it->second.running())
        it = vs_.notifItemExpandAnim.erase(it);
      else
        ++it;
    }
    for (auto it = vs_.notifItemExpanded.begin();
         it != vs_.notifItemExpanded.end();) {
      if (liveIds.count(it->first) == 0 &&
          vs_.notifItemExpandAnim.count(it->first) == 0)
        it = vs_.notifItemExpanded.erase(it);
      else
        ++it;
    }
    for (auto it = vs_.notifGroupExpandAnim.begin();
         it != vs_.notifGroupExpandAnim.end();) {
      if (liveApps.count(it->first) == 0 && !it->second.running())
        it = vs_.notifGroupExpandAnim.erase(it);
      else
        ++it;
    }
    for (auto it = vs_.notifGroupSwipeX.begin();
         it != vs_.notifGroupSwipeX.end();) {
      if (liveApps.count(it->first) == 0 && !it->second.running())
        it = vs_.notifGroupSwipeX.erase(it);
      else
        ++it;
    }
    for (auto it = vs_.notifGroupExpanded.begin();
         it != vs_.notifGroupExpanded.end();) {
      if (liveApps.count(it->first) == 0 &&
          vs_.notifGroupExpandAnim.count(it->first) == 0)
        it = vs_.notifGroupExpanded.erase(it);
      else
        ++it;
    }
  }

  // Expire "copied" confirmation icon timers
  for (auto it = vs_.notifCopiedUntilMs.begin();
       it != vs_.notifCopiedUntilMs.end();) {
    if (nowMs >= it->second) {
      it = vs_.notifCopiedUntilMs.erase(it);
      dirty = true;
    } else {
      ++it;
    }
  }

  vs_.bottomHeightPx = bottomHeightInit_ ? bottomHeightAnim_.value() : -1.0;
  vs_.centerOpacity = std::clamp(centerOpacityAnim_.value(), 0.0, 1.0);
  vs_.railIndicatorIdx = railIndicatorAnim_.value();
  vs_.bottomTabFade = std::clamp(bottomTabFadeAnim_.value(), 0.0, 1.0);
  vs_.bottomTabSlideY = bottomTabSlideAnim_.value();
  vs_.todoTabIdx1 = todoTabIdx1_.value();
  vs_.todoTabIdx2 = todoTabIdx2_.value();
  vs_.timerTabIdx1 = timerTabIdx1_.value();
  vs_.timerTabIdx2 = timerTabIdx2_.value();
  vs_.editModeFrac = std::clamp(editModeAnim_.value(), 0.0, 1.06);
  vs_.dialogFrac = std::clamp(dialogAnim_.value(), -0.04, 1.10);
  vs_.todoModalFrac = std::clamp(todoModalAnim_.value(), 0.0, 1.08);
  if (vs_.notifListRect.h > 1.0) {
    if (notifScrollAnim_.target() > vs_.notifMaxScroll) {
      notifScrollAnim_.animateTo(vs_.notifMaxScroll, motion::pixelSmooth(),
                                 nowMs);
      dirty = true;
    }
    vs_.notifScrollY =
        std::clamp(notifScrollAnim_.value(), 0.0, vs_.notifMaxScroll);
  } else {
    vs_.notifScrollY = notifScrollAnim_.value();
  }
  if (vs_.todoListRect.h > 1.0) {
    if (todoScrollAnim_.target() > vs_.todoMaxScroll) {
      todoScrollAnim_.animateTo(vs_.todoMaxScroll, motion::pixelSmooth(),
                                nowMs);
      dirty = true;
    }
    vs_.todoScrollY =
        std::clamp(todoScrollAnim_.value(), 0.0, vs_.todoMaxScroll);
  } else {
    vs_.todoScrollY = todoScrollAnim_.value();
  }
  if (vs_.lapListRect.h > 1.0) {
    if (lapScrollAnim_.target() > vs_.lapMaxScroll) {
      lapScrollAnim_.animateTo(vs_.lapMaxScroll, motion::pixelSmooth(), nowMs);
      dirty = true;
    }
    vs_.lapScrollY = std::clamp(lapScrollAnim_.value(), 0.0, vs_.lapMaxScroll);
  } else {
    vs_.lapScrollY = lapScrollAnim_.value();
  }
  if (vs_.dialogListRect.h > 1.0) {
    if (dialogScrollAnim_.target() > vs_.dialogMaxScroll) {
      dialogScrollAnim_.animateTo(vs_.dialogMaxScroll, motion::pixelSmooth(),
                                  nowMs);
      dirty = true;
    }
    vs_.dialogScrollY =
        std::clamp(dialogScrollAnim_.value(), 0.0, vs_.dialogMaxScroll);
  } else {
    vs_.dialogScrollY = dialogScrollAnim_.value();
  }
  vs_.dndToggledFrac = std::clamp(dndToggledAnim_.value(), 0.0, 1.0);
  vs_.dndBounceFrac = std::max(0.0, dndBounceAnim_.value());
  vs_.dndWobbleRad = std::clamp(dndWobbleAnim_.value(), -0.45, 0.45);
  vs_.clearBounceFrac = std::max(0.0, clearBounceAnim_.value());
  vs_.clearSweepFrac = clearSweepAnim_.value();
  vs_.emptyPlaceholderFrac = std::clamp(emptyPlaceholderAnim_.value(), 0.0, 1.0);
  vs_.clearCascadeProgress = std::clamp(clearCascadeAnim_.value(), 0.0, 1.0);

  if (vs_.activeDialog == RightDialogKind::None && !dialogAnim_.running() &&
      std::abs(dialogAnim_.value()) <= 0.01) {
    vs_.renderedDialog = RightDialogKind::None;
    vs_.dialogOriginRect = {};
    vs_.dialogOriginType.clear();
    vs_.releaseRenderCaches();
  }

  if (dirty)
    requestRedraw();
}

uint64_t SidebarRight::nextWakeupMs(uint64_t nowMs) const {
  if (!surface_.isCreated())
    return std::numeric_limits<uint64_t>::max();
  bool anim = bottomHeightAnim_.running() || centerOpacityAnim_.running() ||
              railIndicatorAnim_.running() || bottomTabFadeAnim_.running() ||
              bottomTabSlideAnim_.running() || todoTabIdx1_.running() ||
              todoTabIdx2_.running() || timerTabIdx1_.running() ||
              timerTabIdx2_.running() || editModeAnim_.running() ||
              dialogAnim_.running() || todoModalAnim_.running() ||
              notifScrollAnim_.running() || todoScrollAnim_.running() ||
              lapScrollAnim_.running() || dialogScrollAnim_.running() ||
              dndToggledAnim_.running() || dndBounceAnim_.running() ||
              dndWobbleAnim_.running() || clearBounceAnim_.running() ||
              clearSweepAnim_.running() || emptyPlaceholderAnim_.running() ||
              clearCascadeAnim_.running() || clearingAll_ ||
              !pendingDismissIds_.empty() || !pendingDismissGroups_.empty() ||
              vs_.hoverAnims.running();
  if (!anim) {
    for (const auto &[k, ta] : vs_.toggleAnims) {
      if (ta.toggledColorT.running() || ta.toggledShapeT.running() ||
          ta.bounceT.running()) {
        anim = true;
        break;
      }
    }
  }
  if (!anim) {
    for (const auto &[k, pa] : vs_.tilePosAnims) {
      if (pa.x.running() || pa.y.running() || pa.w.running()) {
        anim = true;
        break;
      }
    }
  }
  if (!anim) {
    for (const auto &[k, ea] : vs_.notifGroupExpandAnim) {
      if (ea.running()) {
        anim = true;
        break;
      }
    }
    for (const auto &[k, ea] : vs_.notifItemExpandAnim) {
      if (ea.running()) {
        anim = true;
        break;
      }
    }
    for (const auto &[k, sa] : vs_.notifGroupSwipeX) {
      if (sa.running()) {
        anim = true;
        break;
      }
    }
    for (const auto &[k, da] : vs_.notifItemDismissX) {
      if (da.running()) {
        anim = true;
        break;
      }
    }
  }
  if (!anim) {
    for (const auto &[k, ea] : vs_.dialogRowExpandAnim) {
      if (ea.running()) {
        anim = true;
        break;
      }
    }
  }
  bool dlgIndeterminate =
      (vs_.activeDialog == RightDialogKind::Bluetooth &&
       svc_.bluetooth.state().enabled &&
       (svc_.bluetooth.state().discovering ||
        !svc_.bluetooth.state().busyDevicePath.empty())) ||
      (vs_.activeDialog == RightDialogKind::Wifi &&
       svc_.network.state().wifiEnabled &&
       (svc_.network.state().wifiScanning ||
        !svc_.network.state().connectingSsid.empty()));
  if (anim || dlgIndeterminate)
    return (surface_.isFramePending() || !surface_.isConfigured())
               ? std::numeric_limits<uint64_t>::max()
               : 0;
  uint64_t nextCopy = std::numeric_limits<uint64_t>::max();
  if (nightLightSavePending_) {
    uint64_t at = static_cast<uint64_t>(std::max(0.0, nightLightSaveAtMs_));
    nextCopy = std::min(nextCopy, (at <= nowMs) ? 0 : (at - nowMs));
  }
  if (vs_.activeDialog == RightDialogKind::Wifi && vs_.wifiPassFocused) {
    nextCopy = std::min<uint64_t>(nextCopy, 530 - (nowMs % 530) + 2);
  }
  for (const auto &[id, until] : vs_.notifCopiedUntilMs) {
    uint64_t rem = (until <= nowMs) ? 0 : (until - nowMs);
    nextCopy = std::min(nextCopy, rem);
  }
  return nextCopy;
}

void SidebarRight::requestRedraw() {
  if (surface_.isCreated())
    host_.requestRedraw();
}

void SidebarRight::render(ltk::Painter &p, int w, int h) {
  uint64_t ts = (lastTickMs_ > 0.0) ? static_cast<uint64_t>(lastTickMs_)
                                    : steadyNowMs();
  vs_.dialogAnimRunning = dialogAnim_.running();
  static const bool kProfileDialog = []() {
    const char *env = std::getenv("LBAR_PROFILE_DIALOG");
    return env && env[0] && env[0] != '0';
  }();
  bool logFrame =
      kProfileDialog && (dialogAnim_.running() || dlgLogFramesLeft_ > 0);
  double t0 = logFrame ? steadyNowMsF() : 0.0;
  renderSidebarRight(p, svc_, w, h, vs_, ts, surface_.scaleFactor());
  if (logFrame) {
    double t1 = steadyNowMsF();
    double dt = (dlgLastFrameMs_ > 0.0) ? (t0 - dlgLastFrameMs_) : 0.0;
    dlgLastFrameMs_ = t0;
    if (dlgLogFramesLeft_ > 0)
      --dlgLogFramesLeft_;
    const char *kindStr = "none";
    switch (vs_.activeDialog != RightDialogKind::None ? vs_.activeDialog
                                                      : vs_.renderedDialog) {
    case RightDialogKind::Wifi:
      kindStr = "wifi";
      break;
    case RightDialogKind::Bluetooth:
      kindStr = "bt";
      break;
    case RightDialogKind::AudioOutput:
      kindStr = "audioOut";
      break;
    case RightDialogKind::AudioInput:
      kindStr = "audioIn";
      break;
    case RightDialogKind::NightLight:
      kindStr = "nightLight";
      break;
    case RightDialogKind::KdeConnect:
      kindStr = "kdeConnect";
      break;
    default:
      break;
    }
    const char *reason = dialogAnim_.running() ? "dialogAnim" : dlgDirtyReason_;
    std::fprintf(stderr,
                 "[dlg=%s t=%.3f dt=%.1fms] total=%.2f backdrop=%.2f "
                 "shadow=%.2f pushGroup=%.2f content=%.2f popPaint=%.2f "
                 "dirtyBy=%s\n",
                 kindStr, vs_.dialogFrac, dt, t1 - t0, vs_.dlgBackdropMs,
                 vs_.dlgShadowMs, vs_.dlgPushGroupMs, vs_.dlgContentMs,
                 vs_.dlgPopPaintMs, reason);
  }
}

void SidebarRight::openDialog(RightDialogKind kind,
                              const std::string &originType) {
  vs_.activeDialog = kind;
  vs_.renderedDialog = kind;
  vs_.dialogScrollY = 0.0;
  vs_.dialogExpandedKey.clear();
  vs_.dialogRowExpandAnim.clear();
  vs_.wifiPassInput.clear();
  vs_.wifiPassVisible = false;
  vs_.wifiPassFocused = false;
  vs_.wifiForcePasswordEntry = false;
  svc_.network.clearError();
  dialogScrollAnim_.setImmediate(0.0);

  // Capture exact tile geometry/color/icon for Android Material 3 Container Transform
  vs_.dialogOriginRect = {};
  vs_.dialogOriginType = originType;
  vs_.dialogOriginIcon.clear();
  vs_.dialogOriginTitle.clear();
  if (!originType.empty()) {
    auto rit = vs_.lastTileRects.find(originType);
    if (rit != vs_.lastTileRects.end()) {
      vs_.dialogOriginRect = rit->second;
      auto radIt = vs_.lastTileRadii.find(originType);
      vs_.dialogOriginRadius =
          (radIt != vs_.lastTileRadii.end()) ? radIt->second : 24.0;
      auto colIt = vs_.lastTileColors.find(originType);
      vs_.dialogOriginColor =
          (colIt != vs_.lastTileColors.end())
              ? colIt->second
              : svc_.cfg.appearance().colors.colLayer2;
      auto tm = svc_.quickToggles.modelFor(originType, svc_);
      vs_.dialogOriginIcon = tm.icon;
      vs_.dialogOriginTitle = tm.name;
    }
  }

  dialogAnim_.setImmediate(0.0);
  dialogAnim_.animateTo(1.0, motion::spatialDefault(), steadyNowMsF());
  vs_.dialogContentCache.invalidate();
  vs_.dialogContentHits.clear();
  vs_.dialogContentCacheKey = 0;
  dlgLogFramesLeft_ = 30;
  dlgLastFrameMs_ = 0.0;
  dlgDirtyReason_ = "openDialog";
  if (kind == RightDialogKind::Wifi) {
    svc_.network.enableWifi(true);
    svc_.network.rescanWifi();
  } else if (kind == RightDialogKind::Bluetooth) {
    svc_.bluetooth.setEnabled(true);
    svc_.bluetooth.setDiscovering(true);
    svc_.bluetooth.setFastPoll(true);
  } else if (kind == RightDialogKind::KdeConnect) {
    svc_.quickToggles.refreshExternal();
  } else if (kind == RightDialogKind::AudioOutput ||
             kind == RightDialogKind::AudioInput) {
    svc_.audio.refresh();
  }
  requestRedraw();
}

void SidebarRight::closeDialog() {
  if (vs_.activeDialog == RightDialogKind::Bluetooth) {
    svc_.bluetooth.setDiscovering(false);
    svc_.bluetooth.setFastPoll(false);
  }
  vs_.activeDialog = RightDialogKind::None;
  vs_.dialogExpandedKey.clear();
  vs_.dialogRowExpandAnim.clear();
  vs_.wifiPassInput.clear();
  vs_.wifiPassVisible = false;
  vs_.wifiPassFocused = false;
  vs_.wifiForcePasswordEntry = false;
  svc_.network.clearError();
  dialogAnim_.animateTo(0.0, motion::spatialDefault(), steadyNowMsF());
  requestRedraw();
}

void SidebarRight::updateDraggedSlider(double x) {
  for (const auto &h : vs_.hits) {
    if (h.kind != vs_.draggedSliderKind)
      continue;
    if (h.kind == SrHitKind::DialogAudioStreamSlider &&
        h.index != vs_.draggedSliderId)
      continue;
    double t = std::clamp((x - h.rect.x) / std::max(1.0, h.rect.w), 0.0, 1.0);
    vs_.dragSliderValue = t;
    if (h.kind == SrHitKind::SliderBrightness) {
      if (t >= 0.3) {
        if (svc_.brightness.state().gamma != 100)
          svc_.brightness.setGamma(100, false);
        svc_.brightness.setBrightness((t - 0.3) / 0.7);
      } else {
        svc_.brightness.setBrightness(0.0);
        int g = static_cast<int>(20.0 + (t / 0.3) * 80.0);
        svc_.brightness.setGamma(std::clamp(g, 20, 100), true);
      }
    } else if (h.kind == SrHitKind::SliderVolume) {
      svc_.audio.setSinkVolume(t);
    } else if (h.kind == SrHitKind::SliderMic) {
      svc_.audio.setSourceVolume(t);
    } else if (h.kind == SrHitKind::DialogAudioStreamSlider) {
      svc_.audio.setNodeVolume(h.index, t);
    } else if (h.kind == SrHitKind::DialogNlTempSlider) {
      int tempK = static_cast<int>(6500.0 - t * 5300.0);
      svc_.cfg.setNightLight(svc_.cfg.config().nightLightAutomatic,
                             std::clamp(tempK, 1200, 6500), false);
      nightLightSavePending_ = true;
      nightLightSaveAtMs_ = steadyNowMsF() + 250.0;
      if (svc_.brightness.state().tempActive)
        svc_.brightness.setTemperature(std::clamp(tempK, 1200, 6500));
    } else if (h.kind == SrHitKind::DialogNlBrightSlider) {
      svc_.brightness.setBrightness(t);
    } else if (h.kind == SrHitKind::DialogNlGammaSlider) {
      svc_.brightness.setGamma(
          std::clamp(static_cast<int>(20.0 + t * 80.0), 20, 100));
    }
    requestRedraw();
    return;
  }
}

void SidebarRight::editToggleClick(const SrHitZone &hit, bool isRightClick) {
  auto toggles = svc_.cfg.config().androidToggles;
  if (isRightClick) {
    if (hit.index >= 0 && static_cast<size_t>(hit.index) < toggles.size()) {
      toggles[hit.index].size = (toggles[hit.index].size == 1) ? 2 : 1;
      svc_.cfg.setAndroidToggles(toggles);
      requestRedraw();
    }
    return;
  }
  if (hit.index >= 0 && static_cast<size_t>(hit.index) < toggles.size()) {
    toggles.erase(toggles.begin() + hit.index);
  } else {
    toggles.push_back(
        {hit.strData, svc_.quickToggles.defaultSizeFor(hit.strData)});
  }
  svc_.cfg.setAndroidToggles(toggles);
  requestRedraw();
}

void SidebarRight::editToggleScroll(const SrHitZone &hit, int delta) {
  auto toggles = svc_.cfg.config().androidToggles;
  if (hit.index < 0 || static_cast<size_t>(hit.index) >= toggles.size())
    return;
  int target = hit.index + delta;
  if (target < 0 || static_cast<size_t>(target) >= toggles.size())
    return;
  std::swap(toggles[hit.index], toggles[target]);
  svc_.cfg.setAndroidToggles(toggles);
  requestRedraw();
}

void SidebarRight::updateEditDragPreview(double x, double y) {
  vs_.editDragX = x;
  vs_.editDragY = y;
  auto base = svc_.cfg.config().androidToggles;
  // Remove dragged item from base list to compute clean insertion slot
  auto without = base;
  without.erase(std::remove_if(without.begin(), without.end(),
                               [&](const QuickToggleEntry &e) {
                                 return e.type == vs_.editDragType;
                               }),
                without.end());

  bool overUnused = (vs_.androidDividerY > 10.0 && y > vs_.androidDividerY);
  vs_.editDragOverUnused = overUnused;
  if (overUnused) {
    vs_.editPreviewToggles = without;
    vs_.editDragInsertIdx = -1;
    requestRedraw();
    return;
  }

  // Find nearest active slot center
  int bestIdx = static_cast<int>(without.size());
  double bestDist = 1e18;
  for (const auto &[idx, r] : vs_.activeSlotRects) {
    double cx = r.x + r.w * 0.5;
    double cy = r.y + r.h * 0.5;
    double dx = x - cx;
    double dy = y - cy;
    double d = dx * dx + dy * dy * 1.4;
    if (d < bestDist) {
      bestDist = d;
      bestIdx = std::clamp(idx, 0, static_cast<int>(without.size()));
    }
  }
  vs_.editDragInsertIdx = bestIdx;
  vs_.editPreviewToggles = without;
  vs_.editPreviewToggles.insert(vs_.editPreviewToggles.begin() + bestIdx,
                                {vs_.editDragType, vs_.editDragSize});
  requestRedraw();
}

void SidebarRight::commitEditDrag() {
  if (vs_.editDragging) {
    svc_.cfg.setAndroidToggles(vs_.editPreviewToggles);
  }
  cancelEditDrag();
  requestRedraw();
}

void SidebarRight::cancelEditDrag() {
  editDragCandidate_ = false;
  vs_.editDragging = false;
  vs_.editDragType.clear();
  vs_.editDragOverUnused = false;
  vs_.editDragInsertIdx = -1;
  vs_.editPreviewToggles.clear();
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  wl_.setCursor(desiredCursor_);
}

void SidebarRight::toggleNotifGroup(const std::string &appName) {
  if (appName.empty())
    return;
  bool prev = vs_.notifGroupExpanded[appName];
  bool next = !prev;
  vs_.notifGroupExpanded[appName] = next;
  if (!vs_.useLiveAnims || !surface_.isCreated()) {
    vs_.notifGroupExpandAnim[appName].setImmediate(next ? 1.0 : 0.0);
  } else {
    if (vs_.notifGroupExpandAnim.find(appName) ==
        vs_.notifGroupExpandAnim.end()) {
      vs_.notifGroupExpandAnim[appName].setImmediate(prev ? 1.0 : 0.0);
    }
    vs_.notifGroupExpandAnim[appName].animateTo(
        next ? 1.0 : 0.0, motion::spatialDefault(), steadyNowMsF());
  }
  requestRedraw();
}

void SidebarRight::toggleNotifItem(int id) {
  bool prev = vs_.notifItemExpanded[id];
  bool next = !prev;
  vs_.notifItemExpanded[id] = next;
  if (!vs_.useLiveAnims || !surface_.isCreated()) {
    vs_.notifItemExpandAnim[id].setImmediate(next ? 1.0 : 0.0);
  } else {
    if (vs_.notifItemExpandAnim.find(id) == vs_.notifItemExpandAnim.end()) {
      vs_.notifItemExpandAnim[id].setImmediate(prev ? 1.0 : 0.0);
    }
    vs_.notifItemExpandAnim[id].animateTo(
        next ? 1.0 : 0.0, motion::spatialDefault(), steadyNowMsF());
  }
  requestRedraw();
}

void SidebarRight::flushPendingNotifDismissals() {
  if (clearingAll_) {
    clearingAll_ = false;
    clearCascadeAnim_.setImmediate(0.0);
    pendingDismissIds_.clear();
    pendingDismissGroups_.clear();
    vs_.notifGroupExpanded.clear();
    vs_.notifGroupExpandAnim.clear();
    vs_.notifItemExpanded.clear();
    vs_.notifItemExpandAnim.clear();
    vs_.notifGroupSwipeX.clear();
    vs_.notifItemDismissX.clear();
    svc_.notifications.discardAll();
    return;
  }
  if (!pendingDismissIds_.empty()) {
    auto ids = std::move(pendingDismissIds_);
    pendingDismissIds_.clear();
    for (int id : ids) {
      vs_.notifItemDismissX.erase(id);
      vs_.notifItemExpanded.erase(id);
      vs_.notifItemExpandAnim.erase(id);
      svc_.notifications.discard(id);
    }
  }
  if (!pendingDismissGroups_.empty()) {
    auto apps = std::move(pendingDismissGroups_);
    pendingDismissGroups_.clear();
    for (const auto &app : apps) {
      std::vector<int> ids;
      for (const auto &n : svc_.notifications.list()) {
        std::string key = n.appName.empty() ? "System" : n.appName;
        if (key == app)
          ids.push_back(n.id);
      }
      vs_.notifGroupSwipeX.erase(app);
      vs_.notifGroupExpanded.erase(app);
      vs_.notifGroupExpandAnim.erase(app);
      for (int id : ids) {
        vs_.notifItemDismissX.erase(id);
        vs_.notifItemExpanded.erase(id);
        vs_.notifItemExpandAnim.erase(id);
        svc_.notifications.discard(id);
      }
    }
  }
}

void SidebarRight::startDismissNotif(int id, bool left) {
  if (!vs_.useLiveAnims || !surface_.isCreated()) {
    vs_.notifItemDismissX.erase(id);
    vs_.notifItemExpanded.erase(id);
    vs_.notifItemExpandAnim.erase(id);
    svc_.notifications.discard(id);
    requestRedraw();
    return;
  }
  auto &anim = vs_.notifItemDismissX[id];
  anim.animateTo(left ? -380.0 : 380.0, motion::pixelSpatialDefault(),
                 steadyNowMsF());
  if (std::find(pendingDismissIds_.begin(), pendingDismissIds_.end(), id) ==
      pendingDismissIds_.end()) {
    pendingDismissIds_.push_back(id);
  }
  requestRedraw();
}

void SidebarRight::startDismissGroup(const std::string &appName, bool left) {
  if (!vs_.useLiveAnims || !surface_.isCreated()) {
    std::vector<int> ids;
    for (const auto &n : svc_.notifications.list()) {
      std::string key = n.appName.empty() ? "System" : n.appName;
      if (key == appName)
        ids.push_back(n.id);
    }
    vs_.notifGroupSwipeX.erase(appName);
    vs_.notifGroupExpanded.erase(appName);
    vs_.notifGroupExpandAnim.erase(appName);
    for (int id : ids) {
      vs_.notifItemDismissX.erase(id);
      vs_.notifItemExpanded.erase(id);
      vs_.notifItemExpandAnim.erase(id);
      svc_.notifications.discard(id);
    }
    requestRedraw();
    return;
  }
  auto &anim = vs_.notifGroupSwipeX[appName];
  anim.animateTo(left ? -420.0 : 420.0, motion::pixelSpatialDefault(),
                 steadyNowMsF());
  if (std::find(pendingDismissGroups_.begin(), pendingDismissGroups_.end(),
                appName) == pendingDismissGroups_.end()) {
    pendingDismissGroups_.push_back(appName);
  }
  requestRedraw();
}

void SidebarRight::startClearAllNotifications() {
  if (svc_.notifications.list().empty() || clearingAll_)
    return;
  if (!vs_.useLiveAnims || !surface_.isCreated()) {
    vs_.notifGroupExpanded.clear();
    vs_.notifGroupExpandAnim.clear();
    vs_.notifItemExpanded.clear();
    vs_.notifItemExpandAnim.clear();
    vs_.notifGroupSwipeX.clear();
    vs_.notifItemDismissX.clear();
    svc_.notifications.discardAll();
    requestRedraw();
    return;
  }
  clearingAll_ = true;
  clearCascadeAnim_.animateFromTo(0.0, 1.0, motion::spatialDefault(),
                                  steadyNowMsF());
  requestRedraw();
}

void SidebarRight::handleMotion(double x, double y) {
  double now = steadyNowMsF();
  pointerX_ = x;
  pointerY_ = y;
  if (vs_.draggingSlider) {
    updateDraggedSlider(x);
    return;
  }
  if (editDragCandidate_ && !vs_.editDragging) {
    double dx = x - editDragStartX_;
    double dy = y - editDragStartY_;
    if (dx * dx + dy * dy >= 36.0) {
      vs_.editDragging = true;
      vs_.editDragType = editDragHit_.strData;
      vs_.editDragSize = 1;
      vs_.editDragFromUnused = (editDragOrigIdx_ < 0);
      if (editDragOrigIdx_ >= 0 &&
          static_cast<size_t>(editDragOrigIdx_) <
              svc_.cfg.config().androidToggles.size()) {
        vs_.editDragSize = svc_.cfg.config().androidToggles[editDragOrigIdx_].size;
      }
      vs_.editDragGrabX = editDragStartX_ - editDragHit_.rect.x;
      vs_.editDragGrabY = editDragStartY_ - editDragHit_.rect.y;
      desiredCursor_ = ltk::wayland::CursorKind::Grabbing;
      wl_.setCursor(desiredCursor_);
      updateEditDragPreview(x, y);
      return;
    }
  }
  if (vs_.editDragging) {
    desiredCursor_ = ltk::wayland::CursorKind::Grabbing;
    wl_.setCursor(desiredCursor_);
    updateEditDragPreview(x, y);
    return;
  }
  if (notifSwipeCandidate_) {
    double dx = x - notifSwipeStartX_;
    double dy = y - notifSwipeStartY_;
    if (!vs_.notifSwipingGroup.empty() ||
        (std::abs(dx) > 8.0 && std::abs(dx) > std::abs(dy) * 1.2)) {
      vs_.notifSwipingGroup = notifSwipeApp_;
      vs_.notifSwipeOffsetX = dx;
      requestRedraw();
      return;
    }
  }
  auto hit = hitTestSidebarRight(vs_, x, y);
  int prevHover = vs_.hoverAnims.hoveredId();
  vs_.hoverAnims.setHovered(hit.animId, now);
  if (vs_.hoverAnims.hoveredId() != prevHover)
    requestRedraw();

  bool clickable = (hit.kind != SrHitKind::None && hit.kind != SrHitKind::Card &&
                    hit.kind != SrHitKind::DialogScrim);
  if (hit.kind == SrHitKind::TodoModalInput ||
      hit.kind == SrHitKind::DialogWifiPassInput)
    desiredCursor_ = ltk::wayland::CursorKind::Text;
  else
    desiredCursor_ = clickable ? ltk::wayland::CursorKind::Pointer
                               : ltk::wayland::CursorKind::Default;
  wl_.setCursor(desiredCursor_);
}

void SidebarRight::handleLeave() {
  pointerInside_ = false;
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  double now = steadyNowMsF();
  vs_.hoverAnims.onPointerLeave(now);
  requestRedraw();
}

void SidebarRight::handleButton(uint32_t btn, bool pressed, double x,
                                double y) {
  double nowF = steadyNowMsF();
  uint64_t now = static_cast<uint64_t>(nowF);
  pointerX_ = x;
  pointerY_ = y;
  auto hit = hitTestSidebarRight(vs_, x, y);

  if (!pressed) {
    vs_.hoverAnims.setPressed(0, false, nowF);
    dndBounceAnim_.animateTo(0.0, motion::spatialFast(), nowF);
    clearBounceAnim_.animateTo(0.0, motion::spatialFast(), nowF);
    for (auto &[k, ta] : vs_.toggleAnims)
      ta.bounceT.animateTo(0.0, motion::spatialFast(), nowF);
    if (vs_.draggingSlider) {
      vs_.draggingSlider = false;
      if (nightLightSavePending_) {
        nightLightSavePending_ = false;
        svc_.cfg.setNightLight(svc_.cfg.config().nightLightAutomatic,
                               svc_.cfg.config().nightLightColorTemp, true);
      }
    }
    if (vs_.editDragging) {
      commitEditDrag();
      return;
    }
    if (editDragCandidate_) {
      SrHitZone clickHit = editDragHit_;
      editDragCandidate_ = false;
      editToggleClick(clickHit, false);
      return;
    }
    if (notifSwipeCandidate_) {
      notifSwipeCandidate_ = false;
      if (!vs_.notifSwipingGroup.empty()) {
        std::string app = vs_.notifSwipingGroup;
        double dx = vs_.notifSwipeOffsetX;
        vs_.notifSwipingGroup.clear();
        vs_.notifSwipeOffsetX = 0.0;
        if (std::abs(dx) > 70.0) {
          startDismissGroup(app, dx < 0.0);
        } else {
          auto &sa = vs_.notifGroupSwipeX[app];
          sa.setImmediate(dx);
          sa.animateTo(0.0, motion::pixelSpatialFast(), nowF);
        }
      } else if (btn == BTN_LEFT && std::abs(x - notifSwipeStartX_) < 8.0 &&
                 std::abs(y - notifSwipeStartY_) < 8.0) {
        toggleNotifGroup(notifSwipeApp_);
      }
      notifSwipeApp_.clear();
    }
    requestRedraw();
    return;
  }

  if (hit.animId != 0)
    vs_.hoverAnims.setPressed(hit.animId, true, nowF);

  // Collapse expanded bottom widget when clicking outside it; still deliver
  // clicks aimed at real controls (SysSettings, Quick Tiles, sliders, etc.).
  if (vs_.bottomExpanded && !vs_.bottomCollapsed &&
      vs_.activeDialog == RightDialogKind::None &&
      !vs_.bottomCardRect.contains(x, y)) {
    vs_.bottomExpanded = false;
    requestRedraw();
    if (hit.kind == SrHitKind::None || hit.kind == SrHitKind::Card)
      return;
  }

  bool isLeft = (btn == BTN_LEFT);
  bool isRight = (btn == BTN_RIGHT);

  switch (hit.kind) {
  case SrHitKind::SysEdit:
    if (isLeft) {
      vs_.editMode = !vs_.editMode;
      requestRedraw();
    }
    break;
  case SrHitKind::SysReload:
    if (isLeft) {
      svc_.cfg.reloadAll();
      svc_.quickToggles.reloadManifests();
      if (svc_.cfg.onConfigChanged)
        svc_.cfg.onConfigChanged();
      if (svc_.cfg.onThemeChanged)
        svc_.cfg.onThemeChanged();
      svc_.runner.spawnDetachedAsync({"hyprctl", "reload"});
      requestRedraw();
    }
    break;
  case SrHitKind::SysSettings:
    if (isLeft) {
      launchLogicalSettings("logical-bar");
    }
    break;
  case SrHitKind::SysPower:
    if (isLeft) {
      close();
      if (onOpenSession)
        onOpenSession();
    }
    break;
  case SrHitKind::SliderBrightness:
  case SrHitKind::SliderVolume:
  case SrHitKind::SliderMic:
  case SrHitKind::DialogAudioStreamSlider:
  case SrHitKind::DialogNlTempSlider:
  case SrHitKind::DialogNlBrightSlider:
  case SrHitKind::DialogNlGammaSlider:
    if (isLeft) {
      vs_.draggingSlider = true;
      vs_.draggedSliderKind = hit.kind;
      vs_.draggedSliderId = hit.index;
      updateDraggedSlider(x);
    }
    break;
  case SrHitKind::ToggleIcon:
    if (isLeft) {
      vs_.toggleAnims[hit.strData].bounceT.animateTo(
          1.0, motion::spatialFast(), nowF);
      svc_.quickToggles.triggerMain(hit.strData, svc_);
      requestRedraw();
    }
    break;
  case SrHitKind::ToggleTile:
    vs_.toggleAnims[hit.strData].bounceT.animateTo(
        1.0, motion::spatialFast(), nowF);
    if (vs_.editMode && svc_.cfg.config().quickTogglesStyle == "android") {
      if (isLeft) {
        editDragCandidate_ = true;
        editDragStartX_ = x;
        editDragStartY_ = y;
        editDragOrigIdx_ = hit.index;
        editDragHit_ = hit;
      } else if (isRight) {
        editToggleClick(hit, true);
      }
    } else if (isRight) {
      auto d = QuickToggleService::dialogForType(hit.strData);
      if (d != RightDialogKind::None)
        openDialog(d, hit.strData);
      else if (svc_.quickToggles.hasSecondaryAction(hit.strData))
        svc_.quickToggles.triggerSecondary(hit.strData, svc_);
    } else if (isLeft) {
      auto d = QuickToggleService::dialogForType(hit.strData);
      bool isSplit = false;
      for (const auto &e : svc_.cfg.config().androidToggles) {
        if (e.type == hit.strData && e.size >= 2 &&
            svc_.cfg.config().quickTogglesStyle == "android") {
          isSplit = true;
          break;
        }
      }
      if (isSplit && d != RightDialogKind::None)
        openDialog(d, hit.strData);
      else if (isSplit && svc_.quickToggles.hasSecondaryAction(hit.strData))
        svc_.quickToggles.triggerSecondary(hit.strData, svc_);
      else
        svc_.quickToggles.triggerMain(hit.strData, svc_);
      requestRedraw();
    }
    break;
  case SrHitKind::NotifGroupExpand:
    if (isLeft)
      toggleNotifGroup(hit.strData);
    break;
  case SrHitKind::NotifGroupCard:
    if (isRight) {
      toggleNotifGroup(hit.strData);
    } else if (btn == BTN_MIDDLE) {
      startDismissGroup(hit.strData, false);
    } else if (isLeft) {
      notifSwipeCandidate_ = true;
      notifSwipeStartX_ = x;
      notifSwipeStartY_ = y;
      notifSwipeApp_ = hit.strData;
    }
    break;
  case SrHitKind::NotifItemExpand:
    if (isLeft)
      toggleNotifItem(hit.index);
    break;
  case SrHitKind::NotifClose:
    if (isLeft)
      startDismissNotif(hit.index, false);
    break;
  case SrHitKind::NotifAction:
    if (isLeft) {
      svc_.notifications.invokeAction(hit.index, hit.strData);
      requestRedraw();
    }
    break;
  case SrHitKind::NotifCopy:
    if (isLeft) {
      ltk::wayland::AppLoop::setClipboardText(hit.strData);
      vs_.notifCopiedUntilMs[hit.index] = now + 1500;
      requestRedraw();
    }
    break;
  case SrHitKind::NotifSettings:
    if (isLeft) {
      launchLogicalSettings("logical-bar");
    }
    break;
  case SrHitKind::NotifDnd:
    if (isLeft) {
      svc_.notifications.setSilent(!svc_.notifications.silent());
      dndBounceAnim_.animateTo(1.0, motion::spatialFast(), nowF);
      dndWobbleAnim_.animateFromTo(0.0, 0.0, {420.0, 0.35, 0.001, 0.005}, nowF,
                                   8.0);
      requestRedraw();
    }
    break;
  case SrHitKind::NotifClear:
    if (isLeft) {
      clearBounceAnim_.animateTo(1.0, motion::spatialFast(), nowF);
      clearSweepAnim_.animateFromTo(0.0, 1.0, motion::spatialFast(), nowF);
      startClearAllNotifications();
    }
    break;
  case SrHitKind::BottomCollapse:
    if (isLeft) {
      vs_.bottomCollapsed = !vs_.bottomCollapsed;
      if (vs_.bottomCollapsed)
        vs_.bottomExpanded = false;
      requestRedraw();
    }
    break;
  case SrHitKind::BottomExpand:
    if (isLeft) {
      vs_.bottomExpanded = !vs_.bottomExpanded;
      requestRedraw();
    }
    break;
  case SrHitKind::BottomRailTab:
    if (isLeft)
      switchBottomTab(hit.index);
    break;
  case SrHitKind::CalPrev:
    if (isLeft) {
      --vs_.calendarMonthShift;
      requestRedraw();
    }
    break;
  case SrHitKind::CalNext:
    if (isLeft) {
      ++vs_.calendarMonthShift;
      requestRedraw();
    }
    break;
  case SrHitKind::CalReset:
    if (isLeft) {
      vs_.calendarMonthShift = 0;
      requestRedraw();
    }
    break;
  case SrHitKind::TodoTab:
    if (isLeft)
      switchTodoTab(hit.index);
    break;
  case SrHitKind::TodoToggleDone:
    if (isLeft && hit.index >= 0) {
      svc_.todo.toggleDone(static_cast<size_t>(hit.index));
      requestRedraw();
    }
    break;
  case SrHitKind::TodoDelete:
    if (isLeft && hit.index >= 0) {
      svc_.todo.removeTask(static_cast<size_t>(hit.index));
      requestRedraw();
    }
    break;
  case SrHitKind::TodoFab:
    if (isLeft) {
      vs_.showTodoAddDialog = true;
      vs_.todoInput.clear();
      requestRedraw();
    }
    break;
  case SrHitKind::TodoModalCancel:
    if (isLeft) {
      vs_.showTodoAddDialog = false;
      vs_.todoInput.clear();
      requestRedraw();
    }
    break;
  case SrHitKind::TodoModalAdd:
    if (isLeft && !vs_.todoInput.text().empty()) {
      svc_.todo.addTask(vs_.todoInput.text());
      vs_.todoInput.clear();
      vs_.showTodoAddDialog = false;
      switchTodoTab(0);
      requestRedraw();
    }
    break;
  case SrHitKind::TimerTab:
    if (isLeft)
      switchTimerTab(hit.index);
    break;
  case SrHitKind::PomodoroToggle:
    if (isLeft) {
      svc_.timers.togglePomodoro();
      requestRedraw();
    }
    break;
  case SrHitKind::PomodoroReset:
    if (isLeft) {
      svc_.timers.resetPomodoro();
      requestRedraw();
    }
    break;
  case SrHitKind::StopwatchToggle:
    if (isLeft) {
      svc_.timers.toggleStopwatch();
      requestRedraw();
    }
    break;
  case SrHitKind::StopwatchSecondary:
    if (isLeft) {
      if (svc_.timers.state().stopwatchRunning)
        svc_.timers.stopwatchRecordLap();
      else
        svc_.timers.stopwatchReset();
      requestRedraw();
    }
    break;
  case SrHitKind::DialogScrim:
  case SrHitKind::DialogClose:
    if (isLeft)
      closeDialog();
    break;
  case SrHitKind::DialogDetails:
    if (isLeft) {
      if (vs_.activeDialog == RightDialogKind::Wifi)
        svc_.runner.spawnDetachedAsync(
            {"bash", "-c", svc_.cfg.config().appNetwork});
      else if (vs_.activeDialog == RightDialogKind::Bluetooth)
        svc_.runner.spawnDetachedAsync(
            {"bash", "-c", svc_.cfg.config().appBluetooth});
      else if (vs_.activeDialog == RightDialogKind::KdeConnect)
        svc_.runner.spawnDetachedAsync({"kdeconnect-app"});
      close();
    }
    break;
  case SrHitKind::DialogRefresh:
    if (isLeft) {
      if (vs_.activeDialog == RightDialogKind::Wifi) {
        svc_.network.enableWifi(true);
        svc_.network.rescanWifi();
      } else if (vs_.activeDialog == RightDialogKind::Bluetooth) {
        svc_.bluetooth.setEnabled(true);
        svc_.bluetooth.setDiscovering(true);
        svc_.bluetooth.refresh();
      }
      requestRedraw();
    }
    break;
  case SrHitKind::DialogWifiRow:
    if (isLeft) {
      std::string nextKey =
          (vs_.dialogExpandedKey == hit.strData) ? "" : hit.strData;
      vs_.dialogExpandedKey = nextKey;
      vs_.wifiPassInput.clear();
      vs_.wifiPassVisible = false;
      vs_.wifiForcePasswordEntry = false;
      svc_.network.clearError();
      bool focusPwd = false;
      if (!nextKey.empty()) {
        for (const auto &ap : svc_.network.state().wifiNetworks) {
          if (ap.ssid == nextKey && !ap.active && !ap.security.empty() &&
              !ap.saved) {
            focusPwd = true;
            break;
          }
        }
      }
      vs_.wifiPassFocused = focusPwd;
      SpringSpec rowSpec = motion::spatialDefault();
      for (const auto &ap : svc_.network.state().wifiNetworks) {
        vs_.dialogRowExpandAnim[ap.ssid].animateTo(
            ap.ssid == nextKey ? 1.0 : 0.0, rowSpec, nowF);
      }
      requestRedraw();
    }
    break;
  case SrHitKind::DialogWifiPassInput:
    if (isLeft) {
      vs_.wifiPassFocused = true;
      requestRedraw();
    }
    break;
  case SrHitKind::DialogWifiPassEye:
    if (isLeft) {
      vs_.wifiPassVisible = !vs_.wifiPassVisible;
      requestRedraw();
    }
    break;
  case SrHitKind::DialogWifiConnect:
    if (isLeft) {
      bool active = false;
      bool saved = false;
      std::string sec;
      for (const auto &ap : svc_.network.state().wifiNetworks) {
        if (ap.ssid == hit.strData) {
          active = ap.active;
          saved = ap.saved;
          sec = ap.security;
          break;
        }
      }
      if (active) {
        svc_.network.disconnectWifi(hit.strData);
      } else {
        bool needPwd =
            !sec.empty() && (!saved || vs_.wifiForcePasswordEntry);
        if (needPwd && vs_.wifiPassInput.text().empty()) {
          vs_.wifiPassFocused = true;
        } else {
          svc_.network.connectToWifi(hit.strData, vs_.wifiPassInput.text());
          vs_.wifiPassFocused = false;
        }
      }
      requestRedraw();
    }
    break;
  case SrHitKind::DialogWifiForget:
    if (isLeft) {
      svc_.network.forgetWifi(hit.strData);
      vs_.wifiPassInput.clear();
      vs_.wifiPassFocused = false;
      vs_.wifiForcePasswordEntry = false;
      requestRedraw();
    }
    break;
  case SrHitKind::DialogBtRow:
    if (isLeft) {
      std::string nextKey =
          (vs_.dialogExpandedKey == hit.strData) ? "" : hit.strData;
      vs_.dialogExpandedKey = nextKey;
      SpringSpec rowSpec = motion::spatialDefault();
      for (const auto &d : svc_.bluetooth.state().devices) {
        vs_.dialogRowExpandAnim[d.path].animateTo(
            d.path == nextKey ? 1.0 : 0.0, rowSpec, nowF);
      }
      requestRedraw();
    }
    break;
  case SrHitKind::DialogBtConnect:
    if (isLeft) {
      bool conn = false;
      bool paired = false;
      for (const auto &d : svc_.bluetooth.state().devices) {
        if (d.path == hit.strData) {
          conn = d.connected;
          paired = d.paired;
          break;
        }
      }
      if (conn)
        svc_.bluetooth.toggleConnect(hit.strData, false);
      else if (paired)
        svc_.bluetooth.toggleConnect(hit.strData, true);
      else
        svc_.bluetooth.pairAndConnect(hit.strData);
      requestRedraw();
    }
    break;
  case SrHitKind::DialogBtForget:
    if (isLeft) {
      svc_.bluetooth.forgetDevice(hit.strData);
      if (vs_.dialogExpandedKey == hit.strData)
        vs_.dialogExpandedKey.clear();
      requestRedraw();
    }
    break;
  case SrHitKind::DialogAudioDevice:
    if (isLeft) {
      bool isSink = (hit.index == 1);
      const auto &devs =
          isSink ? svc_.audio.state().sinks : svc_.audio.state().sources;
      if (!devs.empty()) {
        size_t nextIdx = 0;
        for (size_t i = 0; i < devs.size(); ++i) {
          if (devs[i].isDefault) {
            nextIdx = (i + 1) % devs.size();
            break;
          }
        }
        if (isSink)
          svc_.audio.setDefaultSink(devs[nextIdx].id);
        else
          svc_.audio.setDefaultSource(devs[nextIdx].id);
        requestRedraw();
      }
    }
    break;
  case SrHitKind::DialogAudioStreamMute:
    if (isLeft) {
      svc_.audio.toggleNodeMute(hit.index);
      requestRedraw();
    }
    break;
  case SrHitKind::DialogNlEnable:
    if (isLeft) {
      bool next = !svc_.brightness.state().tempActive;
      svc_.brightness.toggleTemperature(next,
                                        svc_.cfg.config().nightLightColorTemp);
      requestRedraw();
    }
    break;
  case SrHitKind::DialogNlAuto:
    if (isLeft) {
      svc_.cfg.setNightLight(!svc_.cfg.config().nightLightAutomatic,
                             svc_.cfg.config().nightLightColorTemp);
      requestRedraw();
    }
    break;
  case SrHitKind::DialogNlFlashShader:
    if (isLeft) {
      svc_.quickToggles.triggerMain("antiFlashbang", svc_);
      requestRedraw();
    }
    break;
  case SrHitKind::DialogNlFlashBright:
    if (isLeft) {
      svc_.cfg.setAntiFlashbang(!svc_.cfg.config().antiFlashbangEnable);
      requestRedraw();
    }
    break;
  case SrHitKind::DialogKdeModePhone:
    vs_.kdeControlPc = false;
    requestRedraw();
    break;
  case SrHitKind::DialogKdeModePc:
    vs_.kdeControlPc = true;
    requestRedraw();
    break;
  case SrHitKind::DialogKdePrev:
    if (vs_.kdeControlPc)
      svc_.mpris.previous();
    break;
  case SrHitKind::DialogKdePlayPause:
    if (vs_.kdeControlPc)
      svc_.mpris.togglePlaying();
    break;
  case SrHitKind::DialogKdeNext:
    if (vs_.kdeControlPc)
      svc_.mpris.next();
    break;
  case SrHitKind::DialogKdeRing:
    svc_.runner.spawnDetached({"kdeconnect-cli", "--ring"});
    break;
  case SrHitKind::DialogKdePing:
    svc_.runner.spawnDetached({"kdeconnect-cli", "--ping"});
    break;
  default:
    break;
  }
}

void SidebarRight::handleAxis(double, double dy) {
  double nowF = steadyNowMsF();
  auto hit = hitTestSidebarRight(vs_, pointerX_, pointerY_);
  if (vs_.editMode && hit.kind == SrHitKind::ToggleTile && hit.index >= 0) {
    editToggleScroll(hit, (dy > 0) ? 1 : -1);
    return;
  }
  double step = dy * 2.8;
  if (vs_.activeDialog != RightDialogKind::None &&
      vs_.dialogListRect.contains(pointerX_, pointerY_)) {
    double target = std::clamp(dialogScrollAnim_.target() + step, 0.0,
                               vs_.dialogMaxScroll);
    dialogScrollAnim_.animateTo(target, motion::pixelSmooth(), nowF);
    requestRedraw();
  } else if (vs_.notifListRect.contains(pointerX_, pointerY_)) {
    double target = std::clamp(notifScrollAnim_.target() + step, 0.0,
                               vs_.notifMaxScroll);
    notifScrollAnim_.animateTo(target, motion::pixelSmooth(), nowF);
    requestRedraw();
  } else if (vs_.bottomTab == 0 &&
             vs_.bottomCardRect.contains(pointerX_, pointerY_)) {
    vs_.calendarMonthShift += (dy > 0) ? 1 : -1;
    requestRedraw();
  } else if (vs_.bottomTab == 1 &&
             vs_.todoListRect.contains(pointerX_, pointerY_)) {
    double target = std::clamp(todoScrollAnim_.target() + step, 0.0,
                               vs_.todoMaxScroll);
    todoScrollAnim_.animateTo(target, motion::pixelSmooth(), nowF);
    requestRedraw();
  } else if (vs_.bottomTab == 2 && vs_.timerTab == 1 &&
             vs_.lapListRect.contains(pointerX_, pointerY_)) {
    double target =
        std::clamp(lapScrollAnim_.target() + step, 0.0, vs_.lapMaxScroll);
    lapScrollAnim_.animateTo(target, motion::pixelSmooth(), nowF);
    requestRedraw();
  }
}

void SidebarRight::handleKey(uint32_t keysym, uint32_t mods,
                             const std::string &utf8) {
  if (keysym == XKB_KEY_Escape) {
    if (vs_.editDragging || editDragCandidate_) {
      cancelEditDrag();
      requestRedraw();
    } else if (vs_.activeDialog != RightDialogKind::None)
      closeDialog();
    else if (vs_.showTodoAddDialog) {
      vs_.showTodoAddDialog = false;
      vs_.todoInput.clear();
      requestRedraw();
    } else {
      close();
    }
    return;
  }

  if (vs_.activeDialog == RightDialogKind::Wifi && vs_.wifiPassFocused &&
      !vs_.dialogExpandedKey.empty()) {
    if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
      svc_.network.connectToWifi(vs_.dialogExpandedKey,
                                 vs_.wifiPassInput.text());
      vs_.wifiPassFocused = false;
      requestRedraw();
      return;
    }
    if (vs_.wifiPassInput.handleKey(keysym, mods, utf8, false, steadyNowMs()))
      requestRedraw();
    return;
  }

  if (vs_.showTodoAddDialog) {
    if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
      if (!vs_.todoInput.text().empty()) {
        svc_.todo.addTask(vs_.todoInput.text());
        vs_.todoInput.clear();
        vs_.showTodoAddDialog = false;
        switchTodoTab(0);
        requestRedraw();
      }
      return;
    }
    if (vs_.todoInput.handleKey(keysym, mods, utf8, false, steadyNowMs()))
      requestRedraw();
    return;
  }

  if ((mods & ltk::wayland::kModCtrl) &&
      (keysym == XKB_KEY_Page_Down || keysym == XKB_KEY_Page_Up)) {
    int delta = (keysym == XKB_KEY_Page_Down) ? 1 : -1;
    switchBottomTab(vs_.bottomTab + delta);
    return;
  }

  if (vs_.bottomTab == 1 && (keysym == XKB_KEY_n || keysym == XKB_KEY_N)) {
    vs_.showTodoAddDialog = true;
    vs_.todoInput.clear();
    requestRedraw();
  } else if (vs_.bottomTab == 2) {
    if (keysym == XKB_KEY_space || keysym == XKB_KEY_s || keysym == XKB_KEY_S) {
      if (vs_.timerTab == 0)
        svc_.timers.togglePomodoro();
      else
        svc_.timers.toggleStopwatch();
      requestRedraw();
    } else if (keysym == XKB_KEY_r || keysym == XKB_KEY_R) {
      if (vs_.timerTab == 0)
        svc_.timers.resetPomodoro();
      else
        svc_.timers.stopwatchReset();
      requestRedraw();
    } else if (keysym == XKB_KEY_l || keysym == XKB_KEY_L) {
      svc_.timers.stopwatchRecordLap();
      requestRedraw();
    }
  }
}

} // namespace lbar::sr
