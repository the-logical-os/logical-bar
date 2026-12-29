#include "osd/OnScreenDisplay.hpp"

#include "ui/BarPrimitives.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace lbar::osd {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int32_t kOsdWidth = 180;
constexpr int32_t kElevationMargin = 10;
constexpr int32_t kPillHeight = 56;
constexpr int32_t kSurfaceW = kOsdWidth + kElevationMargin * 2;
constexpr int32_t kSurfaceH = kPillHeight + kElevationMargin * 2;
} // namespace

void renderOsd(ltk::Painter &p, const BarServices &svc, int winW, int winH,
               const OsdViewState &vs) {
  double open = std::clamp(vs.openFrac, 0.0, 1.0);
  if (open <= 0.005)
    return;

  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();

  p.save();
  double slideY = (1.0 - vs.openSpatial) * (cfg.bottom ? 8.0 : -8.0);
  p.translate(0.0, slideY);
  if (open < 0.999)
    p.beginLayer();

  double pillW = std::min(static_cast<double>(kOsdWidth),
                          std::max(120.0, static_cast<double>(winW) -
                                              kElevationMargin * 2.0));
  double pillH = std::min(static_cast<double>(kPillHeight),
                          std::max(40.0, static_cast<double>(winH) -
                                             kElevationMargin * 2.0));
  double px = (static_cast<double>(winW) - pillW) * 0.5;
  double py = (static_cast<double>(winH) - pillH) * 0.5;
  double rad = pillH * 0.5;
  Rect pillRect{px, py, pillW, pillH};

  p.drawShadow(pillRect, ltk::CornerRadii(rad), ap.colors.colShadow, 10.0, 2.0);
  p.fillRoundedRect(pillRect, ltk::CornerRadii(rad), ap.colors.colLayer0);
  p.strokeRoundedRect(pillRect, ltk::CornerRadii(rad),
                      ap.colors.colLayer0Border, 1.0);

  // Left icon box (30x30 with leftPad=10)
  double iconBoxX = px + 10.0;
  double iconBoxY = py + (pillH - 30.0) * 0.5;
  double icx = iconBoxX + 15.0;
  double icy = iconBoxY + 15.0;

  double dispVal = std::clamp(vs.displayValue, -0.08, 1.08);
  std::string iconName;
  std::string label;
  double iconSize = 26.0;
  double rotRad = 0.0;
  if (vs.kind == OsdKind::Brightness) {
    iconName = vs.tempActive ? "routine" : "light_mode";
    label = "Brightness";
    iconSize = 20.0 + 10.0 * dispVal;
    rotRad = kPi * dispVal;
  } else if (vs.kind == OsdKind::Gamma) {
    iconName = "wb_twilight";
    label = "Gamma";
    iconSize = 28.0;
  } else {
    iconName = vs.muted ? "volume_off" : "volume_up";
    label = "Volume";
    iconSize = 28.0;
  }
  ui::drawSymbol(p, iconName, iconSize, ap.colors.colOnLayer0, icx, icy, 0.0,
                 -1, rotRad);

  // Right column (spacing=10 from icon, rightPad=20)
  double colX = iconBoxX + 30.0 + 10.0;
  double colW = std::max(40.0, (px + pillW - 20.0) - colX);
  double barH = 4.0;
  double textH = 18.0;
  double gapY = 5.0;
  double colTop = py + (pillH - (textH + gapY + barH)) * 0.5;

  // Name left, integer value right (aligned with bar curve inset barH/2)
  std::string valStr = std::to_string(
      static_cast<int>(std::round(std::clamp(vs.value, 0.0, 1.5) * 100.0)));
  ui::UiTextOptions nopts;
  nopts.family = ap.fontFamily.main;
  nopts.sizePx = ap.fontSize.small;
  nopts.weight = 450;
  nopts.align = ui::Align::Left;
  nopts.elideRight = true;
  ui::drawUiText(p, label, ap.colors.colOnLayer0,
                 Rect{colX + 2.0, colTop, std::max(10.0, colW - 34.0), textH},
                 nopts);
  nopts.align = ui::Align::Right;
  nopts.elideRight = false;
  ui::drawUiText(p, valStr, ap.colors.colOnLayer0,
                 Rect{colX + colW - 34.0, colTop, 32.0, textH}, nopts);

  // StyledProgressBar (4px tall, 4px gap, 4x4 stop dot)
  double barY = colTop + textH + gapY;
  double denom = std::max(0.01, 1.0 - vs.from);
  double norm = std::clamp((vs.displayValue - vs.from) / denom, 0.0, 1.0);
  double barGap = 4.0;
  double fillW = norm * colW;
  if (fillW > 0.5) {
    p.fillRoundedRect(Rect{colX, barY, fillW, barH},
                      ltk::CornerRadii(barH * 0.5), ap.colors.colPrimary);
  }
  double trackW = (1.0 - norm) * colW - barGap;
  if (trackW > 0.5) {
    p.fillRoundedRect(Rect{colX + colW - trackW, barY, trackW, barH},
                      ltk::CornerRadii(barH * 0.5),
                      ap.m3.m3secondaryContainer);
  }
  p.fillRoundedRect(Rect{colX + colW - barGap, barY, barGap, barH},
                    ltk::CornerRadii(barH * 0.5), ap.colors.colPrimary);

  if (open < 0.999)
    p.endLayer(open);
  p.restore();
}

OnScreenDisplay::OnScreenDisplay(ltk::wayland::AppLoop &wl, BarServices &svc)
    : wl_(wl), svc_(svc), surface_(wl), host_(wl, surface_, svc.cfg.theme()) {
  host_.setBuild([this](ltk::UiContext &ui) {
    if (!surface_.isCreated())
      return;
    vs_.openSpatial = ui.animateFrom("open_" + std::to_string(openGen_), 0.0,
                                     1.0, motion::spatialFast());
    vs_.openFrac = showing_ ? 1.0 : std::clamp(vs_.openSpatial, 0.0, 1.0);
    vs_.displayValue =
        ui.animateFrom("val_" + std::to_string(valGen_), vs_.value, vs_.value,
                       motion::spatialDefault());
    ui.canvas(
        ltk::SizeSpec::Fill(), ltk::SizeSpec::Fill(),
        [this](ltk::Painter &p, ltk::Rect r) {
          renderOsd(p, svc_, static_cast<int>(std::round(r.w)),
                    static_cast<int>(std::round(r.h)), vs_);
        },
        "osd_canvas");
  });
  surface_.onPointerEnter = [this](double, double) { hide(); };
  surface_.onConfigured = [this](int, int) { host_.requestRedraw(); };
}

OnScreenDisplay::~OnScreenDisplay() { surface_.destroy(); }

void OnScreenDisplay::syncTargetFromServices() {
  double val = 0.0;
  double from = 0.0;
  bool muted = false;
  bool tempActive = svc_.brightness.state().tempActive;
  if (vs_.kind == OsdKind::Brightness) {
    val = std::clamp(svc_.brightness.state().brightness, 0.0, 1.0);
  } else if (vs_.kind == OsdKind::Gamma) {
    from = 0.20;
    val = std::clamp(svc_.brightness.state().gamma / 100.0, from, 1.0);
  } else {
    val = std::clamp(svc_.audio.state().sinkVolume, 0.0, 1.0);
    muted = svc_.audio.state().sinkMuted;
  }
  vs_.value = val;
  vs_.from = from;
  vs_.muted = muted;
  vs_.tempActive = tempActive;
}

void OnScreenDisplay::applyConfig() {
  if (!surface_.isCreated())
    return;
  const auto &cfg = svc_.cfg.config();
  bool bottom = cfg.bottom;
  if (lastBottom_ == bottom && lastCornerStyle_ == cfg.cornerStyle &&
      lastBarOpen_ == svc_.state.barOpen) {
    return;
  }
  lastBottom_ = bottom;
  lastCornerStyle_ = cfg.cornerStyle;
  lastBarOpen_ = svc_.state.barOpen;
  ltk::wayland::Anchor anchor =
      bottom ? ltk::wayland::Anchor::Bottom : ltk::wayland::Anchor::Top;
  int32_t edgeMargin = svc_.cfg.appearance().sizes.panelMarginFromBar(
      svc_.state.barOpen, cfg.cornerStyle, kElevationMargin);
  surface_.setAnchor(anchor);
  surface_.setExclusiveZone(-1);
  surface_.setMargins(bottom ? 0 : edgeMargin, 0, bottom ? edgeMargin : 0, 0);
  surface_.commit();
  requestRedraw();
}

void OnScreenDisplay::show(OsdKind kind, const std::string &protectionMsg) {
  if (!output_ && !wl_.outputs().empty())
    output_ = wl_.outputs().front().get();
  if (!output_)
    return;

  uint64_t now = steadyNowMs();
  bool kindChanged = (!showing_ || vs_.kind != kind);
  vs_.kind = kind;
  vs_.protectionMessage = protectionMsg;
  syncTargetFromServices();
  if (kindChanged) {
    ++valGen_;
    vs_.displayValue = vs_.value;
  }

  const auto &cfg = svc_.cfg.config();
  bool bottom = cfg.bottom;
  if (surface_.isCreated() &&
      (lastBottom_ != bottom || lastCornerStyle_ != cfg.cornerStyle ||
       lastBarOpen_ != svc_.state.barOpen)) {
    surface_.destroy();
  }
  lastBottom_ = bottom;
  lastCornerStyle_ = cfg.cornerStyle;
  lastBarOpen_ = svc_.state.barOpen;

  bool wasVisible = surface_.isCreated();
  if (!wasVisible) {
    ltk::wayland::LayerSurfaceConfig lcfg;
    lcfg.output = output_->output;
    lcfg.layer = ltk::wayland::Layer::Overlay;
    lcfg.anchor =
        bottom ? ltk::wayland::Anchor::Bottom : ltk::wayland::Anchor::Top;
    lcfg.width = kSurfaceW;
    lcfg.height = kSurfaceH;
    lcfg.ns = "quickshell:onScreenDisplay";
    lcfg.keyboard = ltk::wayland::KeyboardInteractivity::None;
    lcfg.exclusiveZone = -1;
    int32_t edgeMargin = svc_.cfg.appearance().sizes.panelMarginFromBar(
        svc_.state.barOpen, cfg.cornerStyle, kElevationMargin);
    lcfg.marginTop = bottom ? 0 : edgeMargin;
    lcfg.marginBottom = bottom ? edgeMargin : 0;
    surface_.create(lcfg);
    ++openGen_;
    vs_.openFrac = 1.0;
    vs_.openSpatial = 0.0;
  }

  showing_ = true;
  vs_.openFrac = 1.0;
  hideAtMs_ = now + static_cast<uint64_t>(std::max(300, cfg.osdTimeout));
  requestRedraw();
}

void OnScreenDisplay::hide() {
  if (!showing_)
    return;
  showing_ = false;
  hideAtMs_ = 0;
  vs_.openFrac = 0.0;
  // Destroy immediately so Hyprland plays its native fade without crossing ignore_alpha=0.79 slowly in Cairo
  surface_.destroy();
}

void OnScreenDisplay::hideImmediate() {
  showing_ = false;
  hideAtMs_ = 0;
  vs_.openFrac = 0.0;
  surface_.destroy();
}

void OnScreenDisplay::tick(uint64_t nowMs) {
  if (!surface_.isCreated())
    return;

  if (showing_ && hideAtMs_ > 0 && nowMs >= hideAtMs_) {
    hide();
  }
}

uint64_t OnScreenDisplay::nextWakeupMs(uint64_t nowMs) const {
  if (!surface_.isCreated())
    return std::numeric_limits<uint64_t>::max();
  if (showing_ && hideAtMs_ > 0) {
    return (hideAtMs_ <= nowMs) ? 0 : (hideAtMs_ - nowMs);
  }
  return std::numeric_limits<uint64_t>::max();
}

void OnScreenDisplay::requestRedraw() {
  if (surface_.isCreated())
    host_.requestRedraw();
}

} // namespace lbar::osd
