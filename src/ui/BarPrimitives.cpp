#include "ui/BarPrimitives.hpp"

#include <algorithm>
#include <cmath>

namespace lbar::ui {

namespace {

constexpr double kPi = 3.14159265358979323846;

const ltk::Painter &nullPainter() {
  static const ltk::Painter kNull = ltk::Painter::createOffscreen(1, 1, 1.0);
  return kNull;
}

ltk::TextAlign toLtkAlign(Align a) {
  switch (a) {
  case Align::Center:
    return ltk::TextAlign::Center;
  case Align::Right:
    return ltk::TextAlign::Right;
  default:
    return ltk::TextAlign::Left;
  }
}

ltk::CornerKind toLtkCorner(CornerKind k) {
  switch (k) {
  case CornerKind::TopLeft:
    return ltk::CornerKind::TopLeft;
  case CornerKind::TopRight:
    return ltk::CornerKind::TopRight;
  case CornerKind::BottomLeft:
    return ltk::CornerKind::BottomLeft;
  case CornerKind::BottomRight:
    return ltk::CornerKind::BottomRight;
  }
  return ltk::CornerKind::TopLeft;
}

ltk::MaterialShape toLtkShape(MaterialShapeKind k) {
  switch (k) {
  case MaterialShapeKind::Ghostish:
    return ltk::MaterialShape::Ghostish;
  case MaterialShapeKind::PixelCircle:
    return ltk::MaterialShape::PixelCircle;
  case MaterialShapeKind::Cookie7Sided:
    return ltk::MaterialShape::Cookie7Sided;
  case MaterialShapeKind::Clover4Leaf:
    return ltk::MaterialShape::Clover4Leaf;
  }
  return ltk::MaterialShape::PixelCircle;
}

std::vector<Vec2> buildRoundedRectPerimeter(const Rect &r, double radius) {
  std::vector<Vec2> pts;
  if (r.w <= 0.0 || r.h <= 0.0)
    return pts;
  double rad = std::clamp(radius, 0.0, std::min(r.w, r.h) * 0.5);
  auto addArc = [&](double cx, double cy, double a0, double a1) {
    if (rad <= 0.01) {
      pts.push_back({cx, cy});
      return;
    }
    constexpr int kSegs = 6;
    for (int i = 0; i <= kSegs; ++i) {
      double a = a0 + (a1 - a0) * (static_cast<double>(i) / kSegs);
      pts.push_back({cx + rad * std::cos(a), cy + rad * std::sin(a)});
    }
  };
  addArc(r.x + r.w - rad, r.y + rad, -0.5 * kPi, 0.0);
  addArc(r.x + r.w - rad, r.y + r.h - rad, 0.0, 0.5 * kPi);
  addArc(r.x + rad, r.y + r.h - rad, 0.5 * kPi, kPi);
  addArc(r.x + rad, r.y + rad, kPi, 1.5 * kPi);
  return pts;
}

} // namespace

// =========================================================================
// HoverAnimSet
// =========================================================================

HoverAnimSet::Entry &HoverAnimSet::ensure(int id) { return map_[id]; }

void HoverAnimSet::setHovered(int id, double nowMs) {
  if (id == hoveredId_)
    return;
  if (hoveredId_ != 0) {
    auto it = map_.find(hoveredId_);
    if (it != map_.end()) {
      it->second.hover.animateTo(0.0, motion::effectsFast(), nowMs);
    }
  }
  hoveredId_ = id;
  if (hoveredId_ != 0) {
    ensure(hoveredId_).hover.animateTo(1.0, motion::effectsFast(), nowMs);
  }
}

void HoverAnimSet::setPressed(int id, bool pressed, double nowMs) {
  if (pressed) {
    if (pressedId_ != 0 && pressedId_ != id) {
      auto it = map_.find(pressedId_);
      if (it != map_.end())
        it->second.press.animateTo(0.0, motion::spatialFast(), nowMs);
    }
    pressedId_ = id;
    if (id != 0)
      ensure(id).press.animateTo(1.0, motion::spatialFast(), nowMs);
  } else {
    if (pressedId_ != 0) {
      auto it = map_.find(pressedId_);
      if (it != map_.end())
        it->second.press.animateTo(0.0, motion::spatialFast(), nowMs);
    }
    if (id != 0) {
      auto it = map_.find(id);
      if (it != map_.end())
        it->second.press.animateTo(0.0, motion::spatialFast(), nowMs);
    }
    pressedId_ = 0;
  }
}

void HoverAnimSet::onPointerLeave(double nowMs) {
  setHovered(0, nowMs);
  setPressed(0, false, nowMs);
}

bool HoverAnimSet::tick(double nowMs, bool active) {
  bool dirty = false;
  for (auto it = map_.begin(); it != map_.end();) {
    if (!active) {
      it->second.hover.animateTo(0.0, motion::effectsFast(), nowMs);
      it->second.press.animateTo(0.0, motion::spatialFast(), nowMs);
    }
    dirty |= it->second.hover.update(nowMs);
    dirty |= it->second.press.update(nowMs);
    bool settled = !it->second.hover.running() && !it->second.press.running();
    bool zero = std::abs(it->second.hover.value()) < 0.001 &&
                std::abs(it->second.press.value()) < 0.001;
    if (settled && zero && it->first != hoveredId_ && it->first != pressedId_) {
      it = map_.erase(it);
    } else {
      ++it;
    }
  }
  return dirty;
}

bool HoverAnimSet::running() const {
  for (const auto &[id, e] : map_) {
    if (e.hover.running() || e.press.running())
      return true;
  }
  return false;
}

double HoverAnimSet::hover(int id) const {
  auto it = map_.find(id);
  return (it != map_.end()) ? std::clamp(it->second.hover.value(), 0.0, 1.0)
                            : 0.0;
}

double HoverAnimSet::press(int id) const {
  auto it = map_.find(id);
  return (it != map_.end()) ? std::clamp(it->second.press.value(), -0.25, 1.25)
                            : 0.0;
}

void HoverAnimSet::eraseRange(int minId, int maxId) {
  for (auto it = map_.begin(); it != map_.end();) {
    if (it->first >= minId && it->first <= maxId) {
      if (hoveredId_ == it->first)
        hoveredId_ = 0;
      if (pressedId_ == it->first)
        pressedId_ = 0;
      it = map_.erase(it);
    } else {
      ++it;
    }
  }
}

void HoverAnimSet::clear() {
  map_.clear();
  hoveredId_ = 0;
  pressedId_ = 0;
}

// =========================================================================
// Text & Symbols
// =========================================================================

Vec2 measureUiText(const ltk::Painter *p, const std::string &text,
                   const std::string &family, double sizePx, int weight,
                   int widthAxis) {
  if (text.empty())
    return {0.0, 0.0};
  ltk::TextStyle ts;
  ts.family = family;
  ts.sizePx = sizePx;
  ts.weight = weight;
  ts.widthAxis = widthAxis;
  const ltk::Painter &use = p ? *p : nullPainter();
  return use.measureText(text, ts, -1.0);
}

Vec2 measureUiTextWrapped(const std::string &text, const std::string &family,
                          double sizePx, double maxWidth, int weight) {
  if (text.empty())
    return {0.0, 0.0};
  ltk::TextStyle ts;
  ts.family = family;
  ts.sizePx = sizePx;
  ts.weight = weight;
  ts.widthAxis = 100;
  ts.wrap = true;
  return nullPainter().measureText(text, ts, maxWidth);
}

void drawUiText(ltk::Painter &p, const std::string &text, const Color &color,
                const Rect &box, const UiTextOptions &opts) {
  if (text.empty() || color.a * opts.alpha <= 0.001 || box.w <= 0.5)
    return;
  ltk::TextStyle ts;
  ts.family = opts.family;
  ts.sizePx = opts.sizePx;
  ts.weight = opts.weight;
  ts.widthAxis = opts.width;
  ts.color = color;
  ts.align = toLtkAlign(opts.align);
  ts.wrap = opts.wrap;
  ts.ellipsize = opts.elideRight;
  ts.elideMiddle = opts.elideMiddle;
  ts.maxLines = opts.wrap ? opts.maxLines : 0;
  p.drawText(text, box, ts, opts.alpha);
}

void drawSymbol(ltk::Painter &p, const std::string &name, double iconSizePx,
                const Color &color, double cx, double cy, double fill,
                int weightOverride, double rotationRad) {
  if (name.empty() || color.a <= 0.001 || iconSizePx <= 0.5)
    return;
  ltk::IconStyle is;
  is.sizePx = iconSizePx;
  is.color = color;
  is.fill = fill;
  is.weight = weightOverride;
  is.rotationRad = rotationRad;
  is.family = "Material Symbols Rounded";
  p.drawIcon(name, cx, cy, is, 1.0);
}

// =========================================================================
// Shapes & Decorators
// =========================================================================

void drawRoundedRectCorners(ltk::Painter &p, double x, double y, double w,
                            double h, double rTL, double rTR, double rBR,
                            double rBL, const Color &fill, const Color &border,
                            double borderWidth) {
  if (w <= 0.0 || h <= 0.0)
    return;
  Rect r{x, y, w, h};
  CornerRadii rad{rTL, rTR, rBR, rBL};
  if (fill.a > 0.001)
    p.fillRoundedRect(r, rad, fill);
  if (border.a > 0.001 && borderWidth > 0.0)
    p.strokeRoundedRect(r, rad, border, borderWidth);
}

void drawDashedRoundedRect(ltk::Painter &p, const Rect &r, double radius,
                           const Color &fill, const Color &stroke,
                           double lineWidth, double dashLen, double gapLen) {
  if (r.w <= 0.0 || r.h <= 0.0)
    return;
  if (fill.a > 0.001)
    p.fillRoundedRect(r, CornerRadii::all(radius), fill);
  if (stroke.a <= 0.001 || lineWidth <= 0.0)
    return;

  auto pts = buildRoundedRectPerimeter(r, radius);
  if (pts.size() < 2)
    return;
  double dLen = std::max(0.5, dashLen);
  double gLen = std::max(0.5, gapLen);
  bool drawing = true;
  double remaining = dLen;
  bool pathOpen = false;

  p.beginPath();
  for (size_t i = 0; i < pts.size(); ++i) {
    Vec2 a = pts[i];
    Vec2 b = pts[(i + 1) % pts.size()];
    double segLen = std::hypot(b.x - a.x, b.y - a.y);
    if (segLen < 1e-4)
      continue;
    double t = 0.0;
    while (t < segLen - 1e-4) {
      double step = std::min(remaining, segLen - t);
      double f0 = t / segLen;
      double f1 = (t + step) / segLen;
      Vec2 p0{a.x + (b.x - a.x) * f0, a.y + (b.y - a.y) * f0};
      Vec2 p1{a.x + (b.x - a.x) * f1, a.y + (b.y - a.y) * f1};
      if (drawing) {
        if (!pathOpen) {
          p.moveTo(p0.x, p0.y);
          pathOpen = true;
        }
        p.lineTo(p1.x, p1.y);
      } else {
        pathOpen = false;
      }
      t += step;
      remaining -= step;
      if (remaining <= 1e-4) {
        drawing = !drawing;
        remaining = drawing ? dLen : gLen;
        pathOpen = false;
      }
    }
  }
  p.strokePath(stroke, lineWidth, ltk::LineCap::Butt, ltk::LineJoin::Round);
}

void drawRoundCorner(ltk::Painter &p, double x, double y, double size,
                     CornerKind kind, const Color &color) {
  if (size <= 0.0 || color.a <= 0.001)
    return;
  p.drawConcaveCorner(x, y, size, toLtkCorner(kind), color);
}

void drawMaterialShape(ltk::Painter &p, MaterialShapeKind kind, double cx,
                       double cy, double size, const Color &fill,
                       double rotationRad) {
  if (size <= 0.5 || fill.a <= 0.001)
    return;
  p.drawMaterialShape(toLtkShape(kind), cx, cy, size, fill, rotationRad);
}

void drawExpressiveLoadingIndicator(ltk::Painter &p, double cx, double cy,
                                    double radius, uint64_t nowMs,
                                    const Color &containerColor,
                                    const Color &shapeColor, double alpha) {
  double a = Color::clamp01(alpha);
  if (radius <= 1.0 || a <= 0.004)
    return;

  if (containerColor.a > 0.01) {
    p.fillCircle(cx, cy, radius * 1.48, containerColor.mulAlpha(a));
  }

  constexpr double kTwoPi = 6.283185307179586;
  double cycle = std::fmod(static_cast<double>(nowMs) * 0.0011, 4.0);
  int idxA = static_cast<int>(std::floor(cycle)) % 4;
  int idxB = (idxA + 1) % 4;
  double frac = cycle - std::floor(cycle);
  double blend = 0.5 - 0.5 * std::cos(kPi * frac);

  auto evalShape = [](int idx, double theta) -> double {
    switch (idx) {
    case 0:
      return 0.80 + 0.18 * std::cos(4.0 * theta);
    case 1: {
      double ca = std::pow(std::abs(std::cos(theta)), 3.4);
      double sa = std::pow(std::abs(std::sin(theta)), 3.4);
      double super = 1.0 / std::pow(std::max(1e-4, ca + sa), 1.0 / 3.4);
      return 0.78 * std::min(1.22, super);
    }
    case 2:
      return 0.84 + 0.14 * std::cos(7.0 * theta);
    default:
      return 0.81 + 0.17 * std::cos(5.0 * theta);
    }
  };

  double rot = static_cast<double>(nowMs) * 0.0026;
  double pulse = 0.96 + 0.04 * std::sin(static_cast<double>(nowMs) * 0.004);
  double rScale = radius * pulse;

  p.beginPath();
  constexpr int kSteps = 64;
  for (int i = 0; i < kSteps; ++i) {
    double theta = (kTwoPi * i) / kSteps;
    double localAngle = theta - rot;
    double rNorm = (1.0 - blend) * evalShape(idxA, localAngle) +
                   blend * evalShape(idxB, localAngle);
    double r = rScale * rNorm;
    double px = cx + r * std::cos(theta);
    double py = cy + r * std::sin(theta);
    if (i == 0)
      p.moveTo(px, py);
    else
      p.lineTo(px, py);
  }
  p.closePath();
  p.fillPath(shapeColor.mulAlpha(a));
}

void drawClippedFilledCircularProgress(ltk::Painter &p, double cx, double cy,
                                       double size, double lineWidth,
                                       double value, const Color &colPrimary,
                                       const Color &colSecondary,
                                       const std::string &iconName,
                                       double iconSize,
                                       bool accountForLightBleeding) {
  if (size <= 0.0)
    return;
  double v = std::clamp(std::isfinite(value) ? value : 0.0, 0.0, 1.0);
  double r = size * 0.5;
  double arcR = r - lineWidth * 0.5 - (accountForLightBleeding ? 0.5 : 0.0);

  p.save();
  p.beginLayer();
  p.clipRoundedRect({cx - r, cy - r, size, size}, CornerRadii::pill());

  // Track circle
  p.fillCircle(cx, cy, r, colSecondary);

  // Progress wedge + round stroke matching ShapePath in QML
  if (v > 0.001) {
    double startA = -0.5 * kPi;
    double endA = startA + v * 2.0 * kPi;
    if (v >= 0.999) {
      p.fillCircle(cx, cy, std::max(0.5, arcR), colPrimary);
      p.strokeCircle(cx, cy, std::max(0.5, arcR), colPrimary, lineWidth);
    } else {
      p.beginPath();
      p.moveTo(cx, cy);
      p.arc(cx, cy, std::max(0.5, arcR), startA, endA);
      p.closePath();
      p.fillPath(colPrimary);
      p.beginPath();
      p.moveTo(cx, cy);
      p.arc(cx, cy, std::max(0.5, arcR), startA, endA);
      p.closePath();
      p.strokePath(colPrimary, lineWidth, ltk::LineCap::Round,
                   ltk::LineJoin::Round);
    }
  }

  // Punch out MaterialSymbol with destination-out
  if (!iconName.empty()) {
    p.setDestinationOut(true);
    drawSymbol(p, iconName, iconSize, Color{1, 1, 1, 1}, cx, cy, 1.0, 600);
    p.setDestinationOut(false);
  }

  p.endLayer(1.0);
  p.restore();
}

void drawClippedProgressBar(ltk::Painter &p, double x, double y, double w,
                            double h, double value, const Color &highlightColor,
                            const Color &trackColor, const std::string &text,
                            bool showBolt, const std::string &fontFamily,
                            const std::string &iconFontFamily) {
  (void)iconFontFamily;
  if (w <= 0.0 || h <= 0.0)
    return;
  double v = std::clamp(std::isfinite(value) ? value : 0.0, 0.0, 1.0);
  double pillR = h * 0.5;

  p.save();
  p.beginLayer();
  p.clipRoundedRect({x, y, w, h}, CornerRadii::all(pillR));

  // Track
  p.fillRect({x, y, w, h}, trackColor);

  // Progress fill
  double fillW = w * v;
  if (fillW > 0.5)
    p.fillRoundedRect({x, y, fillW, h}, CornerRadii::all(2.0), highlightColor);

  // Knock out bolt + percentage text
  p.setDestinationOut(true);
  int weight = (text.size() > 2) ? 500 : 600;
  double fontSize = (showBolt || text.size() > 2) ? 11.5 : 12.5;
  UiTextOptions topts;
  topts.family = fontFamily;
  topts.sizePx = fontSize;
  topts.weight = weight;
  topts.width = 0;
  topts.align = Align::Center;
  topts.elideRight = false;

  Vec2 txtSize = measureUiText(&p, text, fontFamily, fontSize, weight, 0);
  double boltW = showBolt ? 6.5 : 0.0;
  double totalW = boltW + txtSize.x;
  double startX = x + (w - totalW) * 0.5;
  double cy = y + h * 0.5;

  if (showBolt)
    drawSymbol(p, "bolt", 10.5, Color{1, 1, 1, 1}, startX + 3.0, cy, 1.0, 600);
  drawUiText(p, text, Color{1, 1, 1, 1},
             Rect{startX + boltW, y, txtSize.x + 1.5, h}, topts);

  p.setDestinationOut(false);
  p.endLayer(1.0);
  p.restore();
}

void drawCircularProgress(ltk::Painter &p, double cx, double cy, double size,
                          double lineWidth, double value,
                          const Color &colPrimary, const Color &colTrack) {
  if (size <= 0.0)
    return;
  double v = std::clamp(std::isfinite(value) ? value : 0.0, 0.0, 1.0);
  double r = std::max(1.0, (size - lineWidth) * 0.5);
  p.strokeCircle(cx, cy, r, colTrack, lineWidth);
  if (v > 0.001) {
    p.strokeArc(cx, cy, r, -0.5 * kPi, -0.5 * kPi + v * 2.0 * kPi, colPrimary,
                lineWidth, ltk::LineCap::Round);
  }
}

// =========================================================================
// M3 Expressive Slider (StyledSlider.qml Configuration.M)
// =========================================================================

void drawM3Slider(ltk::Painter &p, const AppearancePalette &ap,
                  const M3SliderProps &props) {
  if (props.rect.w <= 10 || props.rect.h <= 10)
    return;
  double v = std::clamp(props.value, 0.0, 1.0);
  double cy = props.rect.y + props.rect.h * 0.5;
  double trackY = cy - props.trackHeight * 0.5;
  double handleW = props.pressed ? 1.5 : props.handleWidth;
  double effW = std::max(1.0, props.rect.w - props.handleMargins * 2.0);
  double handleCenterX = props.rect.x + props.handleMargins + v * effW;
  double gapHalf = handleW * 0.5 + props.handleMargins;

  std::vector<double> filtered;
  for (double dv : props.dividers) {
    if (std::abs(dv - v) * effW > gapHalf - props.dividerMargins && dv > 0.01 &&
        dv < 0.99) {
      filtered.push_back(dv);
    }
  }
  std::sort(filtered.begin(), filtered.end());

  // Left (highlighted) segments
  std::vector<double> leftPts = {0.0};
  for (double dv : filtered) {
    if (dv < v)
      leftPts.push_back(dv);
  }
  leftPts.push_back(v);
  for (size_t i = 0; i + 1 < leftPts.size(); ++i) {
    double lx =
        (i == 0) ? props.rect.x
                 : (props.rect.x + props.handleMargins + leftPts[i] * effW +
                    props.dividerMargins);
    double rx = (i + 1 == leftPts.size() - 1)
                    ? (handleCenterX - gapHalf)
                    : (props.rect.x + props.handleMargins +
                       leftPts[i + 1] * effW - props.dividerMargins);
    double sw = rx - lx;
    if (sw > 0.5) {
      double rL = (i == 0) ? props.trackRadius : props.unsharpenRadius;
      drawRoundedRectCorners(p, lx, trackY, sw, props.trackHeight, rL,
                             props.unsharpenRadius, props.unsharpenRadius, rL,
                             ap.colors.colPrimary.withAlpha(props.alpha));
    }
  }

  // Right (inactive) segments
  std::vector<double> rightPts = {v};
  for (double dv : filtered) {
    if (dv > v)
      rightPts.push_back(dv);
  }
  rightPts.push_back(1.0);
  for (size_t i = 0; i + 1 < rightPts.size(); ++i) {
    double lx = (i == 0)
                    ? (handleCenterX + gapHalf)
                    : (props.rect.x + props.handleMargins + rightPts[i] * effW +
                       props.dividerMargins);
    double rx = (i + 1 == rightPts.size() - 1)
                    ? (props.rect.x + props.rect.w)
                    : (props.rect.x + props.handleMargins +
                       rightPts[i + 1] * effW - props.dividerMargins);
    double sw = rx - lx;
    if (sw > 0.5) {
      double rR = (i + 1 == rightPts.size() - 1) ? props.trackRadius
                                                 : props.unsharpenRadius;
      drawRoundedRectCorners(
          p, lx, trackY, sw, props.trackHeight, props.unsharpenRadius, rR, rR,
          props.unsharpenRadius,
          ap.colors.colSecondaryContainer.withAlpha(props.alpha));
    }
  }

  // Stop indicator dots
  for (double sv : props.stopIndicators) {
    double dotX = props.rect.x + props.handleMargins + sv * effW;
    Color dc = (sv > v) ? ap.colors.colOnSecondaryContainer
                        : ap.colors.colOnPrimary;
    p.fillCircle(dotX, cy, props.trackDotSize * 0.5, dc.mulAlpha(props.alpha));
  }

  // Handle pill
  double hx = handleCenterX - handleW * 0.5;
  double hy = cy - props.handleHeight * 0.5;
  p.fillRoundedRect({hx, hy, handleW, props.handleHeight},
                    CornerRadii::all(handleW * 0.5),
                    ap.colors.colPrimary.withAlpha(props.alpha));

  // Primary icon
  if (!props.primarySymbol.empty()) {
    bool nearFull = (v >= 0.9);
    double iconX = nearFull ? (handleCenterX - 18.0)
                            : (props.rect.x + props.rect.w - 18.0);
    Color ic = nearFull ? ap.colors.colOnPrimary
                        : ap.colors.colOnSecondaryContainer;
    drawSymbol(p, props.primarySymbol, 20.0, ic.withAlpha(props.alpha), iconX,
               cy, 0.0);
  }

  // Secondary icon
  if (!props.secondarySymbol.empty() && props.secondaryLocation > 0.0) {
    double loc = props.secondaryLocation;
    bool nearIcon = (loc - v <= 0.1) &&
                    (loc - v > (handleW + 8.0 - 14.0) / effW);
    double iconX = nearIcon
                       ? (handleCenterX - 18.0)
                       : (props.rect.x + props.handleMargins + loc * effW -
                          18.0);
    Color ic = (v >= loc - 0.1) ? ap.colors.colOnPrimary
                                : ap.colors.colOnSecondaryContainer;
    drawSymbol(p, props.secondarySymbol, 20.0, ic.withAlpha(props.alpha), iconX,
               cy, 0.0);
  }
}

// =========================================================================
// Popups, Tooltips, Buttons, Tabs
// =========================================================================

void drawPopupCard(ltk::Painter &p, const AppearancePalette &ap,
                   const Rect &rect, double radius, const Color &bg,
                   double alpha) {
  if (rect.w <= 0.0 || rect.h <= 0.0 || alpha <= 0.001)
    return;
  CornerRadii rad = CornerRadii::all(radius);
  p.drawShadow(rect, rad, ap.colors.colShadow.mulAlpha(alpha), 9.0, 1.0);
  p.fillRoundedRect(rect, rad, bg.mulAlpha(alpha));
  p.strokeRoundedRect(rect, rad, ap.colors.colLayer0Border.mulAlpha(alpha), 1.0);
}

void drawStyledTooltip(ltk::Painter &p, const AppearancePalette &ap,
                       const std::string &text, double anchorCenterX,
                       double anchorY, bool belowAnchor, double maxWidth,
                       double alpha) {
  if (text.empty() || alpha <= 0.001)
    return;
  double padX = 10.0;
  double padY = 5.0;
  Vec2 sz = measureUiTextWrapped(text, ap.fontFamily.main, ap.fontSize.smaller,
                                 std::max(60.0, maxWidth - padX * 2.0), 450);
  double w = sz.x + padX * 2.0;
  double h = sz.y + padY * 2.0;
  double x = anchorCenterX - w * 0.5;
  double y = belowAnchor ? anchorY : (anchorY - h);

  p.fillRoundedRect({x, y, w, h}, CornerRadii::all(ap.rounding.verysmall),
                    ap.colors.colTooltip.withAlpha(alpha));
  UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.smaller;
  topts.weight = 450;
  topts.align = Align::Center;
  topts.wrap = true;
  topts.maxLines = 4;
  topts.alpha = alpha;
  drawUiText(p, text, ap.colors.colOnTooltip, Rect{x + padX, y + padY, sz.x, sz.y},
             topts);
}

void drawPopupHeaderRow(ltk::Painter &p, const AppearancePalette &ap, double x,
                        double y, double h, const std::string &icon,
                        const std::string &label) {
  double cy = y + h * 0.5;
  drawSymbol(p, icon, ap.fontSize.large, ap.colors.colOnSurfaceVariant,
             x + ap.fontSize.large * 0.5, cy, 0.0, 600);
  UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.normal;
  topts.weight = 600;
  topts.elideRight = false;
  drawUiText(p, label, ap.colors.colOnSurfaceVariant,
             Rect{x + ap.fontSize.large + 5.0, y, 400.0, h}, topts);
}

void drawPopupValueRow(ltk::Painter &p, const AppearancePalette &ap, double x,
                       double y, double w, double h, const std::string &icon,
                       const std::string &label, const std::string &value) {
  double cy = y + h * 0.5;
  drawSymbol(p, icon, ap.fontSize.large, ap.colors.colOnSurfaceVariant,
             x + ap.fontSize.large * 0.5, cy, 0.0);
  double lx = x + ap.fontSize.large + 4.0;
  double valW = value.empty()
                    ? 0.0
                    : measureUiText(&p, value, ap.fontFamily.main,
                                    ap.fontSize.small, 450)
                              .x +
                          8.0;
  UiTextOptions lopts;
  lopts.family = ap.fontFamily.main;
  lopts.sizePx = ap.fontSize.small;
  lopts.weight = 450;
  drawUiText(p, label, ap.colors.colOnSurfaceVariant,
             Rect{lx, y, std::max(10.0, w - (lx - x) - valW), h}, lopts);

  if (!value.empty()) {
    UiTextOptions vopts = lopts;
    vopts.align = Align::Right;
    vopts.elideRight = false;
    drawUiText(p, value, ap.colors.colOnSurfaceVariant,
               Rect{x + w - valW, y, valW, h}, vopts);
  }
}

void drawRippleButton(ltk::Painter &p, const Rect &rect, double radius,
                      const Color &bg, const Color &hoverBg,
                      const Color &activeBg, double hover, double press,
                      double alpha) {
  double h = std::clamp(hover, 0.0, 1.0);
  double pr = std::clamp(press, 0.0, 1.0);
  Color col = Color::mix(hoverBg, bg, h);
  col = Color::mix(activeBg, col, pr);
  col.a *= alpha;
  if (col.a > 0.001)
    p.fillRoundedRect(rect, CornerRadii::all(radius), col);
}

void drawToolbarTabBar(ltk::Painter &p, const AppearancePalette &ap,
                       const Rect &barRect,
                       const std::vector<TabBarItem> &items,
                       const std::vector<Rect> &itemRects, double indicatorX,
                       double indicatorW, int currentIndex,
                       const std::vector<double> &hovers, double alpha) {
  if (indicatorW > 1.0) {
    p.fillRoundedRect({indicatorX, barRect.y, indicatorW, barRect.h},
                      CornerRadii::all(barRect.h * 0.5),
                      ap.colors.colSecondaryContainer.withAlpha(alpha));
  }
  for (size_t i = 0; i < items.size() && i < itemRects.size(); ++i) {
    const auto &r = itemRects[i];
    bool isCur = (static_cast<int>(i) == currentIndex);
    double hov = (i < hovers.size()) ? hovers[i] : 0.0;
    if (!isCur && hov > 0.01) {
      p.fillRoundedRect(r, CornerRadii::all(r.h * 0.5),
                        ap.colors.colOnSurface.withAlpha(0.05 * hov * alpha));
    }
    double iconSize = 22.0;
    Vec2 ts = measureUiText(&p, items[i].label, ap.fontFamily.main,
                            ap.fontSize.small, 450);
    double contentW = iconSize + 6.0 + ts.x;
    double sx = r.x + (r.w - contentW) * 0.5;
    double cy = r.y + r.h * 0.5;
    Color fg = (isCur ? ap.colors.colOnSecondaryContainer
                      : ap.colors.colOnSurface)
                   .withAlpha(alpha);
    drawSymbol(p, items[i].icon, iconSize, fg, sx + iconSize * 0.5, cy,
               isCur ? 1.0 : 0.0);
    UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.small;
    topts.weight = 450;
    topts.elideRight = false;
    drawUiText(p, items[i].label, fg,
               Rect{sx + iconSize + 6.0, r.y, ts.x + 2.0, r.h}, topts);
  }
}

void drawSecondaryTabBar(ltk::Painter &p, const AppearancePalette &ap,
                         const Rect &barRect,
                         const std::vector<TabBarItem> &items,
                         double indicatorIdx1, double indicatorIdx2,
                         int currentIndex, const std::vector<double> &hovers,
                         double alpha) {
  if (items.empty())
    return;
  double tabW = barRect.w / static_cast<double>(items.size());

  drawDivider(p, barRect.x, barRect.y + barRect.h - 1.0, barRect.w, false,
              ap.colors.colOutlineVariant.withAlpha(alpha));

  double pad = 8.0;
  double leftIdx = std::min(indicatorIdx1, indicatorIdx2);
  double rightIdx = std::max(indicatorIdx1, indicatorIdx2);
  double ix = barRect.x + leftIdx * tabW + pad;
  double iw = std::max(4.0, (rightIdx + 1.0) * tabW - pad - (ix - barRect.x));
  drawRoundedRectCorners(p, ix, barRect.y + barRect.h - 3.0, iw, 3.0, 3.0, 3.0,
                         0.0, 0.0, ap.colors.colPrimary.withAlpha(alpha));

  for (size_t i = 0; i < items.size(); ++i) {
    Rect tr{barRect.x + i * tabW, barRect.y, tabW, barRect.h};
    bool isCur = (static_cast<int>(i) == currentIndex);
    double hov = (i < hovers.size()) ? hovers[i] : 0.0;
    if (!isCur && hov > 0.01) {
      p.fillRoundedRect({tr.x + 3.0, tr.y + 3.0, tr.w - 6.0, tr.h - 6.0},
                        CornerRadii::all(ap.rounding.normal),
                        ap.colors.colOnSurface.withAlpha(0.05 * hov * alpha));
    }
    Color fg = (isCur ? ap.colors.colPrimary : ap.colors.colOnSurfaceVariant)
                   .withAlpha(alpha);
    double iconSize = 18.0;
    Vec2 ts = measureUiText(&p, items[i].label, ap.fontFamily.main,
                            ap.fontSize.small, 450);
    double contentW = iconSize + 6.0 + ts.x;
    double sx = tr.x + (tr.w - contentW) * 0.5;
    double cy = tr.y + tr.h * 0.5;
    drawSymbol(p, items[i].icon, iconSize, fg, sx + iconSize * 0.5, cy,
               isCur ? 1.0 : 0.0);
    UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.small;
    topts.weight = 450;
    topts.elideRight = false;
    drawUiText(p, items[i].label, fg,
               Rect{sx + iconSize + 6.0, tr.y, ts.x + 2.0, tr.h}, topts);
  }
}

void drawDivider(ltk::Painter &p, double x, double y, double len, bool vertical,
                 const Color &color) {
  if (len <= 0.0 || color.a <= 0.001)
    return;
  if (vertical)
    p.fillRect({x, y, 1.0, len}, color);
  else
    p.fillRect({x, y, len, 1.0}, color);
}

void clearPrimitiveCaches() { ltk::Painter::clearCaches(); }

} // namespace lbar::ui
