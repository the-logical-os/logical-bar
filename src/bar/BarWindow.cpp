#include "bar/BarWindow.hpp"
#include <logical-core/IpcServer.hpp>
#include <logical-core/ProcessRunner.hpp>
#include <logical-core/ThemeTransition.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <limits>
#include <linux/input-event-codes.h>
#include <unordered_set>
#include <wayland-client.h>

namespace lbar::bar {

namespace {
int64_t currentClockBucket(bool secondPrecision, bool useFixedTime) {
  if (useFixedTime)
    return 0;
  std::time_t t = std::time(nullptr);
  std::tm lt{};
  localtime_r(&t, &lt);
  int64_t minBucket =
      ((static_cast<int64_t>(lt.tm_year) * 400 + lt.tm_yday) * 1440) +
      lt.tm_hour * 60 + lt.tm_min;
  return secondPrecision ? (minBucket * 60 + lt.tm_sec) : minBucket;
}
} // namespace

BarWindow::BarWindow(ltk::wayland::AppLoop &wl, BarServices &svc,
                     BarPopups &popups, ltk::wayland::OutputInfo *output)
    : wl_(wl), svc_(svc), popups_(popups), output_(output),
      outputName_(output ? output->name : ""), surface_(wl),
      host_(wl, surface_, svc.cfg.theme()) {
  host_.setBuild([this](ltk::UiContext &ui) {
    ui.canvas(
        ltk::SizeSpec::Fill(), ltk::SizeSpec::Fill(),
        [this](ltk::Painter &p, ltk::Rect r) {
          render(p, static_cast<int>(std::round(r.w)),
                 static_cast<int>(std::round(r.h)));
        },
        "bar_canvas");
  });
  auto hostPaint = surface_.onPaint;
  surface_.onPaint = [this, hostPaint = std::move(hostPaint)](
                         const ltk::wayland::PixelBufferView &buf) {
    if (hostPaint)
      hostPaint(buf);
    if (hovered_)
      wl_.setCursor(desiredCursor_);
  };
  surface_.onConfigured = [this](int, int) {
    updateInputMask();
    wl_.addPersistentSurface(surface_.wlSurface());
    host_.requestRedraw();
  };
  surface_.onPointerEnter = [this](double x, double y) {
    hovered_ = true;
    handleMotion(x, y);
  };
  host_.onBeforePointerMotion = [this](double x, double y) {
    hovered_ = true;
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
}

BarWindow::~BarWindow() { destroy(); }

void BarWindow::create() {
  if (!output_ || !svc_.state.barOpen)
    return;
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  int winH = static_cast<int>(ap.sizes.barHeight + ap.rounding.screenRounding);
  ltk::wayland::LayerSurfaceConfig lcfg;
  lcfg.output = output_->output;
  baseLayer_ = ltk::wayland::Layer::Overlay;
  externalLayerElevated_ = svc_.state.externalHidden;
  lcfg.layer =
      svc_.state.externalHidden ? ltk::wayland::Layer::Overlay : baseLayer_;
  currentLayer_ = lcfg.layer;
  lcfg.anchor = ltk::wayland::Anchor::Left | ltk::wayland::Anchor::Right |
                (cfg.bottom ? ltk::wayland::Anchor::Bottom
                            : ltk::wayland::Anchor::Top);
  lcfg.width = 0;
  lcfg.height = winH;
  lcfg.ns = "quickshell:bar";
  lcfg.keyboard = ltk::wayland::KeyboardInteractivity::None;
  lcfg.exclusiveZone = ap.sizes.barActiveExclusiveZone(
      svc_.state.barOpen, cfg.cornerStyle, cfg.autoHideEnable,
      cfg.autoHidePushWindows, mustShow());
  if (cfg.deadPixelWorkaround) {
    lcfg.marginRight = -1;
    lcfg.marginBottom = cfg.bottom ? -1 : 0;
  }
  surface_.create(lcfg);
}

void BarWindow::destroy() {
  popups_.hideImmediateForParent(surface_.zwlrLayerSurface());
  surface_.destroy();
  externalLayerElevated_ = false;
  currentLayer_ = baseLayer_;
}

BarPopupAnchor BarWindow::makePopupAnchor(const Rect &widgetRect) const {
  const auto &cfg = svc_.cfg.config();
  int sw = (surface_.width() > 0) ? surface_.width()
                                  : (output_ ? output_->width : 1920);
  int sh = (surface_.height() > 0) ? surface_.height()
                                   : (output_ ? output_->height : 63);
  double x = std::clamp(widgetRect.x, 0.0, static_cast<double>(std::max(0, sw - 1)));
  double w = std::clamp(widgetRect.w, 1.0,
                        std::max(1.0, static_cast<double>(sw) - x));
  double by = (layout_.barBgRect.h > 0.0) ? layout_.barBgRect.y
                                          : layout_.barContentY;
  double bh = (layout_.barBgRect.h > 0.0) ? layout_.barBgRect.h
                                          : layout_.barContentH;
  double y = std::clamp(by, 0.0, static_cast<double>(std::max(0, sh - 1)));
  double h =
      std::clamp(bh, 1.0, std::max(1.0, static_cast<double>(sh) - y));
  return BarPopupAnchor{surface_.zwlrLayerSurface(), Rect{x, y, w, h},
                        cfg.bottom};
}

void BarWindow::applyConfig() {
  if (!svc_.state.barOpen) {
    destroy();
    return;
  }
  if (!surface_.isCreated()) {
    create();
    return;
  }
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  int winH = static_cast<int>(ap.sizes.barHeight + ap.rounding.screenRounding);
  ltk::wayland::Anchor anchor =
      ltk::wayland::Anchor::Left | ltk::wayland::Anchor::Right |
      (cfg.bottom ? ltk::wayland::Anchor::Bottom : ltk::wayland::Anchor::Top);
  surface_.setAnchor(anchor);
  surface_.setSize(0, winH);
  updateExclusiveZone();
  surface_.setMargins(0, cfg.deadPixelWorkaround ? -1 : 0,
                      (cfg.deadPixelWorkaround && cfg.bottom) ? -1 : 0, 0);
  surface_.commit();
  requestRedraw();
}

bool BarWindow::shouldHide() const {
  const auto &cfg = svc_.cfg.config();
  bool fs = svc_.hyprland.monitorHasFullscreen(outputName_);
  return cfg.autoHideEnable || (fs && cfg.hideWhenFullscreen);
}

bool BarWindow::mustShow() const {
  return hovered_ || trayDragging_ || svc_.state.superShowBar ||
         popups_.isInteractiveMenuOpen() || svc_.state.sidebarLeftOpen ||
         svc_.state.sidebarRightOpen || svc_.state.mediaControlsOpen ||
         svc_.state.overviewOpen || svc_.state.oskOpen;
}

bool BarWindow::isEffectivelyHidden() const {
  const auto &cfg = svc_.cfg.config();
  bool fs = svc_.hyprland.monitorHasFullscreen(outputName_);
  return computeHiddenState(svc_.state.externalHidden, cfg.autoHideEnable, fs,
                            cfg.hideWhenFullscreen, mustShow());
}

void BarWindow::updateExclusiveZone() {
  if (!surface_.isCreated())
    return;
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  int zone = ap.sizes.barActiveExclusiveZone(
      svc_.state.barOpen, cfg.cornerStyle, cfg.autoHideEnable,
      cfg.autoHidePushWindows, mustShow());
  surface_.setExclusiveZone(zone);
}

void BarWindow::syncExternalLayer(bool allowCommit) {
  if (!surface_.isCreated())
    return;
  zwlr_layer_surface_v1 *ls = surface_.zwlrLayerSurface();
  uint32_t ver =
      ls ? wl_proxy_get_version(reinterpret_cast<wl_proxy *>(ls)) : 0u;
  ltk::wayland::Layer desired = computeExternalLayer(
      baseLayer_, svc_.state.externalHidden, barSlide_.running(),
      externalLayerElevated_, ver);
  if (desired != currentLayer_ && ver >= 2) {
    surface_.setLayer(desired);
    currentLayer_ = desired;
    if (allowCommit)
      surface_.commit();
  }
}

void BarWindow::onExternalHiddenChanged(bool hidden, double nowMs) {
  if (hidden) {
    externalLayerElevated_ = true;
    syncExternalLayer(true);
  }
  tick(nowMs);
  updateInputMask(true);
  syncExternalLayer(true);
  requestRedraw();
}

void BarWindow::updateInputMask(bool allowCommit) {
  if (!surface_.isCreated())
    return;
  if (svc_.state.externalHidden) {
    if (surface_.clearInputRegion() && allowCommit && !surface_.isDirty())
      surface_.commit();
    return;
  }
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  double barH = ap.sizes.barHeight;
  double hoverFloor =
      (!svc_.state.externalHidden && shouldHide())
          ? static_cast<double>(cfg.autoHideHoverRegionWidth)
          : 0.0;
  double visibleH = std::max(hoverFloor, barH + barSlide_.value());
  int ih = std::max(1, static_cast<int>(std::ceil(visibleH)));
  int iy = cfg.bottom ? (surface_.height() - ih) : 0;
  if (surface_.setInputRect(0, iy, surface_.width(), ih) && allowCommit &&
      !surface_.isDirty()) {
    surface_.commit();
  }
}

void BarWindow::requestRedraw() {
  if (surface_.isCreated())
    host_.requestRedraw();
}

void BarWindow::cancelTrayDrag() {
  trayDragCandidate_ = false;
  trayDragging_ = false;
  trayDragItemId_.clear();
  trayDragService_.clear();
  trayDragOverOverflow_ = false;
  trayPreviewOrder_.clear();
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  wl_.setCursor(desiredCursor_);
}

void BarWindow::commitTrayOrder() {
  if (trayPreviewOrder_.empty())
    return;
  const auto &cfg = svc_.cfg.config();
  std::vector<std::string> fullOrder;
  for (const auto &id : trayPreviewOrder_) {
    if (std::find(fullOrder.begin(), fullOrder.end(), id) == fullOrder.end())
      fullOrder.push_back(id);
  }
  auto unpinned = svc_.tray.unpinnedItems(
      cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
      cfg.trayOrder);
  for (const auto *it : unpinned) {
    if (std::find(fullOrder.begin(), fullOrder.end(), it->id) == fullOrder.end())
      fullOrder.push_back(it->id);
  }
  for (const auto &id : cfg.trayOrder) {
    if (std::find(fullOrder.begin(), fullOrder.end(), id) == fullOrder.end())
      fullOrder.push_back(id);
  }
  svc_.cfg.setTrayOrder(fullOrder);
}

void BarWindow::moveTrayItemToOverflow(const std::string &itemId) {
  auto pins = svc_.cfg.config().trayPinnedItems;
  bool invert = svc_.cfg.config().trayInvertPinnedItems;
  auto it = std::find(pins.begin(), pins.end(), itemId);
  if (invert) {
    if (it == pins.end())
      pins.push_back(itemId);
  } else {
    if (it != pins.end())
      pins.erase(it);
  }
  svc_.cfg.setPinnedTrayItems(pins);
}

void BarWindow::tick(double nowMs) {
  if (!surface_.isCreated())
    return;
  uint64_t nowMsU = static_cast<uint64_t>(nowMs);
  bool dirty = false;
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  SpringSpec presSpec = motion::spatialDefault();

  int64_t clockBucket =
      currentClockBucket(cfg.timeSecondPrecision, svc_.state.useFixedTime);
  if (clockBucket != lastClockBucket_) {
    lastClockBucket_ = clockBucket;
    dirty = true;
  }

  // Super hold for workspace numbers
  if (svc_.state.superDown) {
    if (superHoldStartMs_ == 0)
      superHoldStartMs_ = nowMsU;
    if (!superNumberShown_ &&
        nowMsU >= superHoldStartMs_ +
                      static_cast<uint64_t>(std::max(0, cfg.wsShowNumberDelay))) {
      superNumberShown_ = true;
      superNumAnim_.animateTo(1.0, motion::spatialFast(), nowMs);
      dirty = true;
    }
    if (cfg.autoHideShowOnSuper && !svc_.state.superShowBar &&
        nowMsU >= superHoldStartMs_ +
                      static_cast<uint64_t>(
                          std::max(0, cfg.autoHideShowOnSuperDelay))) {
      svc_.state.superShowBar = true;
      dirty = true;
    }
  } else {
    superHoldStartMs_ = 0;
    if (superNumberShown_) {
      superNumberShown_ = false;
      superNumAnim_.animateTo(0.0, motion::spatialFast(), nowMs);
      dirty = true;
    }
    svc_.state.superShowBar = false;
  }

  // Slide hide/show
  bool hidden = isEffectivelyHidden();
  if (hidden != lastHidden_) {
    lastHidden_ = hidden;
    double target =
        hidden ? -(ap.sizes.barHeight +
                   (cfg.cornerStyle == 0 ? ap.rounding.screenRounding : 0.0))
               : 0.0;
    barSlide_.animateTo(target, motion::pixelSmooth(), nowMs);
    if (!svc_.state.externalHidden)
      updateExclusiveZone();
    surface_.commit();
    dirty = true;
  }

  // Toggle states
  if (svc_.state.sidebarLeftOpen != lastLeftOpen_) {
    lastLeftOpen_ = svc_.state.sidebarLeftOpen;
    leftBtnToggled_.animateTo(lastLeftOpen_ ? 1.0 : 0.0,
                              motion::effectsDefault(), nowMs);
    dirty = true;
  }
  if (svc_.state.sidebarRightOpen != lastRightOpen_) {
    lastRightOpen_ = svc_.state.sidebarRightOpen;
    rightBtnToggled_.animateTo(lastRightOpen_ ? 1.0 : 0.0,
                               motion::effectsDefault(), nowMs);
    dirty = true;
  }

  // Presence animations for right-side indicators
  const auto &trayOrd = (trayDragging_ && !trayPreviewOrder_.empty())
                            ? trayPreviewOrder_
                            : cfg.trayOrder;
  auto pinnedNow = svc_.tray.pinnedItems(
      cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
      trayOrd);
  auto unpinnedNow = svc_.tray.unpinnedItems(
      cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
      cfg.trayOrder);

  bool wantSink = svc_.audio.state().sinkMuted;
  bool wantSrc = svc_.audio.state().sourceMuted;
  bool wantNotif = svc_.notifications.silent() || svc_.notifications.unread() > 0;
  bool wantBadge = !svc_.notifications.silent() && svc_.notifications.unread() > 0;
  bool wantBt = svc_.bluetooth.state().available;
  bool wantRec = svc_.recording.state().active;
  bool wantOv = !unpinnedNow.empty() || trayDragging_;
  bool wantDot = !pinnedNow.empty() || wantOv;

  if (!presenceInit_) {
    presenceInit_ = true;
    sinkMutedPresence_.setImmediate(wantSink ? 1.0 : 0.0);
    sourceMutedPresence_.setImmediate(wantSrc ? 1.0 : 0.0);
    notifPresence_.setImmediate(wantNotif ? 1.0 : 0.0);
    notifBadgePresence_.setImmediate(wantBadge ? 1.0 : 0.0);
    bluetoothPresence_.setImmediate(wantBt ? 1.0 : 0.0);
    recordingPresence_.setImmediate(wantRec ? 1.0 : 0.0);
    trayOverflowPresence_.setImmediate(wantOv ? 1.0 : 0.0);
    trayDotPresence_.setImmediate(wantDot ? 1.0 : 0.0);
  } else {
    dirty |= motion::driveSpring(sinkMutedPresence_, wantSink ? 1.0 : 0.0,
                                 presSpec, nowMs);
    dirty |= motion::driveSpring(sourceMutedPresence_, wantSrc ? 1.0 : 0.0,
                                 presSpec, nowMs);
    dirty |= motion::driveSpring(notifPresence_, wantNotif ? 1.0 : 0.0,
                                 presSpec, nowMs);
    dirty |= motion::driveSpring(notifBadgePresence_, wantBadge ? 1.0 : 0.0,
                                 presSpec, nowMs);
    dirty |= motion::driveSpring(bluetoothPresence_, wantBt ? 1.0 : 0.0,
                                 presSpec, nowMs);
    dirty |= motion::driveSpring(recordingPresence_, wantRec ? 1.0 : 0.0,
                                 presSpec, nowMs);
    dirty |= motion::driveSpring(trayOverflowPresence_, wantOv ? 1.0 : 0.0,
                                 presSpec, nowMs);
    dirty |= motion::driveSpring(trayDotPresence_, wantDot ? 1.0 : 0.0,
                                 presSpec, nowMs);
  }

  // Keyboard layout switch vertical slide & width animation
  const auto &xkb = svc_.hyprland.xkb();
  bool hasLayout = (xkb.layoutCodes.size() > 1) ||
                   (xkb.layoutCodes.empty() && !xkb.currentLayoutCode.empty());
  std::string curCode =
      !xkb.currentLayoutCode.empty()
          ? xkb.currentLayoutCode
          : (xkb.layoutCodes.empty() ? "" : xkb.layoutCodes.front());
  if (!curCode.empty()) {
    if (lastLayoutCode_.empty()) {
      lastLayoutCode_ = curCode;
      layoutSwitchAnim_.setImmediate(1.0);
    } else if (curCode != lastLayoutCode_) {
      int oldIdx = -1, newIdx = -1;
      for (size_t i = 0; i < xkb.layoutCodes.size(); ++i) {
        if (xkb.layoutCodes[i] == lastLayoutCode_)
          oldIdx = static_cast<int>(i);
        if (xkb.layoutCodes[i] == curCode)
          newIdx = static_cast<int>(i);
      }
      layoutSwitchDir_ = (oldIdx >= 0 && newIdx >= 0 && newIdx < oldIdx) ? -1 : 1;
      prevLayoutAbbr_ = abbreviateLayoutCode(lastLayoutCode_);
      lastLayoutCode_ = curCode;
      layoutSwitchAnim_.setImmediate(0.0);
      layoutSwitchAnim_.animateTo(1.0, motion::spatialFast(), nowMs);
      dirty = true;
    }
    if (hasLayout) {
      std::string abbr = abbreviateLayoutCode(curCode);
      double fsz = (abbr.find('\n') != std::string::npos) ? ap.fontSize.smallie
                                                          : ap.fontSize.small;
      if (abbr != lastMeasuredLayoutAbbr_ ||
          ap.fontFamily.main != lastMeasuredLayoutFont_ ||
          std::abs(fsz - lastMeasuredLayoutSize_) > 0.01) {
        lastMeasuredLayoutAbbr_ = abbr;
        lastMeasuredLayoutFont_ = ap.fontFamily.main;
        lastMeasuredLayoutSize_ = fsz;
        double measuredW =
            ui::measureUiText(nullptr, abbr, ap.fontFamily.main, fsz, 450).x;
        lastMeasuredLayoutW_ = std::max(16.0, std::ceil(measuredW) + 2.0);
      }
      if (!layoutWidthInit_) {
        layoutWidthInit_ = true;
        layoutWidthAnim_.setImmediate(lastMeasuredLayoutW_);
      } else {
        dirty |= motion::driveSpring(layoutWidthAnim_, lastMeasuredLayoutW_,
                                     motion::pixelSpatialDefault(), nowMs);
      }
    }
  }
  dirty |= layoutSwitchAnim_.update(nowMs);

  // Per-item tray presence & horizontal reorder glide
  std::unordered_set<std::string> aliveServices;
  for (size_t i = 0; i < pinnedNow.size(); ++i) {
    const auto *it = pinnedNow[i];
    aliveServices.insert(it->service);
    auto found = trayItemAnims_.find(it->service);
    if (found == trayItemAnims_.end()) {
      TrayItemAnim anim;
      anim.lastSnapshot = *it;
      anim.lastSnapshot.pixmap = {};
      anim.presence.setImmediate(trayAnimsInit_ ? 0.0 : 1.0);
      anim.presence.animateTo(1.0, presSpec, nowMs);
      if (i < layout_.trayItemRects.size() &&
          i < layout_.pinnedTray.size() &&
          layout_.pinnedTray[i].service == it->service) {
        anim.x.setImmediate(layout_.trayItemRects[i].x);
        anim.lastY = layout_.trayItemRects[i].y;
        anim.xInit = true;
      }
      trayItemAnims_.emplace(it->service, std::move(anim));
      if (trayAnimsInit_)
        dirty = true;
    } else {
      found->second.lastSnapshot = *it;
      found->second.lastSnapshot.pixmap = {};
      dirty |= motion::driveSpring(found->second.presence, 1.0, presSpec, nowMs);
    }
  }
  if (!pinnedNow.empty())
    trayAnimsInit_ = true;

  // Move removed pinned items into disappearingTray_ ghosts
  for (auto it = trayItemAnims_.begin(); it != trayItemAnims_.end();) {
    if (aliveServices.count(it->first) == 0) {
      if (it->second.xInit && it->second.presence.value() > 0.05) {
        DisappearingTrayItem g;
        g.item = it->second.lastSnapshot;
        g.item.pixmap = {};
        g.x = it->second.x.value();
        g.y = it->second.lastY;
        g.presence.setImmediate(it->second.presence.value());
        g.presence.animateTo(0.0, presSpec, nowMs);
        disappearingTray_.push_back(std::move(g));
        dirty = true;
      }
      it = trayItemAnims_.erase(it);
    } else {
      ++it;
    }
  }
  // Sync target X for visible pinned items from last layout
  for (size_t i = 0; i < layout_.pinnedTray.size() && i < layout_.trayItemRects.size();
       ++i) {
    auto found = trayItemAnims_.find(layout_.pinnedTray[i].service);
    if (found == trayItemAnims_.end())
      continue;
    double tx = layout_.trayItemRects[i].x;
    found->second.lastY = layout_.trayItemRects[i].y;
    if (!found->second.xInit) {
      found->second.xInit = true;
      found->second.x.setImmediate(tx);
    } else {
      dirty |= motion::driveSpring(found->second.x, tx,
                                   motion::pixelSpatialFast(), nowMs);
    }
  }
  for (auto it = disappearingTray_.begin(); it != disappearingTray_.end();) {
    dirty |= it->presence.update(nowMs);
    if (!it->presence.running() && it->presence.value() <= 0.02) {
      it = disappearingTray_.erase(it);
      dirty = true;
    } else {
      ++it;
    }
  }

  // Workspace active indicator trailing animation
  int activeWs = svc_.hyprland.activeWorkspaceForMonitor(outputName_);
  int wsShown = std::max(1, cfg.wsShown);
  int wsGroup = (std::max(1, activeWs) - 1) / wsShown;
  int wsSlot = (std::max(1, activeWs) - 1) % wsShown;
  if (lastActiveWsIdx_ < 0) {
    lastActiveWsIdx_ = wsSlot;
    wsIdx1_.setImmediate(wsSlot);
    wsIdx2_.setImmediate(wsSlot);
  } else if (wsSlot != lastActiveWsIdx_) {
    lastActiveWsIdx_ = wsSlot;
    wsIdx1_.animateTo(wsSlot, motion::spatialFast(), nowMs);
    wsIdx2_.animateTo(wsSlot, motion::spatialDefault(), nowMs);
    dirty = true;
  }

  // Per-slot workspace app icon appear / disappear / swap animations
  if (static_cast<int>(wsIconAnims_.size()) != wsShown)
    wsIconAnims_.resize(static_cast<size_t>(wsShown));
  for (int i = 0; i < wsShown; ++i) {
    int wsId = wsGroup * wsShown + i + 1;
    const auto *big = svc_.hyprland.biggestWindowForWorkspace(wsId);
    std::string icoName;
    if (big && !big->className.empty()) {
      icoName = svc_.desktop.guessIcon(
          big->className,
          [&](const std::string &n) { return svc_.icons.iconExists(n); });
    }
    auto &wa = wsIconAnims_[i];
    if (!wa.initialized) {
      wa.initialized = true;
      wa.iconName = icoName;
      wa.prevIconName = icoName;
      wa.presence.setImmediate(icoName.empty() ? 0.0 : 1.0);
      wa.swapAnim.setImmediate(1.0);
    } else if (icoName != wa.iconName) {
      if (icoName.empty()) {
        wa.prevIconName = wa.iconName;
        wa.iconName.clear();
        wa.presence.animateTo(0.0, presSpec, nowMs);
      } else if (wa.iconName.empty()) {
        wa.prevIconName = icoName;
        wa.iconName = icoName;
        wa.presence.animateTo(1.0, presSpec, nowMs);
        wa.swapAnim.setImmediate(1.0);
      } else {
        wa.prevIconName = wa.iconName;
        wa.iconName = icoName;
        wa.presence.animateTo(1.0, presSpec, nowMs);
        wa.swapAnim.setImmediate(0.0);
        wa.swapAnim.animateTo(1.0, motion::spatialFast(), nowMs);
      }
      dirty = true;
    }
    dirty |= wa.presence.update(nowMs);
    dirty |= wa.swapAnim.update(nowMs);
  }

  // Recording pulse
  if (svc_.recording.state().active && !svc_.recording.state().paused) {
    recPulsePhase_ = std::fmod(nowMs, 1400.0) / 1400.0;
    dirty = true;
  }

  // Special workspace blur + expressive pill entrance/exit springs
  std::string curSpecial = svc_.hyprland.specialWorkspaceName(outputName_);
  bool specialChanged = false;
  if (!curSpecial.empty() && curSpecial != lastSpecialWsName_) {
    lastSpecialWsName_ = curSpecial;
    specialChanged = true;
  }
  double spTarget = curSpecial.empty() ? 0.0 : 1.0;
  if (!specialBlurInit_) {
    specialBlurInit_ = true;
    specialBlurAnim_.setImmediate(spTarget);
    specialPillAnim_.setImmediate(spTarget);
    specialPillAlpha_.setImmediate(spTarget);
  } else {
    if (specialChanged)
      dirty = true;
    dirty |= motion::driveSpring(specialBlurAnim_, spTarget,
                                 SpringSpec{320.0, 1.00, 0.001, 0.005}, nowMs);
    dirty |= motion::driveSpring(specialPillAnim_, spTarget,
                                 motion::spatialDefault(), nowMs);
    dirty |= motion::driveSpring(specialPillAlpha_, spTarget,
                                 SpringSpec{450.0, 1.00, 0.001, 0.005}, nowMs);
  }
  if (curSpecial.empty() && !specialBlurAnim_.running() &&
      !specialPillAnim_.running() && !specialPillAlpha_.running() &&
      specialBlurAnim_.value() <= 0.005 &&
      specialPillAlpha_.value() <= 0.005) {
    lastSpecialWsName_.clear();
  }

  dirty |= leftAreaHover_.update(nowMs);
  dirty |= rightAreaHover_.update(nowMs);
  dirty |= leftBtnHover_.update(nowMs);
  dirty |= rightBtnHover_.update(nowMs);
  dirty |= leftBtnToggled_.update(nowMs);
  dirty |= rightBtnToggled_.update(nowMs);
  dirty |= wsIdx1_.update(nowMs);
  dirty |= wsIdx2_.update(nowMs);
  dirty |= barSlide_.update(nowMs);
  dirty |= superNumAnim_.update(nowMs);
  dirty |= motion::driveSpring(
      trayChevronRot_,
      (popups_.kind() == PopupKind::TrayOverflow && popups_.isOpen())
          ? 3.14159265359
          : 0.0,
      motion::spatialFast(), nowMs);
  dirty |= utilAnims_.tick(nowMs);
  dirty |= itemAnims_.tick(nowMs);

  // Delayed tray tooltip
  if (hovered_ && !trayDragging_ && hoverKind_ == BarHitKind::TrayItem &&
      !tooltipShownForHover_ && hoverSinceMs_ > 0 &&
      static_cast<uint64_t>(nowMs) >= hoverSinceMs_ + 350 &&
      !popups_.isInteractiveMenuOpen()) {
    if (hoverIndex_ >= 0 &&
        static_cast<size_t>(hoverIndex_) < layout_.pinnedTray.size()) {
      const auto &item = layout_.pinnedTray[hoverIndex_];
      std::string tt =
          SysTrayService::tooltipFor(item, cfg.trayShowItemId);
      if (!tt.empty()) {
        const auto &r = layout_.trayItemRects[hoverIndex_];
        popups_.showHoverPopup(PopupKind::Tooltip, makePopupAnchor(r), tt);
        tooltipShownForHover_ = true;
      }
    }
  }

  if (barSlide_.running())
    updateInputMask(!dirty);
  syncExternalLayer(!dirty);
  if (dirty)
    surface_.requestFrame();
}

uint64_t BarWindow::nextWakeupMs(uint64_t nowMs) const {
  if (!surface_.isCreated())
    return std::numeric_limits<uint64_t>::max();
  bool anim = leftAreaHover_.running() || rightAreaHover_.running() ||
              leftBtnHover_.running() || rightBtnHover_.running() ||
              leftBtnToggled_.running() || rightBtnToggled_.running() ||
              wsIdx1_.running() || wsIdx2_.running() || barSlide_.running() ||
              superNumAnim_.running() || specialBlurAnim_.running() ||
              specialPillAnim_.running() || specialPillAlpha_.running() ||
              trayChevronRot_.running() ||
              sinkMutedPresence_.running() || sourceMutedPresence_.running() ||
              notifPresence_.running() || notifBadgePresence_.running() ||
              bluetoothPresence_.running() || recordingPresence_.running() ||
              trayOverflowPresence_.running() || trayDotPresence_.running() ||
              layoutSwitchAnim_.running() || layoutWidthAnim_.running() ||
              !disappearingTray_.empty() || utilAnims_.running() ||
              itemAnims_.running() ||
              (svc_.recording.state().active && !svc_.recording.state().paused);
  if (!anim) {
    for (const auto &[k, ta] : trayItemAnims_) {
      if (ta.presence.running() || ta.x.running()) {
        anim = true;
        break;
      }
    }
  }
  if (!anim) {
    for (const auto &wa : wsIconAnims_) {
      if (wa.presence.running() || wa.swapAnim.running()) {
        anim = true;
        break;
      }
    }
  }
  if (anim)
    return (surface_.isFramePending() || !surface_.isConfigured())
               ? std::numeric_limits<uint64_t>::max()
               : 0;
  uint64_t next = std::numeric_limits<uint64_t>::max();
  if (hovered_ && !trayDragging_ && hoverKind_ == BarHitKind::TrayItem &&
      !tooltipShownForHover_) {
    uint64_t at = hoverSinceMs_ + 350;
    next = std::min<uint64_t>(next, (at <= nowMs) ? 0 : (at - nowMs));
  }
  if (svc_.state.superDown && !superNumberShown_) {
    uint64_t at = superHoldStartMs_ +
                  static_cast<uint64_t>(
                      std::max(0, svc_.cfg.config().wsShowNumberDelay));
    next = std::min<uint64_t>(next, (at <= nowMs) ? 0 : (at - nowMs));
  }
  if (svc_.state.superDown && svc_.cfg.config().autoHideShowOnSuper &&
      !svc_.state.superShowBar) {
    uint64_t at = superHoldStartMs_ +
                  static_cast<uint64_t>(
                      std::max(0, svc_.cfg.config().autoHideShowOnSuperDelay));
    next = std::min<uint64_t>(next, (at <= nowMs) ? 0 : (at - nowMs));
  }
  if (!svc_.state.useFixedTime) {
    using namespace std::chrono;
    uint64_t epochMs = static_cast<uint64_t>(
        duration_cast<milliseconds>(system_clock::now().time_since_epoch())
            .count());
    uint64_t period = svc_.cfg.config().timeSecondPrecision ? 1000ULL : 60000ULL;
    uint64_t rem = period - (epochMs % period) + 2ULL;
    next = std::min(next, std::max<uint64_t>(5ULL, rem));
  }
  return next;
}

void BarWindow::render(ltk::Painter &p, int w, int h) {
  const auto &cfg = svc_.cfg.config();
  BarAnimSnapshot anim;
  anim.barSlideOffset = barSlide_.value();
  anim.leftAreaHover = std::clamp(leftAreaHover_.value(), 0.0, 1.0);
  anim.rightAreaHover = std::clamp(rightAreaHover_.value(), 0.0, 1.0);
  anim.leftBtnHover = std::clamp(leftBtnHover_.value(), 0.0, 1.0);
  anim.rightBtnHover = std::clamp(rightBtnHover_.value(), 0.0, 1.0);
  anim.leftBtnToggled = std::clamp(leftBtnToggled_.value(), 0.0, 1.0);
  anim.rightBtnToggled = std::clamp(rightBtnToggled_.value(), 0.0, 1.0);
  anim.wsIdx1 = wsIdx1_.value();
  anim.wsIdx2 = wsIdx2_.value();
  anim.wsHoverIndex = (hoverKind_ == BarHitKind::Workspaces) ? hoverIndex_ : -1;
  anim.wsPressed = wsPressed_;
  anim.superNumberFrac = std::clamp(superNumAnim_.value(), 0.0, 1.0);
  anim.specialBlurFrac = std::clamp(specialBlurAnim_.value(), 0.0, 1.0);
  anim.specialPillFrac = specialPillAnim_.value();
  anim.specialPillAlpha = std::clamp(specialPillAlpha_.value(), 0.0, 1.0);
  anim.specialWsNameOverride = lastSpecialWsName_;
  anim.recPulseAlpha =
      0.65 + 0.35 * std::cos(recPulsePhase_ * 2.0 * 3.14159265359);
  anim.trayOverflowOpen = (popups_.kind() == PopupKind::TrayOverflow);
  anim.trayChevronRot = trayChevronRot_.value();
  anim.recordingMenuOpen = (popups_.kind() == PopupKind::Recording);
  anim.trayOverflowHover = itemAnims_.hover(1);
  anim.recordingHover = itemAnims_.hover(2);
  anim.weatherHover = itemAnims_.hover(3);
  anim.clockHover = itemAnims_.hover(4);
  anim.resourcesHover = itemAnims_.hover(5);
  anim.mediaHover = itemAnims_.hover(6);

  if (presenceInit_) {
    anim.sinkMutedPresence = std::max(0.0, sinkMutedPresence_.value());
    anim.sourceMutedPresence = std::max(0.0, sourceMutedPresence_.value());
    anim.notifPresence = std::max(0.0, notifPresence_.value());
    anim.notifBadgePresence = std::max(0.0, notifBadgePresence_.value());
    anim.bluetoothPresence = std::max(0.0, bluetoothPresence_.value());
    anim.recordingPresence = std::max(0.0, recordingPresence_.value());
    anim.trayOverflowPresence = std::max(0.0, trayOverflowPresence_.value());
    anim.trayDotPresence = std::clamp(trayDotPresence_.value(), 0.0, 1.0);
  }

  anim.prevLayoutAbbr = prevLayoutAbbr_;
  anim.layoutSwitchFrac = layoutSwitchAnim_.value();
  anim.layoutSwitchDir = layoutSwitchDir_;
  anim.layoutAnimatedW = layoutWidthInit_ ? layoutWidthAnim_.value() : -1.0;

  anim.trayDragging = trayDragging_;
  anim.trayDragItemId = trayDragItemId_;
  anim.trayDragService = trayDragService_;
  anim.trayDragX = trayDragX_;
  anim.trayDragY = trayDragY_;
  anim.trayDragOverOverflow = trayDragOverOverflow_;
  if (trayDragging_ && !trayPreviewOrder_.empty())
    anim.trayOrderOverride = trayPreviewOrder_;

  const auto &trayOrd =
      anim.trayOrderOverride.empty() ? cfg.trayOrder : anim.trayOrderOverride;
  auto pinned = svc_.tray.pinnedItems(
      cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
      trayOrd);
  anim.trayPresence.reserve(pinned.size());
  anim.trayAnimX.reserve(pinned.size());
  for (const auto *it : pinned) {
    auto found = trayItemAnims_.find(it->service);
    if (found != trayItemAnims_.end()) {
      double p = std::clamp(found->second.presence.value(), 0.0, 1.0);
      double ax = found->second.xInit ? found->second.x.value() : -1e9;
      anim.trayPresence.push_back(p);
      anim.trayAnimX.push_back(ax);
      anim.trayPresenceByService[it->service] = p;
      anim.trayAnimXByService[it->service] = ax;
    } else {
      anim.trayPresence.push_back(1.0);
      anim.trayAnimX.push_back(-1e9);
      anim.trayPresenceByService[it->service] = 1.0;
      anim.trayAnimXByService[it->service] = -1e9;
    }
  }
  for (const auto &g : disappearingTray_) {
    anim.disappearingTray.push_back(
        {g.item, g.x, g.y, std::clamp(g.presence.value(), 0.0, 1.0)});
  }

  anim.wsIconAnims.reserve(wsIconAnims_.size());
  for (const auto &wa : wsIconAnims_) {
    anim.wsIconAnims.push_back({wa.iconName, wa.prevIconName,
                                std::clamp(wa.presence.value(), 0.0, 1.0),
                                std::clamp(wa.swapAnim.value(), 0.0, 1.0)});
  }

  anim.trayHovers.resize(layout_.pinnedTray.size(), 0.0);
  for (size_t i = 0; i < layout_.pinnedTray.size(); ++i) {
    anim.trayHovers[i] = itemAnims_.hover(200 + static_cast<int>(i));
  }
  anim.utilHovers.resize(layout_.utilButtons.size(), 0.0);
  for (size_t i = 0; i < layout_.utilButtons.size(); ++i) {
    anim.utilHovers[i] = utilAnims_.hover(100 + static_cast<int>(i));
  }

  renderBar(p, svc_, outputName_, w, h, anim, &layout_);
}

void BarWindow::handleMotion(double x, double y) {
  uint64_t now = steadyNowMs();

  if (trayDragCandidate_ || trayDragging_) {
    trayDragX_ = x;
    trayDragY_ = y;
    double dist = std::hypot(x - trayDragStartX_, y - trayDragStartY_);
    const auto &cfg = svc_.cfg.config();
    if (!trayDragging_ && dist >= 6.0) {
      trayDragging_ = true;
      tooltipShownForHover_ = true;
      if (!popups_.isInteractiveMenuOpen())
        popups_.hideAll();
      desiredCursor_ = ltk::wayland::CursorKind::Grabbing;
      wl_.setCursor(desiredCursor_);
      auto pinned = svc_.tray.pinnedItems(
          cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
          cfg.trayOrder);
      trayPreviewOrder_.clear();
      for (const auto *it : pinned)
        trayPreviewOrder_.push_back(it->id);
      surface_.requestFrame();
    }
    if (trayDragging_) {
      Rect ovHit = layout_.trayOverflowRect;
      ovHit.x -= 8.0;
      ovHit.w += 16.0;
      ovHit.y -= 6.0;
      ovHit.h += 12.0;
      bool overOv = (layout_.trayOverflowRect.w > 0.0 && ovHit.contains(x, y));
      bool draggedOffBar =
          (!cfg.bottom && y > layout_.barContentY + layout_.barContentH + 8.0) ||
          (cfg.bottom && y < layout_.barContentY - 8.0);
      trayDragOverOverflow_ = overOv || draggedOffBar;

      if (!trayDragOverOverflow_ && !trayPreviewOrder_.empty() &&
          !layout_.trayItemRects.empty()) {
        int pinnedIdx = -1;
        double bestDist = 1e9;
        for (size_t i = 0; i < layout_.trayItemRects.size(); ++i) {
          double cx =
              layout_.trayItemRects[i].x + layout_.trayItemRects[i].w * 0.5;
          double d = std::abs(x - cx);
          if (d < bestDist) {
            bestDist = d;
            pinnedIdx = static_cast<int>(i);
          }
        }
        auto curIt = std::find(trayPreviewOrder_.begin(),
                               trayPreviewOrder_.end(), trayDragItemId_);
        if (pinnedIdx >= 0 &&
            static_cast<size_t>(pinnedIdx) < layout_.pinnedTray.size() &&
            curIt != trayPreviewOrder_.end()) {
          auto targetIt = std::find(trayPreviewOrder_.begin(),
                                    trayPreviewOrder_.end(),
                                    layout_.pinnedTray[pinnedIdx].id);
          if (targetIt != trayPreviewOrder_.end()) {
            int curIdx = static_cast<int>(curIt - trayPreviewOrder_.begin());
            int targetIdx =
                static_cast<int>(targetIt - trayPreviewOrder_.begin());
            if (curIdx != targetIdx) {
              std::string moved = *curIt;
              trayPreviewOrder_.erase(curIt);
              trayPreviewOrder_.insert(trayPreviewOrder_.begin() + targetIdx,
                                       std::move(moved));
            }
          }
        }
      }
      surface_.requestFrame();
      return;
    }
  }

  BarHitResult hit = hitTestBar(layout_, x, y);
  bool changed = (hit.kind != hoverKind_ || hit.index != hoverIndex_);

  bool inLeft = (hit.kind == BarHitKind::LeftSidebarBtn ||
                 hit.kind == BarHitKind::LeftArea ||
                 hit.kind == BarHitKind::ActiveWindow);
  bool inRight = (hit.kind == BarHitKind::RightSidebarBtn ||
                  hit.kind == BarHitKind::RightArea);
  leftAreaHover_.animateTo(inLeft ? 1.0 : 0.0, motion::effectsFast(), now);
  rightAreaHover_.animateTo(inRight ? 1.0 : 0.0, motion::effectsFast(), now);
  leftBtnHover_.animateTo(hit.kind == BarHitKind::LeftSidebarBtn ? 1.0 : 0.0,
                          motion::effectsFast(), now);
  rightBtnHover_.animateTo(hit.kind == BarHitKind::RightSidebarBtn ? 1.0 : 0.0,
                           motion::effectsFast(), now);

  int utilId = 0;
  for (size_t i = 0; i < layout_.utilButtons.size(); ++i) {
    if (layout_.utilButtons[i].first == hit.kind) {
      utilId = 100 + static_cast<int>(i);
      break;
    }
  }
  utilAnims_.setHovered(utilId, now);

  int itemId = 0;
  if (hit.kind == BarHitKind::TrayOverflow)
    itemId = 1;
  else if (hit.kind == BarHitKind::Recording)
    itemId = 2;
  else if (hit.kind == BarHitKind::Weather)
    itemId = 3;
  else if (hit.kind == BarHitKind::Clock)
    itemId = 4;
  else if (hit.kind == BarHitKind::Resources)
    itemId = 5;
  else if (hit.kind == BarHitKind::Media)
    itemId = 6;
  else if (hit.kind == BarHitKind::TrayItem && hit.index >= 0)
    itemId = 200 + hit.index;
  itemAnims_.setHovered(itemId, now);

  bool pointerCursor =
      (hit.kind == BarHitKind::LeftSidebarBtn ||
       hit.kind == BarHitKind::RightSidebarBtn ||
       hit.kind == BarHitKind::Workspaces || hit.kind == BarHitKind::Media ||
       hit.kind == BarHitKind::Recording ||
       hit.kind == BarHitKind::TrayOverflow ||
       hit.kind == BarHitKind::TrayItem || utilId != 0);
  desiredCursor_ = pointerCursor ? ltk::wayland::CursorKind::Pointer
                                 : ltk::wayland::CursorKind::Default;
  wl_.setCursor(desiredCursor_);

  if (changed) {
    hoverKind_ = hit.kind;
    hoverIndex_ = hit.index;
    hoverSinceMs_ = now;
    tooltipShownForHover_ = false;
    surface_.requestFrame();

    const auto &cfg = svc_.cfg.config();
    if (!cfg.tooltipsClickToShow && !popups_.isInteractiveMenuOpen()) {
      if (hit.kind == BarHitKind::Resources) {
        popups_.showHoverPopup(PopupKind::Resources, makePopupAnchor(hit.rect));
      } else if (hit.kind == BarHitKind::Clock) {
        popups_.showHoverPopup(PopupKind::Clock, makePopupAnchor(hit.rect));
      } else if (hit.kind == BarHitKind::Battery) {
        popups_.showHoverPopup(PopupKind::Battery, makePopupAnchor(hit.rect));
      } else if (hit.kind == BarHitKind::Weather) {
        popups_.showHoverPopup(PopupKind::Weather, makePopupAnchor(hit.rect));
      } else if (hit.kind != BarHitKind::TrayItem) {
        popups_.hideAll();
      }
    }
  }
}

void BarWindow::handleLeave() {
  if (trayDragging_)
    return;
  uint64_t now = steadyNowMs();
  hovered_ = false;
  hoverKind_ = BarHitKind::None;
  hoverIndex_ = -1;
  wsPressed_ = false;
  tooltipShownForHover_ = false;
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  wl_.setCursor(desiredCursor_);
  leftAreaHover_.animateTo(0.0, motion::effectsFast(), now);
  rightAreaHover_.animateTo(0.0, motion::effectsFast(), now);
  leftBtnHover_.animateTo(0.0, motion::effectsFast(), now);
  rightBtnHover_.animateTo(0.0, motion::effectsFast(), now);
  utilAnims_.onPointerLeave(now);
  itemAnims_.onPointerLeave(now);
  if (!popups_.isInteractiveMenuOpen())
    popups_.hideAll();
  surface_.requestFrame();
}

void BarWindow::handleButton(uint32_t button, bool pressed, double x,
                             double y) {
  if (!pressed && button == BTN_LEFT &&
      (trayDragging_ || trayDragCandidate_)) {
    if (trayDragging_) {
      std::string draggedId = trayDragItemId_;
      bool toOverflow = trayDragOverOverflow_;
      if (toOverflow) {
        moveTrayItemToOverflow(draggedId);
      } else {
        commitTrayOrder();
      }
      cancelTrayDrag();
      surface_.requestFrame();
      return;
    } else {
      std::string svcKey = trayDragService_;
      cancelTrayDrag();
      for (size_t i = 0; i < layout_.pinnedTray.size(); ++i) {
        const auto &item = layout_.pinnedTray[i];
        if (item.service == svcKey) {
          if (item.itemIsMenu) {
            const auto &r = layout_.trayItemRects[i];
            popups_.showTrayMenu(item, makePopupAnchor(r));
          } else {
            svc_.tray.activateItem(item, static_cast<int>(x),
                                   static_cast<int>(y));
          }
          break;
        }
      }
      surface_.requestFrame();
      return;
    }
  }

  BarHitResult hit = hitTestBar(layout_, x, y);
  if (hit.kind == BarHitKind::Workspaces) {
    wsPressed_ = pressed;
    surface_.requestFrame();
  }
  if (!pressed)
    return;

  switch (hit.kind) {
  case BarHitKind::LeftSidebarBtn:
  case BarHitKind::LeftArea:
  case BarHitKind::ActiveWindow:
    if (button == BTN_LEFT && onToggleSidebarLeft)
      onToggleSidebarLeft();
    break;
  case BarHitKind::RightSidebarBtn:
  case BarHitKind::RightArea:
    if (button == BTN_LEFT && onToggleSidebarRight)
      onToggleSidebarRight();
    break;
  case BarHitKind::Workspaces: {
    int wsId = layout_.wsGroup * layout_.wsShown + hit.index + 1;
    if (button == BTN_LEFT)
      svc_.hyprland.switchWorkspace(wsId);
    else if (button == BTN_RIGHT)
      svc_.state.overviewOpen = !svc_.state.overviewOpen;
    else if (button == BTN_SIDE)
      svc_.hyprland.toggleSpecialWorkspace("special");
    break;
  }
  case BarHitKind::Media:
    if (button == BTN_MIDDLE)
      svc_.mpris.togglePlaying();
    else if (button == BTN_SIDE)
      svc_.mpris.previous();
    else if (button == BTN_EXTRA || button == BTN_RIGHT)
      svc_.mpris.next();
    else if (button == BTN_LEFT) {
      if (onToggleMediaControls)
        onToggleMediaControls(hit.rect.x + hit.rect.w * 0.5);
      else
        svc_.state.mediaControlsOpen = !svc_.state.mediaControlsOpen;
    }
    break;
  case BarHitKind::Weather:
    if (button == BTN_RIGHT)
      svc_.weather.refresh();
    break;
  case BarHitKind::Recording:
    if (button == BTN_LEFT) {
      popups_.showRecordingPopup(makePopupAnchor(hit.rect));
    }
    break;
  case BarHitKind::TrayOverflow:
    if (button == BTN_LEFT) {
      popups_.showTrayOverflow(makePopupAnchor(hit.rect));
    }
    break;
  case BarHitKind::TrayItem:
    if (hit.index >= 0 &&
        static_cast<size_t>(hit.index) < layout_.pinnedTray.size()) {
      const auto &item = layout_.pinnedTray[hit.index];
      if (button == BTN_LEFT) {
        trayDragCandidate_ = true;
        trayDragging_ = false;
        trayDragItemId_ = item.id;
        trayDragService_ = item.service;
        trayDragStartX_ = x;
        trayDragStartY_ = y;
        trayDragX_ = x;
        trayDragY_ = y;
      } else if (button == BTN_MIDDLE) {
        svc_.tray.secondaryActivateItem(item, static_cast<int>(x),
                                        static_cast<int>(y));
      } else if (button == BTN_RIGHT) {
        popups_.showTrayMenu(item, makePopupAnchor(hit.rect));
      }
    }
    break;
  case BarHitKind::UtilScreenSnip:
    if (button == BTN_LEFT) {
      lcore::ProcessRunner::spawnDetached({"qs", "-c", "logical-snip", "ipc", "call",
                                    "region", "screenshot"});
    }
    break;
  case BarHitKind::UtilColorPicker:
    if (button == BTN_LEFT)
      lcore::ProcessRunner::spawnDetached({"hyprpicker", "-a"});
    break;
  case BarHitKind::UtilKeyboard:
    if (button == BTN_LEFT)
      svc_.state.oskOpen = !svc_.state.oskOpen;
    break;
  case BarHitKind::UtilMic:
    if (button == BTN_LEFT)
      svc_.audio.toggleSourceMute();
    break;
  case BarHitKind::UtilDarkMode:
    if (button == BTN_LEFT) {
      bool nextDark = !svc_.cfg.appearance().m3.darkmode;
      std::string mode = nextDark ? "dark" : "light";
      lcore::CursorOrigin origin;
      lcore::queryHyprlandCursorOrigin(origin);
      std::string cmd = origin.valid
                            ? ("mode " + mode + " " +
                               lcore::serializeCursorOrigin(origin))
                            : ("mode " + mode);
      std::string reply;
      if (!lcore::IpcServer::sendCommand("logical-wallpaper", cmd, &reply, 150) ||
          reply.rfind("ok", 0) != 0) {
        if (!lcore::ProcessRunner::spawnDetached(
                {"logical-wallpaper", "--mode", mode})) {
          svc_.cfg.mutableAppearance().applyBaselineScheme(nextDark);
          svc_.cfg.recomputeAppearance();
          if (svc_.cfg.onThemeChanged)
            svc_.cfg.onThemeChanged();
        }
      }
      surface_.requestFrame();
    }
    break;
  case BarHitKind::UtilPowerProfile:
    if (button == BTN_LEFT) {
      std::string p = svc_.state.cyclePowerProfile();
      lcore::ProcessRunner::spawnDetached({"powerprofilesctl", "set", p});
      surface_.requestFrame();
    }
    break;
  default:
    break;
  }
}

void BarWindow::handleAxis(double, double dy) {
  if (std::abs(dy) < 0.01)
    return;
  if (hoverKind_ == BarHitKind::Workspaces) {
    svc_.hyprland.stepWorkspace(dy > 0.0 ? 1 : -1);
  } else if (hoverKind_ == BarHitKind::LeftArea ||
             hoverKind_ == BarHitKind::LeftSidebarBtn ||
             hoverKind_ == BarHitKind::ActiveWindow) {
    if (dy < 0.0)
      svc_.brightness.increaseBrightness();
    else
      svc_.brightness.decreaseBrightness();
  } else if (hoverKind_ == BarHitKind::RightSidebarBtn ||
             hoverKind_ == BarHitKind::RightArea) {
    if (dy < 0.0)
      svc_.audio.incrementVolume();
    else
      svc_.audio.decrementVolume();
  }
}

} // namespace lbar::bar
