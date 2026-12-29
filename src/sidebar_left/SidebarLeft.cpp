#include "sidebar_left/SidebarLeft.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace lbar::sl {

namespace {
constexpr int32_t kWidthNormal = 460;
constexpr int32_t kWidthExtended = 750;
constexpr int32_t kElevationMargin = 10;
constexpr double kCardInsetEdge = 8.0;
constexpr double kCardInsetRight = 10.0;
} // namespace

SidebarLeft::SidebarLeft(ltk::wayland::AppLoop &wl, BarServices &svc)
    : wl_(wl), svc_(svc), layerSurface_(wl),
      layerHost_(wl, layerSurface_, svc.cfg.theme()), xdgWindow_(wl),
      xdgHost_(wl, xdgWindow_, svc.cfg.theme()) {
  widthAnim_.setImmediate(kWidthNormal);
  bindHost(layerHost_, layerSurface_);
  bindHost(xdgHost_, xdgWindow_);
  layerSurface_.onConfigured = [this](int, int) {
    if (open_ && !vs_.detached && !vs_.pinned) {
      wl_.addDismissableSurface(layerSurface_.wlSurface(),
                                [this]() { close(); });
    }
    updateInputRect();
    layerHost_.requestRedraw();
  };
  xdgWindow_.onClosed = [this]() { close(); };
  vs_.aiPkgView.onRequestRedraw = [this]() { requestRedraw(); };
}

SidebarLeft::~SidebarLeft() { destroyActiveSurfaces(); }

void SidebarLeft::bindHost(ltk::SurfaceHost &host,
                           ltk::wayland::SurfaceBase &surf) {
  host.setBuild([this](ltk::UiContext &ui) {
    ui.canvas(
        ltk::SizeSpec::Fill(), ltk::SizeSpec::Fill(),
        [this](ltk::Painter &p, ltk::Rect r) {
          render(p, static_cast<int>(std::round(r.w)),
                 static_cast<int>(std::round(r.h)));
        },
        "sidebar_left_canvas");
  });
  auto hostPaint = surf.onPaint;
  surf.onPaint = [this, hostPaint = std::move(hostPaint)](
                     const ltk::wayland::PixelBufferView &buf) {
    if (hostPaint)
      hostPaint(buf);
    if (pointerInside_)
      wl_.setCursor(desiredCursor_);
  };
  surf.onPointerEnter = [this](double x, double y) {
    pointerInside_ = true;
    handleMotion(x, y);
  };
  host.onBeforePointerMotion = [this](double x, double y) {
    pointerInside_ = true;
    handleMotion(x, y);
    return true;
  };
  host.onBeforePointerLeave = [this]() { handleLeave(); };
  host.onBeforePointerButton =
      [this](const ltk::wayland::PointerButtonEvent &ev) {
        handleButton(ev.button, ev.pressed, ev.x, ev.y);
        return true;
      };
  host.onBeforePointerScroll =
      [this](const ltk::wayland::PointerScrollEvent &ev) {
        double dy = (std::abs(ev.dy) > 1e-4) ? ev.dy : (ev.discreteY * 15.0);
        handleAxis(ev.dx, dy);
        return true;
      };
  host.onBeforeKey = [this](const ltk::wayland::KeyEvent &ev) {
    if (!ev.pressed)
      return true;
    handleKey(ev.keysym, ev.mods, ev.utf8);
    return true;
  };
}

void SidebarLeft::computeBarMargins(int32_t &outTop, int32_t &outBottom,
                                    int32_t &outExclusiveZone) const {
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  int32_t targetW = vs_.extended ? kWidthExtended : kWidthNormal;
  int32_t rawMargin = ap.sizes.panelMarginFromBar(
      svc_.state.barOpen, cfg.cornerStyle, kCardInsetEdge);
  if (vs_.pinned) {
    outExclusiveZone = targetW;
    int32_t barExZone = ap.sizes.barActiveExclusiveZone(
        svc_.state.barOpen, cfg.cornerStyle, cfg.autoHideEnable,
        cfg.autoHidePushWindows, true);
    int32_t m = std::max<int32_t>(0, rawMargin - barExZone);
    outTop = cfg.bottom ? 0 : m;
    outBottom = cfg.bottom ? m : 0;
  } else {
    outExclusiveZone = -1;
    outTop = cfg.bottom ? 0 : rawMargin;
    outBottom = cfg.bottom ? rawMargin : 0;
  }
}

void SidebarLeft::createAttached() {
  if (!output_ && !wl_.outputs().empty())
    output_ = wl_.outputs().front().get();
  if (!output_)
    return;
  int32_t targetW = vs_.extended ? kWidthExtended : kWidthNormal;
  widthAnim_.setImmediate(targetW);
  vs_.cardWidthPx = targetW;
  vs_.slideOffsetX = 0.0;
  int32_t top = 0, bottom = 0, exZone = -1;
  computeBarMargins(top, bottom, exZone);
  // Keep surface wide enough for smooth Ctrl+O expand animation and clip hits via input region.
  // Match Hyprland layer rule namespace "quickshell:sidebarLeft" for native slide left.
  ltk::wayland::LayerSurfaceConfig lcfg;
  lcfg.output = output_->output;
  lcfg.layer = ltk::wayland::Layer::Overlay;
  lcfg.anchor = ltk::wayland::Anchor::Top | ltk::wayland::Anchor::Left |
                ltk::wayland::Anchor::Bottom;
  lcfg.width = kWidthExtended + kElevationMargin;
  lcfg.height = 0;
  lcfg.ns = "quickshell:sidebarLeft";
  lcfg.keyboard = ltk::wayland::KeyboardInteractivity::OnDemand;
  lcfg.exclusiveZone = exZone;
  lcfg.marginTop = top;
  lcfg.marginBottom = bottom;
  layerSurface_.create(lcfg);
}

void SidebarLeft::createDetached() {
  int32_t w = vs_.extended ? kWidthExtended : kWidthNormal;
  ltk::wayland::ToplevelConfig tcfg;
  tcfg.width = w;
  tcfg.height = 860;
  tcfg.title = "logical-bar Sidebar";
  tcfg.appId = "logical-bar-sidebar-left";
  tcfg.minWidth = 380;
  tcfg.minHeight = 460;
  xdgWindow_.create(tcfg);
  vs_.slideOffsetX = 0.0;
  vs_.cardWidthPx = w;
}

void SidebarLeft::destroyActiveSurfaces() {
  if (layerSurface_.wlSurface())
    wl_.removeDismissableSurface(layerSurface_.wlSurface());
  layerSurface_.destroy();
  xdgWindow_.destroy();
}

void SidebarLeft::updateLayerGeometry() {
  if (!layerSurface_.isCreated())
    return;
  int32_t top = 0, bottom = 0, exZone = -1;
  computeBarMargins(top, bottom, exZone);
  layerSurface_.setExclusiveZone(exZone);
  layerSurface_.setMargins(top, 0, bottom, 0);
  updateInputRect();
  layerSurface_.commit();
  requestRedraw();
}

void SidebarLeft::applyConfig() {
  if (!open_)
    return;
  if (!vs_.detached && layerSurface_.isCreated())
    updateLayerGeometry();
  else
    requestRedraw();
}

void SidebarLeft::updateInputRect(bool allowCommit) {
  if (vs_.detached || !layerSurface_.isCreated())
    return;
  int32_t h = layerSurface_.height();
  if (h <= 0)
    return;
  double rightEdge = (vs_.cardRect.w > 1.0)
                         ? (vs_.cardRect.x + vs_.cardRect.w + kCardInsetRight)
                         : widthAnim_.value();
  int32_t w = static_cast<int32_t>(std::ceil(std::clamp(
      rightEdge, 100.0, static_cast<double>(kWidthExtended + kElevationMargin))));
  if (layerSurface_.setInputRect(0, 0, w, h) && allowCommit &&
      !layerSurface_.isDirty())
    layerSurface_.commit();
}

void SidebarLeft::switchTab(int nextTab) {
  if (vs_.tabs.empty())
    return;
  nextTab =
      std::clamp(nextTab, 0, static_cast<int>(vs_.tabs.size()) - 1);
  if (nextTab == vs_.activeTabIndex)
    return;
  vs_.activeTabIndex = nextTab;
  setLangDialogOpen(false);
  vs_.aiPkgView.resetPrompt();
  double now = steadyNowMsF();
  if (nextTab < static_cast<int>(vs_.lastTabRects.size())) {
    double relLeft = vs_.lastTabRects[nextTab].x - vs_.lastToolbarBarRect.x;
    double relRight = relLeft + vs_.lastTabRects[nextTab].w;
    tabLeft1_.animateTo(relLeft, motion::pixelSpatialFast(), now);
    tabLeft2_.animateTo(relLeft, motion::pixelSpatialDefault(), now);
    tabRight1_.animateTo(relRight, motion::pixelSpatialFast(), now);
    tabRight2_.animateTo(relRight, motion::pixelSpatialDefault(), now);
    vs_.hasTabIndicator = true;
    lastTabIdx_ = nextTab;
  }
  requestRedraw();
}

void SidebarLeft::setLangDialogOpen(bool show, bool isTarget) {
  double now = steadyNowMsF();
  if (show) {
    vs_.langDialogIsTarget = isTarget;
    vs_.showLangDialog = true;
    langScrollAnim_.setImmediate(0.0);
    vs_.langScrollY = 0.0;
    vs_.langDialogAnimating = true;
    langDialogAnim_.animateTo(1.0, motion::spatialDefault(), now);
  } else {
    vs_.showLangDialog = false;
    vs_.langDialogAnimating = true;
    langDialogAnim_.animateTo(0.0, motion::spatialDefault(), now);
  }
}

void SidebarLeft::open() {
  if (open_)
    return;
  open_ = true;
  svc_.state.sidebarLeftOpen = true;
  vs_.slideOffsetX = 0.0;
  vs_.hoverAnims.clear();
  vs_.langDialogAnimating = true;
  langDialogAnim_.setImmediate(vs_.showLangDialog ? 1.0 : 0.0);
  vs_.langDialogFrac = langDialogAnim_.value();
  langScrollAnim_.setImmediate(vs_.langScrollY);
  tabIndInit_ = false;
  if (!svc_.packages.stateFor(vs_.aiPkgView.spec().packageName).isBusy())
    svc_.packages.checkInstalled(vs_.aiPkgView.spec().packageName, false);

  if (vs_.detached) {
    if (!xdgWindow_.isCreated())
      createDetached();
  } else {
    if (!layerSurface_.isCreated()) {
      createAttached();
    } else if (!vs_.pinned) {
      wl_.addDismissableSurface(layerSurface_.wlSurface(),
                                [this]() { close(); });
    }
  }
  requestRedraw();
  if (onStateChanged)
    onStateChanged();
}

void SidebarLeft::close() {
  if (!open_)
    return;
  open_ = false;
  pointerInside_ = false;
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  wl_.setCursor(desiredCursor_);
  svc_.state.sidebarLeftOpen = false;
  vs_.showLangDialog = false;
  vs_.aiPkgView.resetPrompt();
  vs_.hoverAnims.clear();
  langDialogAnim_.setImmediate(0.0);
  vs_.langDialogFrac = 0.0;
  if (vs_.detached) {
    xdgWindow_.destroy();
  } else {
    // Destroy immediately so Hyprland plays native slide left exit animation
    if (layerSurface_.wlSurface())
      wl_.removeDismissableSurface(layerSurface_.wlSurface());
    layerSurface_.destroy();
  }
  if (onStateChanged)
    onStateChanged();
}

void SidebarLeft::toggle() {
  if (open_)
    close();
  else
    open();
}

void SidebarLeft::toggleDetach() {
  vs_.detached = !vs_.detached;
  tabIndInit_ = false;
  if (!open_)
    return;
  if (vs_.detached) {
    if (layerSurface_.wlSurface())
      wl_.removeDismissableSurface(layerSurface_.wlSurface());
    layerSurface_.destroy();
    createDetached();
  } else {
    xdgWindow_.destroy();
    createAttached();
  }
  requestRedraw();
}

void SidebarLeft::toggleExtend() {
  vs_.extended = !vs_.extended;
  int32_t targetW = vs_.extended ? kWidthExtended : kWidthNormal;
  widthAnim_.animateTo(targetW, motion::pixelSpatialDefault(), steadyNowMsF());
  if (!vs_.detached && layerSurface_.isCreated())
    updateLayerGeometry();
  else
    requestRedraw();
}

void SidebarLeft::togglePin() {
  vs_.pinned = !vs_.pinned;
  if (!vs_.detached && layerSurface_.isCreated()) {
    if (vs_.pinned)
      wl_.removeDismissableSurface(layerSurface_.wlSurface());
    else if (open_)
      wl_.addDismissableSurface(layerSurface_.wlSurface(),
                                [this]() { close(); });
    updateLayerGeometry();
  }
}

void SidebarLeft::tick(double nowMs) {
  if (!open_)
    return;
  lastTickMs_ = nowMs;
  bool dirty = false;

  if (!vs_.detached && layerSurface_.isCreated()) {
    if (widthAnim_.update(nowMs))
      dirty = true;
    vs_.cardWidthPx = widthAnim_.value();
  }

  // Trailing tab indicator bounds (relative to toolbar inner rect so width anim stays locked)
  if (!vs_.lastTabRects.empty() &&
      vs_.activeTabIndex < static_cast<int>(vs_.lastTabRects.size())) {
    double targetLeft =
        vs_.lastTabRects[vs_.activeTabIndex].x - vs_.lastToolbarBarRect.x;
    double targetRight = targetLeft + vs_.lastTabRects[vs_.activeTabIndex].w;
    if (!tabIndInit_ || lastTabIdx_ != vs_.activeTabIndex) {
      if (!tabIndInit_) {
        tabLeft1_.setImmediate(targetLeft);
        tabLeft2_.setImmediate(targetLeft);
        tabRight1_.setImmediate(targetRight);
        tabRight2_.setImmediate(targetRight);
        tabIndInit_ = true;
        dirty = true;
      } else {
        tabLeft1_.animateTo(targetLeft, motion::pixelSpatialFast(), nowMs);
        tabLeft2_.animateTo(targetLeft, motion::pixelSpatialDefault(), nowMs);
        tabRight1_.animateTo(targetRight, motion::pixelSpatialFast(), nowMs);
        tabRight2_.animateTo(targetRight, motion::pixelSpatialDefault(), nowMs);
        dirty = true;
      }
      lastTabIdx_ = vs_.activeTabIndex;
    }
    if (tabLeft1_.update(nowMs))
      dirty = true;
    if (tabLeft2_.update(nowMs))
      dirty = true;
    if (tabRight1_.update(nowMs))
      dirty = true;
    if (tabRight2_.update(nowMs))
      dirty = true;
    double x = std::min(tabLeft1_.value(), tabLeft2_.value());
    double w = std::max(tabRight1_.value(), tabRight2_.value()) - x;
    vs_.hasTabIndicator = true;
    vs_.tabIndicatorRelX = x;
    vs_.tabIndicatorW = std::max(1.0, w);
  }

  if (langDialogAnim_.update(nowMs))
    dirty = true;
  vs_.langDialogAnimating = true;
  vs_.langDialogFrac = std::clamp(langDialogAnim_.value(), 0.0, 1.06);

  if (langScrollAnim_.update(nowMs)) {
    vs_.langScrollY =
        std::clamp(langScrollAnim_.value(), 0.0, vs_.langMaxScroll);
    dirty = true;
  }
  if (targetLangAnim_.update(nowMs))
    dirty = true;
  if (sourceLangAnim_.update(nowMs))
    dirty = true;
  vs_.targetLangSwitchFrac = std::clamp(targetLangAnim_.value(), 0.0, 1.0);
  vs_.sourceLangSwitchFrac = std::clamp(sourceLangAnim_.value(), 0.0, 1.0);

  if (vs_.hoverAnims.tick(nowMs, open_))
    dirty = true;

  if (!vs_.tabs.empty() && vs_.activeTabIndex >= 0 &&
      vs_.activeTabIndex < static_cast<int>(vs_.tabs.size()) &&
      vs_.tabs[vs_.activeTabIndex] == SlTabKind::Intelligence) {
    if (vs_.aiPkgView.tick(
            static_cast<uint64_t>(nowMs),
            svc_.packages.stateFor(vs_.aiPkgView.spec().packageName))) {
      dirty = true;
    }
  }

  if (dirty) {
    requestRedraw();
    updateInputRect(false);
  }
}

uint64_t SidebarLeft::nextWakeupMs(uint64_t nowMs) const {
  if (!open_)
    return std::numeric_limits<uint64_t>::max();
  bool pending =
      vs_.detached
          ? (!xdgWindow_.isCreated() || !xdgWindow_.isConfigured() ||
             xdgWindow_.isFramePending())
          : (!layerSurface_.isCreated() || !layerSurface_.isConfigured() ||
             layerSurface_.isFramePending());
  uint64_t wake = std::numeric_limits<uint64_t>::max();
  if ((!vs_.detached && widthAnim_.running()) || tabLeft1_.running() ||
      tabLeft2_.running() || tabRight1_.running() || tabRight2_.running() ||
      langDialogAnim_.running() || langScrollAnim_.running() ||
      targetLangAnim_.running() || sourceLangAnim_.running() ||
      vs_.hoverAnims.running()) {
    wake = pending ? std::numeric_limits<uint64_t>::max() : 0;
  }
  if (!vs_.tabs.empty() && vs_.activeTabIndex >= 0 &&
      vs_.activeTabIndex < static_cast<int>(vs_.tabs.size()) &&
      vs_.tabs[vs_.activeTabIndex] == SlTabKind::Intelligence) {
    wake = std::min(
        wake, vs_.aiPkgView.nextWakeupMs(
                  nowMs,
                  svc_.packages.stateFor(vs_.aiPkgView.spec().packageName),
                  pending));
  }
  return wake;
}

void SidebarLeft::requestRedraw() {
  if (vs_.detached && xdgWindow_.isCreated())
    xdgHost_.requestRedraw();
  else if (!vs_.detached && layerSurface_.isCreated())
    layerHost_.requestRedraw();
}

void SidebarLeft::render(ltk::Painter &p, int w, int h) {
  uint64_t ts = (lastTickMs_ > 0.0) ? static_cast<uint64_t>(lastTickMs_)
                                    : steadyNowMs();
  renderSidebarLeft(p, svc_, w, h, vs_, ts);
  if (!tabIndInit_ && !vs_.lastTabRects.empty() &&
      vs_.activeTabIndex < static_cast<int>(vs_.lastTabRects.size())) {
    double left =
        vs_.lastTabRects[vs_.activeTabIndex].x - vs_.lastToolbarBarRect.x;
    double right = left + vs_.lastTabRects[vs_.activeTabIndex].w;
    tabLeft1_.setImmediate(left);
    tabLeft2_.setImmediate(left);
    tabRight1_.setImmediate(right);
    tabRight2_.setImmediate(right);
    vs_.hasTabIndicator = true;
    vs_.tabIndicatorRelX = left;
    vs_.tabIndicatorW = right - left;
    tabIndInit_ = true;
    lastTabIdx_ = vs_.activeTabIndex;
  }
  // Apply input region without issuing a mid-render commit; drawFrame() commits
  // buffer + input region atomically right after onPaint returns.
  updateInputRect(false);
}

void SidebarLeft::handleMotion(double x, double y) {
  pointerX_ = x;
  pointerY_ = y;
  auto hit = hitTestSidebarLeft(vs_, x, y);
  double nowF = steadyNowMsF();
  uint64_t now = static_cast<uint64_t>(nowF);
  vs_.hoverAnims.setHovered(hit.animId, nowF);
  bool changed = (hit.animId != lastHoverAnimId_);
  lastHoverAnimId_ = hit.animId;
  ltk::wayland::CursorKind cursor = ltk::wayland::CursorKind::Default;
  if (hit.kind == SlHitKind::TransInput)
    cursor = ltk::wayland::CursorKind::Text;
  else if (hit.kind != SlHitKind::None && hit.kind != SlHitKind::Card &&
           hit.kind != SlHitKind::LangDialogScrim)
    cursor = ltk::wayland::CursorKind::Pointer;

  bool onAiTab = !vs_.tabs.empty() && vs_.activeTabIndex >= 0 &&
                 vs_.activeTabIndex < static_cast<int>(vs_.tabs.size()) &&
                 vs_.tabs[vs_.activeTabIndex] == SlTabKind::Intelligence;
  if (onAiTab && hit.kind != SlHitKind::TopTab) {
    bool pkgHoverChanged = false;
    ltk::wayland::CursorKind pkgCur =
        vs_.aiPkgView.handleMotion(x, y, now, pkgHoverChanged);
    if (pkgHoverChanged)
      changed = true;
    if (pkgCur != ltk::wayland::CursorKind::Default)
      cursor = pkgCur;
  } else if (onAiTab) {
    vs_.aiPkgView.handleLeave(now);
  }

  desiredCursor_ = cursor;
  wl_.setCursor(desiredCursor_);
  // Hover animations are driven by tick(); only redraw when state changed.
  if (changed)
    requestRedraw();
}

void SidebarLeft::handleLeave() {
  pointerInside_ = false;
  lastHoverAnimId_ = 0;
  double nowF = steadyNowMsF();
  uint64_t now = static_cast<uint64_t>(nowF);
  vs_.hoverAnims.onPointerLeave(nowF);
  vs_.aiPkgView.handleLeave(now);
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  wl_.setCursor(desiredCursor_);
  requestRedraw();
}

void SidebarLeft::handleButton(uint32_t btn, bool pressed, double x, double y) {
  if (btn != BTN_LEFT)
    return;
  uint64_t now = steadyNowMs();
  bool onAiTab = !vs_.tabs.empty() && vs_.activeTabIndex >= 0 &&
                 vs_.activeTabIndex < static_cast<int>(vs_.tabs.size()) &&
                 vs_.tabs[vs_.activeTabIndex] == SlTabKind::Intelligence;
  if (!pressed) {
    vs_.hoverAnims.setPressed(0, false, now);
    if (onAiTab) {
      vs_.aiPkgView.handleButton(
          btn, false, x, y, svc_.packages,
          svc_.packages.stateFor(vs_.aiPkgView.spec().packageName), now);
    }
    requestRedraw();
    return;
  }
  auto hit = hitTestSidebarLeft(vs_, x, y);
  vs_.hoverAnims.setPressed(hit.animId, true, now);
  if (onAiTab && hit.kind != SlHitKind::TopTab) {
    if (vs_.aiPkgView.handleButton(
            btn, true, x, y, svc_.packages,
            svc_.packages.stateFor(vs_.aiPkgView.spec().packageName), now)) {
      requestRedraw();
      return;
    }
  }
  switch (hit.kind) {
  case SlHitKind::TopTab:
    switchTab(hit.index);
    break;
  case SlHitKind::TransInput:
    break;
  case SlHitKind::TransTargetBtn:
    setLangDialogOpen(true, true);
    requestRedraw();
    break;
  case SlHitKind::TransSourceBtn:
    setLangDialogOpen(true, false);
    requestRedraw();
    break;
  case SlHitKind::TransCopy:
    if (!svc_.translator.translatedText().empty())
      ltk::wayland::AppLoop::setClipboardText(svc_.translator.translatedText());
    break;
  case SlHitKind::TransSearch:
    if (!svc_.translator.translatedText().empty()) {
      std::string url = svc_.cfg.config().searchEngineBaseUrl +
                        svc_.translator.translatedText();
      svc_.runner.spawnDetached({"xdg-open", url});
    }
    break;
  case SlHitKind::TransPaste: {
    std::string clip = ltk::wayland::AppLoop::getClipboardText();
    vs_.transInput.setText(clip, true);
    svc_.translator.setInputText(clip, now);
    requestRedraw();
    break;
  }
  case SlHitKind::TransClear:
    vs_.transInput.clear();
    svc_.translator.setInputText("", now);
    requestRedraw();
    break;
  case SlHitKind::LangDialogScrim:
  case SlHitKind::LangDialogCancel:
    setLangDialogOpen(false);
    requestRedraw();
    break;
  case SlHitKind::LangDialogItem:
    if (vs_.langDialogIsTarget) {
      if (svc_.translator.targetLanguage() != hit.strData) {
        vs_.prevTargetLang = svc_.translator.targetLanguage();
        targetLangAnim_.setImmediate(0.0);
        targetLangAnim_.animateTo(1.0, motion::spatialFast(), now);
      }
      svc_.translator.setTargetLanguage(hit.strData, &svc_.cfg);
    } else {
      if (svc_.translator.sourceLanguage() != hit.strData) {
        vs_.prevSourceLang = svc_.translator.sourceLanguage();
        sourceLangAnim_.setImmediate(0.0);
        sourceLangAnim_.animateTo(1.0, motion::spatialFast(), now);
      }
      svc_.translator.setSourceLanguage(hit.strData, &svc_.cfg);
    }
    setLangDialogOpen(false);
    requestRedraw();
    break;
  default:
    break;
  }
}

void SidebarLeft::handleAxis(double, double dy) {
  double step = dy * 2.6;
  uint64_t now = steadyNowMs();
  if (vs_.showLangDialog && vs_.langListRect.contains(pointerX_, pointerY_)) {
    double target =
        std::clamp(langScrollAnim_.target() + step, 0.0, vs_.langMaxScroll);
    langScrollAnim_.animateTo(target, motion::pixelSmooth(), now);
    requestRedraw();
  }
}

void SidebarLeft::handleKey(uint32_t keysym, uint32_t mods,
                            const std::string &utf8) {
  bool onAiTab = !vs_.tabs.empty() && vs_.activeTabIndex >= 0 &&
                 vs_.activeTabIndex < static_cast<int>(vs_.tabs.size()) &&
                 vs_.tabs[vs_.activeTabIndex] == SlTabKind::Intelligence;
  if (onAiTab && vs_.aiPkgView.isPromptOpen()) {
    if (vs_.aiPkgView.handleKey(
            keysym, mods, utf8, svc_.packages,
            svc_.packages.stateFor(vs_.aiPkgView.spec().packageName),
            steadyNowMs())) {
      requestRedraw();
      return;
    }
  }

  if (keysym == XKB_KEY_Escape) {
    if (vs_.showLangDialog) {
      setLangDialogOpen(false);
      requestRedraw();
    } else {
      close();
    }
    return;
  }

  if (mods & ltk::wayland::kModCtrl) {
    if (keysym == XKB_KEY_o || keysym == XKB_KEY_O) {
      toggleExtend();
      return;
    }
    if (keysym == XKB_KEY_d || keysym == XKB_KEY_D) {
      toggleDetach();
      return;
    }
    if (keysym == XKB_KEY_p || keysym == XKB_KEY_P) {
      togglePin();
      return;
    }
    if (keysym == XKB_KEY_Page_Down || keysym == XKB_KEY_Page_Up) {
      if (!vs_.tabs.empty()) {
        int d = (keysym == XKB_KEY_Page_Down) ? 1 : -1;
        switchTab(vs_.activeTabIndex + d);
      }
      return;
    }
  }

  if (vs_.tabs.empty() || vs_.activeTabIndex < 0 ||
      vs_.activeTabIndex >= static_cast<int>(vs_.tabs.size()))
    return;
  SlTabKind cur = vs_.tabs[vs_.activeTabIndex];
  if (cur == SlTabKind::Translator) {
    if (vs_.transInput.handleKey(keysym, mods, utf8, true, steadyNowMs())) {
      svc_.translator.setInputText(vs_.transInput.text(), steadyNowMs());
      requestRedraw();
    }
  }
}

} // namespace lbar::sl
