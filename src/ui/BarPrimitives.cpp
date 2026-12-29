#include "ui/BarPrimitives.hpp"

#include <pango/pangocairo.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <list>
#include <string_view>
#include <unordered_map>

namespace lbar::ui {

namespace {

inline double snapDevice(cairo_t *cr, double v) {
  cairo_matrix_t m;
  cairo_get_matrix(cr, &m);
  double sx = std::abs(m.xx);
  if (sx <= 1e-4)
    return v;
  return std::round(v * sx) / sx;
}

struct ScratchMeasureCtx {
  cairo_surface_t *surf = nullptr;
  cairo_t *cr = nullptr;
  PangoLayout *textLayout = nullptr;
  PangoLayout *symbolLayout = nullptr;

  cairo_t *get() {
    if (!cr) {
      surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
      if (surf && cairo_surface_status(surf) == CAIRO_STATUS_SUCCESS) {
        cr = cairo_create(surf);
      } else if (surf) {
        cairo_surface_destroy(surf);
        surf = nullptr;
      }
    }
    return cr;
  }

  void reset() {
    if (textLayout) {
      g_object_unref(textLayout);
      textLayout = nullptr;
    }
    if (symbolLayout) {
      g_object_unref(symbolLayout);
      symbolLayout = nullptr;
    }
    if (cr) {
      cairo_destroy(cr);
      cr = nullptr;
    }
    if (surf) {
      cairo_surface_destroy(surf);
      surf = nullptr;
    }
  }

  ~ScratchMeasureCtx() { reset(); }
};

ScratchMeasureCtx gScratchMeasure;

cairo_font_options_t *gFontOptsHintOn = nullptr;
cairo_font_options_t *gFontOptsHintOff = nullptr;

inline void configureCrispContext(cairo_t *cr, PangoContext *ctx, bool hintOn) {
  (void)cr;
  if (!ctx)
    return;
  cairo_font_options_t *&slot = hintOn ? gFontOptsHintOn : gFontOptsHintOff;
  if (!slot) {
    slot = cairo_font_options_create();
    cairo_font_options_set_antialias(slot, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(
        slot, hintOn ? CAIRO_HINT_STYLE_SLIGHT : CAIRO_HINT_STYLE_NONE);
    cairo_font_options_set_hint_metrics(
        slot, hintOn ? CAIRO_HINT_METRICS_ON : CAIRO_HINT_METRICS_OFF);
  }
  pango_cairo_context_set_font_options(ctx, slot);
}

// Pango/fontconfig cache a fontset + scaled glyphs per distinct CTM. Animated
// cairo_scale() therefore creates a new cached font per frame (unbounded
// growth). Snap uniform CTM scale to 1/32 steps about (ox, oy) so the set of
// matrices pango ever sees is small and bounded.
inline void quantizeCtmScale(cairo_t *cr, double ox, double oy) {
  cairo_matrix_t m;
  cairo_get_matrix(cr, &m);
  double s = std::hypot(m.xx, m.yx);
  if (s <= 1e-4)
    return;
  double q = std::max(1.0 / 32.0, std::round(s * 32.0) / 32.0);
  if (std::abs(q - s) < 1e-9)
    return;
  double k = q / s;
  cairo_translate(cr, ox, oy);
  cairo_scale(cr, k, k);
  cairo_translate(cr, -ox, -oy);
}

PangoLayout *acquireLayout(cairo_t *cr, bool hintOn) {
  if (!cr)
    return nullptr;
  PangoLayout *&slot =
      hintOn ? gScratchMeasure.textLayout : gScratchMeasure.symbolLayout;
  if (!slot) {
    slot = pango_cairo_create_layout(cr);
    if (!slot)
      return nullptr;
  }
  pango_cairo_update_layout(cr, slot);
  configureCrispContext(cr, pango_layout_get_context(slot), hintOn);
  pango_layout_set_attributes(slot, nullptr);
  pango_layout_set_width(slot, -1);
  pango_layout_set_height(slot, -1);
  pango_layout_set_ellipsize(slot, PANGO_ELLIPSIZE_NONE);
  pango_layout_set_wrap(slot, PANGO_WRAP_WORD_CHAR);
  pango_layout_set_alignment(slot, PANGO_ALIGN_LEFT);
  pango_layout_set_single_paragraph_mode(slot, FALSE);
  pango_layout_context_changed(slot);
  return slot;
}

bool isValidUtf8(std::string_view s) {
  const unsigned char *p = reinterpret_cast<const unsigned char *>(s.data());
  size_t n = s.size();
  size_t i = 0;
  while (i < n) {
    unsigned char c = p[i];
    if (c < 0x80) {
      ++i;
    } else if (c >= 0xC2 && c <= 0xDF) {
      if (i + 1 >= n || (p[i + 1] & 0xC0) != 0x80)
        return false;
      i += 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
      if (i + 2 >= n || (p[i + 1] & 0xC0) != 0x80 || (p[i + 2] & 0xC0) != 0x80)
        return false;
      if (c == 0xE0 && p[i + 1] < 0xA0)
        return false;
      if (c == 0xED && p[i + 1] >= 0xA0)
        return false;
      i += 3;
    } else if (c >= 0xF0 && c <= 0xF4) {
      if (i + 3 >= n || (p[i + 1] & 0xC0) != 0x80 ||
          (p[i + 2] & 0xC0) != 0x80 || (p[i + 3] & 0xC0) != 0x80)
        return false;
      if (c == 0xF0 && p[i + 1] < 0x90)
        return false;
      if (c == 0xF4 && p[i + 1] > 0x8F)
        return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

struct TextFontKey {
  std::string family;
  int sizeHalfPx = 0;
  int weight = 0;
  int widthAxis = 0;
};

struct TextFontKeyView {
  std::string_view family;
  int sizeHalfPx = 0;
  int weight = 0;
  int widthAxis = 0;
};

struct TextFontKeyEq {
  using is_transparent = void;
  bool operator()(const TextFontKey &a, const TextFontKey &b) const {
    return a.sizeHalfPx == b.sizeHalfPx && a.weight == b.weight &&
           a.widthAxis == b.widthAxis && a.family == b.family;
  }
  bool operator()(const TextFontKey &a, const TextFontKeyView &b) const {
    return a.sizeHalfPx == b.sizeHalfPx && a.weight == b.weight &&
           a.widthAxis == b.widthAxis && a.family == b.family;
  }
  bool operator()(const TextFontKeyView &a, const TextFontKey &b) const {
    return b.sizeHalfPx == a.sizeHalfPx && b.weight == a.weight &&
           b.widthAxis == a.widthAxis && b.family == a.family;
  }
};

struct TextFontKeyHash {
  using is_transparent = void;
  static size_t compute(std::string_view family, int sizeHalfPx, int weight,
                        int widthAxis) {
    size_t h = std::hash<std::string_view>{}(family);
    h ^= std::hash<int>{}(sizeHalfPx) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(weight) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(widthAxis) + 0x9e3779b9 + (h << 6) + (h >> 2);
    return h;
  }
  size_t operator()(const TextFontKey &k) const {
    return compute(k.family, k.sizeHalfPx, k.weight, k.widthAxis);
  }
  size_t operator()(const TextFontKeyView &k) const {
    return compute(k.family, k.sizeHalfPx, k.weight, k.widthAxis);
  }
};

struct SymbolFontKey {
  int sizeHalfPx = 0;
  int fillPct = 0;
  int wght = 0;
  bool operator==(const SymbolFontKey &o) const {
    return sizeHalfPx == o.sizeHalfPx && fillPct == o.fillPct && wght == o.wght;
  }
};

struct SymbolFontKeyHash {
  size_t operator()(const SymbolFontKey &k) const {
    size_t h = std::hash<int>{}(k.sizeHalfPx);
    h ^= std::hash<int>{}(k.fillPct) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(k.wght) + 0x9e3779b9 + (h << 6) + (h >> 2);
    return h;
  }
};

std::unordered_map<TextFontKey, PangoFontDescription *, TextFontKeyHash,
                   TextFontKeyEq>
    gTextFontCache;
std::unordered_map<SymbolFontKey, PangoFontDescription *, SymbolFontKeyHash>
    gSymbolFontCache;

PangoFontDescription *getTextFontDesc(const std::string &family, double sizePx,
                                      int weight, int widthAxis) {
  double clampedSize = std::max(1.0, sizePx);
  int sizeHalfPx = static_cast<int>(std::lround(clampedSize * 2.0));
  double qSizePx = sizeHalfPx * 0.5;
  bool isGsf = family.find("Google Sans Flex") != std::string::npos;
  int keyWeight =
      isGsf ? std::clamp(
                  static_cast<int>(std::lround((weight - 35) / 25.0)) * 25, 300,
                  900)
            : weight;
  TextFontKeyView view{family, sizeHalfPx, keyWeight, widthAxis};
  auto it = gTextFontCache.find(view);
  if (it != gTextFontCache.end())
    return it->second;

  PangoFontDescription *desc = pango_font_description_new();
  pango_font_description_set_family(desc, family.c_str());
  pango_font_description_set_absolute_size(desc, qSizePx * PANGO_SCALE);
  if (isGsf) {
    // Qt leaves Google Sans Flex at default opsz=18 and renders light-on-dark
    // ~35 weight units lighter than Cairo sRGB alpha blending. Pango 1.58
    // auto-sets opsz to point size (11..13), widening glyphs ~9%.
    pango_font_description_set_weight(desc, PANGO_WEIGHT_NORMAL);
    int effWght = keyWeight;
    char varBuf[96];
    if (widthAxis > 0) {
      std::snprintf(varBuf, sizeof(varBuf), "opsz=18,wght=%d,wdth=%d", effWght,
                    widthAxis);
    } else {
      std::snprintf(varBuf, sizeof(varBuf), "opsz=18,wght=%d", effWght);
    }
    pango_font_description_set_variations(desc, varBuf);
  } else {
    pango_font_description_set_weight(desc, static_cast<PangoWeight>(weight));
  }
  if (gTextFontCache.size() > 512) {
    for (auto &[k, d] : gTextFontCache)
      pango_font_description_free(d);
    gTextFontCache.clear();
  }
  gTextFontCache.emplace(TextFontKey{family, sizeHalfPx, keyWeight, widthAxis},
                         desc);
  return desc;
}

PangoFontDescription *getSymbolFontDesc(double iconSizePx, int fillPct,
                                        int wght) {
  int sizeHalfPx =
      static_cast<int>(std::lround(std::max(1.0, iconSizePx) * 2.0));
  double qSizePx = sizeHalfPx * 0.5;
  fillPct = std::clamp(fillPct, 0, 100);
  double qFill = fillPct / 100.0;
  SymbolFontKey key{sizeHalfPx, fillPct, wght};
  auto it = gSymbolFontCache.find(key);
  if (it != gSymbolFontCache.end())
    return it->second;

  PangoFontDescription *desc = pango_font_description_new();
  pango_font_description_set_family(desc, "Material Symbols Rounded");
  pango_font_description_set_absolute_size(desc, qSizePx * PANGO_SCALE);
  pango_font_description_set_weight(desc, PANGO_WEIGHT_NORMAL);
  char varBuf[96];
  std::snprintf(varBuf, sizeof(varBuf), "FILL=%.2f,opsz=%.1f,wght=%d", qFill,
                std::clamp(qSizePx, 20.0, 48.0), wght);
  pango_font_description_set_variations(desc, varBuf);
  if (gSymbolFontCache.size() > 1024) {
    for (auto &[k, d] : gSymbolFontCache)
      pango_font_description_free(d);
    gSymbolFontCache.clear();
  }
  gSymbolFontCache.emplace(key, desc);
  return desc;
}

void buildRoundedCornersPath(cairo_t *cr, double x, double y, double w,
                             double h, double rTL, double rTR, double rBR,
                             double rBL) {
  if (w <= 0 || h <= 0)
    return;
  double maxR = std::min(w, h) * 0.5;
  rTL = std::clamp(rTL, 0.0, maxR);
  rTR = std::clamp(rTR, 0.0, maxR);
  rBR = std::clamp(rBR, 0.0, maxR);
  rBL = std::clamp(rBL, 0.0, maxR);

  constexpr double kPi = 3.14159265358979323846;
  cairo_new_sub_path(cr);
  cairo_arc(cr, x + w - rTR, y + rTR, rTR, -0.5 * kPi, 0.0);
  cairo_arc(cr, x + w - rBR, y + h - rBR, rBR, 0.0, 0.5 * kPi);
  cairo_arc(cr, x + rBL, y + h - rBL, rBL, 0.5 * kPi, kPi);
  cairo_arc(cr, x + rTL, y + rTL, rTL, kPi, 1.5 * kPi);
  cairo_close_path(cr);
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
    ensure(hoveredId_)
        .hover.animateTo(1.0, motion::effectsFast(), nowMs);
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

namespace {

struct MeasureKey {
  std::string text;
  std::string family;
  int64_t sizeQ = 0;
  int weight = 0;
  int widthAxis = 0;
  int scaleQ = 32;
  bool operator==(const MeasureKey &o) const = default;
};

struct MeasureKeyHash {
  size_t operator()(const MeasureKey &k) const noexcept {
    size_t h = std::hash<std::string>{}(k.text);
    h ^= std::hash<std::string>{}(k.family) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int64_t>{}(k.sizeQ) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(k.weight) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(k.widthAxis) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(k.scaleQ) + 0x9e3779b9 + (h << 6) + (h >> 2);
    return h;
  }
};

constexpr size_t kMeasureCacheCap = 1024;
std::list<std::pair<MeasureKey, Vec2>> gMeasureLru;
std::unordered_map<MeasureKey,
                   std::list<std::pair<MeasureKey, Vec2>>::iterator,
                   MeasureKeyHash>
    gMeasureCache;

struct WrappedKey {
  std::string text;
  std::string family;
  int64_t sizeQ = 0;
  int64_t maxWQ = 0;
  int weight = 0;
  bool operator==(const WrappedKey &o) const = default;
};

struct WrappedKeyHash {
  size_t operator()(const WrappedKey &k) const noexcept {
    size_t h = std::hash<std::string>{}(k.text);
    h ^= std::hash<std::string>{}(k.family) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int64_t>{}(k.sizeQ) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int64_t>{}(k.maxWQ) + 0x9e3779b9 + (h << 6) + (h >> 2);
    h ^= std::hash<int>{}(k.weight) + 0x9e3779b9 + (h << 6) + (h >> 2);
    return h;
  }
};

std::unordered_map<WrappedKey, Vec2, WrappedKeyHash> gWrappedMeasureCache;

} // namespace

Vec2 measureUiText(cairo_t *cr, const std::string &text,
                   const std::string &family, double sizePx, int weight,
                   int widthAxis) {
  if (text.empty())
    return {0.0, 0.0};
  int scaleQ = 32;
  if (cr) {
    cairo_matrix_t m;
    cairo_get_matrix(cr, &m);
    double s = std::hypot(m.xx, m.yx);
    double q =
        (s > 1e-4) ? std::max(1.0 / 32.0, std::round(s * 32.0) / 32.0) : 1.0;
    scaleQ = static_cast<int>(std::llround(q * 32.0));
  }
  MeasureKey key{text, family,
                 static_cast<int64_t>(std::llround(sizePx * 100.0)), weight,
                 widthAxis, scaleQ};
  if (auto it = gMeasureCache.find(key); it != gMeasureCache.end()) {
    gMeasureLru.splice(gMeasureLru.begin(), gMeasureLru, it->second);
    return it->second->second;
  }
  cairo_t *useCr = cr ? cr : gScratchMeasure.get();
  if (!useCr)
    return {0.0, 0.0};
  std::string safeStorage;
  std::string_view safe = text;
  if (!isValidUtf8(text)) {
    safeStorage = lui::sanitizeUtf8(text);
    safe = safeStorage;
  }
  cairo_save(useCr);
  quantizeCtmScale(useCr, 0.0, 0.0);
  PangoLayout *layout = acquireLayout(useCr, true);
  if (!layout) {
    cairo_restore(useCr);
    return {0.0, 0.0};
  }
  pango_layout_set_font_description(
      layout, getTextFontDesc(family, sizePx, weight, widthAxis));
  pango_layout_set_text(layout, safe.data(), static_cast<int>(safe.size()));
  int w = 0, h = 0;
  pango_layout_get_pixel_size(layout, &w, &h);
  cairo_restore(useCr);
  Vec2 res{static_cast<double>(w), static_cast<double>(h)};
  if (gMeasureCache.size() >= kMeasureCacheCap) {
    gMeasureCache.erase(gMeasureLru.back().first);
    gMeasureLru.pop_back();
  }
  gMeasureLru.emplace_front(key, res);
  gMeasureCache.emplace(std::move(key), gMeasureLru.begin());
  return res;
}

Vec2 measureUiTextWrapped(const std::string &text, const std::string &family,
                          double sizePx, double maxWidth, int weight) {
  if (text.empty())
    return {0.0, 0.0};

  WrappedKey key{text, family, static_cast<int64_t>(std::llround(sizePx * 100.0)),
                 static_cast<int64_t>(std::llround(maxWidth * 100.0)), weight};
  if (auto it = gWrappedMeasureCache.find(key);
      it != gWrappedMeasureCache.end())
    return it->second;

  cairo_t *cr = gScratchMeasure.get();
  if (!cr)
    return {0.0, 0.0};
  std::string safeStorage;
  std::string_view safe = text;
  if (!isValidUtf8(text)) {
    safeStorage = lui::sanitizeUtf8(text);
    safe = safeStorage;
  }
  PangoLayout *layout = acquireLayout(cr, true);
  if (!layout)
    return {0.0, 0.0};
  pango_layout_set_font_description(layout,
                                    getTextFontDesc(family, sizePx, weight, 100));
  pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
  if (maxWidth > 0) {
    pango_layout_set_width(layout, static_cast<int>(maxWidth * PANGO_SCALE));
  }
  pango_layout_set_text(layout, safe.data(), static_cast<int>(safe.size()));
  int w = 0, h = 0;
  pango_layout_get_pixel_size(layout, &w, &h);
  Vec2 res{static_cast<double>(w), static_cast<double>(h)};
  if (gWrappedMeasureCache.size() >= 512)
    gWrappedMeasureCache.clear();
  gWrappedMeasureCache.emplace(std::move(key), res);
  return res;
}

void drawUiText(cairo_t *cr, const std::string &text, const Color &color,
                const Rect &box, const UiTextOptions &opts) {
  if (!cr || text.empty() || color.a * opts.alpha <= 0.001 || box.w <= 0.5)
    return;
  std::string safeStorage;
  std::string_view safe = text;
  if (!isValidUtf8(text)) {
    safeStorage = lui::sanitizeUtf8(text);
    safe = safeStorage;
  }

  cairo_save(cr);
  quantizeCtmScale(cr, box.x, box.y);
  PangoLayout *layout = acquireLayout(cr, true);
  if (!layout) {
    cairo_restore(cr);
    return;
  }
  pango_layout_set_font_description(
      layout, getTextFontDesc(opts.family, opts.sizePx, opts.weight, opts.width));

  if (opts.wrap) {
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_width(layout, static_cast<int>(box.w * PANGO_SCALE));
    if (opts.maxLines > 0) {
      pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
      pango_layout_set_height(layout, -opts.maxLines);
    }
  } else {
    pango_layout_set_single_paragraph_mode(layout, FALSE);
    pango_layout_set_width(layout, static_cast<int>(box.w * PANGO_SCALE));
    if (opts.elideMiddle)
      pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_MIDDLE);
    else if (opts.elideRight)
      pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    else
      pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_NONE);
  }

  if (opts.align == Align::Center)
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
  else if (opts.align == Align::Right)
    pango_layout_set_alignment(layout, PANGO_ALIGN_RIGHT);
  else
    pango_layout_set_alignment(layout, PANGO_ALIGN_LEFT);

  pango_layout_set_text(layout, safe.data(), static_cast<int>(safe.size()));

  int pw = 0, ph = 0;
  pango_layout_get_size(layout, &pw, &ph);
  double th = static_cast<double>(ph) / static_cast<double>(PANGO_SCALE);

  double dx = box.x;
  double dy = box.y;
  if (box.h > 0.0 && !opts.wrap) {
    dy = box.y + (box.h - th) * 0.5;
  }

  // Give 1px safety margin on clip horizontally to avoid clipping negative left
  // side-bearings (e.g. Google Sans Flex glyphs at 1x scale).
  if (box.h > 0.0) {
    cairo_rectangle(cr, box.x - 1.5, box.y - 2.0, box.w + 3.0, box.h + 4.0);
    cairo_clip(cr);
  }

  lui::setColor(cr, color, opts.alpha);
  cairo_move_to(cr, dx, dy);
  pango_cairo_show_layout(cr, layout);
  cairo_restore(cr);
}

void drawSymbol(cairo_t *cr, const std::string &name, double iconSizePx,
                const Color &color, double cx, double cy, double fill,
                int weightOverride, double rotationRad) {
  if (!cr || name.empty() || color.a <= 0.001 || iconSizePx <= 0.5)
    return;
  double clampedFill = std::clamp(fill, 0.0, 1.0);
  int fillPct = static_cast<int>(std::lround(clampedFill * 10.0)) * 10;
  double qFill = fillPct / 100.0;
  int wght = (weightOverride > 0)
                 ? static_cast<int>(std::lround(weightOverride / 25.0)) * 25
                 : static_cast<int>(std::round(360.0 + 180.0 * qFill));

  cairo_save(cr);
  quantizeCtmScale(cr, cx, cy);
  PangoLayout *layout = acquireLayout(cr, false);
  if (!layout) {
    cairo_restore(cr);
    return;
  }
  pango_layout_set_font_description(
      layout, getSymbolFontDesc(iconSizePx, fillPct, wght));

  pango_layout_set_text(layout, name.c_str(), static_cast<int>(name.size()));
  PangoRectangle ink{}, logical{};
  pango_layout_get_extents(layout, &ink, &logical);

  const double invScale = 1.0 / static_cast<double>(PANGO_SCALE);
  double lx = logical.x * invScale, lw = logical.width * invScale;
  double ly = logical.y * invScale, lh = logical.height * invScale;
  double ix = ink.x * invScale, iw = ink.width * invScale;
  double iy = ink.y * invScale, ih = ink.height * invScale;

  double drawX = -(lx + lw * 0.5);
  double drawY = -(ly + lh * 0.5);
  if (iw > 0.0 && ih > 0.0 && iw < lw * 2.0) {
    // Center on ink box for optical balance at subpixel precision
    drawX = -(ix + iw * 0.5);
    drawY = -(iy + ih * 0.5);
  }

  cairo_translate(cr, cx, cy);
  if (std::abs(rotationRad) > 1e-4)
    cairo_rotate(cr, rotationRad);
  lui::setColor(cr, color);
  cairo_move_to(cr, drawX, drawY);
  pango_cairo_show_layout(cr, layout);
  cairo_restore(cr);
}

// =========================================================================
// Shapes & Decorators
// =========================================================================

void drawRoundedRectCorners(cairo_t *cr, double x, double y, double w, double h,
                            double rTL, double rTR, double rBR, double rBL,
                            const Color &fill, const Color &border,
                            double borderWidth) {
  if (w <= 0 || h <= 0)
    return;
  cairo_save(cr);
  if (fill.a > 0.001) {
    buildRoundedCornersPath(cr, x, y, w, h, rTL, rTR, rBR, rBL);
    lui::setColor(cr, fill);
    cairo_fill(cr);
  }
  if (border.a > 0.001 && borderWidth > 0.0) {
    double ins = borderWidth * 0.5;
    buildRoundedCornersPath(cr, x + ins, y + ins, w - borderWidth,
                            h - borderWidth, std::max(0.0, rTL - ins),
                            std::max(0.0, rTR - ins), std::max(0.0, rBR - ins),
                            std::max(0.0, rBL - ins));
    lui::setColor(cr, border);
    cairo_set_line_width(cr, borderWidth);
    cairo_stroke(cr);
  }
  cairo_restore(cr);
}

void drawRoundCorner(cairo_t *cr, double x, double y, double size,
                     CornerKind kind, const Color &color) {
  if (size <= 0.0 || color.a <= 0.001)
    return;
  constexpr double kPi = 3.14159265358979323846;
  cairo_save(cr);
  cairo_translate(cr, x, y);
  cairo_new_path(cr);
  switch (kind) {
  case CornerKind::TopLeft:
    cairo_move_to(cr, 0.0, 0.0);
    cairo_line_to(cr, 0.0, size);
    cairo_arc(cr, size, size, size, kPi, 1.5 * kPi);
    cairo_close_path(cr);
    break;
  case CornerKind::TopRight:
    cairo_move_to(cr, size, 0.0);
    cairo_line_to(cr, 0.0, 0.0);
    cairo_arc(cr, 0.0, size, size, -0.5 * kPi, 0.0);
    cairo_close_path(cr);
    break;
  case CornerKind::BottomLeft:
    cairo_move_to(cr, 0.0, size);
    cairo_line_to(cr, size, size);
    cairo_arc(cr, size, 0.0, size, 0.5 * kPi, kPi);
    cairo_close_path(cr);
    break;
  case CornerKind::BottomRight:
    cairo_move_to(cr, size, size);
    cairo_line_to(cr, size, 0.0);
    cairo_arc(cr, 0.0, 0.0, size, 0.0, 0.5 * kPi);
    cairo_close_path(cr);
    break;
  }
  lui::setColor(cr, color);
  cairo_fill(cr);
  cairo_restore(cr);
}

void drawMaterialShape(cairo_t *cr, MaterialShapeKind kind, double cx,
                       double cy, double size, const Color &fill,
                       double rotationRad) {
  if (size <= 0.5 || fill.a <= 0.001)
    return;
  constexpr double kPi = 3.14159265358979323846;
  cairo_save(cr);
  cairo_translate(cr, cx, cy);
  if (std::abs(rotationRad) > 1e-4)
    cairo_rotate(cr, rotationRad);
  double r = size * 0.5;
  cairo_new_path(cr);

  switch (kind) {
  case MaterialShapeKind::PixelCircle: {
    // Exact stepped pixel circle from material-shapes.js lines 582-599 (reps=2)
    static const double kHalf[][2] = {
        {1.000, 0.704}, {0.926, 0.704}, {0.926, 0.852}, {0.843, 0.852},
        {0.843, 0.935}, {0.704, 0.935}, {0.704, 1.000}, {0.296, 1.000},
        {0.296, 0.935}, {0.157, 0.935}, {0.157, 0.852}, {0.074, 0.852},
        {0.074, 0.704}, {0.000, 0.704}, {0.000, 0.296}, {0.074, 0.296},
        {0.074, 0.148}, {0.157, 0.148}, {0.157, 0.065}, {0.296, 0.065},
        {0.296, 0.000}, {0.704, 0.000}, {0.704, 0.065}, {0.843, 0.065},
        {0.843, 0.148}, {0.926, 0.148}, {0.926, 0.296}, {1.000, 0.296},
    };
    for (size_t i = 0; i < sizeof(kHalf) / sizeof(kHalf[0]); ++i) {
      double px = (kHalf[i][0] - 0.5) * size;
      double py = (kHalf[i][1] - 0.5) * size;
      if (i == 0)
        cairo_move_to(cr, px, py);
      else
        cairo_line_to(cr, px, py);
    }
    cairo_close_path(cr);
    break;
  }
  case MaterialShapeKind::Ghostish: {
    // Domed top arch + softly scalloped bottom matching material-shapes.js
    cairo_arc(cr, 0.0, -r * 0.04, r * 0.92, kPi, 2.0 * kPi);
    cairo_line_to(cr, r * 0.92, r * 0.72);
    cairo_curve_to(cr, r * 0.92, r * 0.98, r * 0.56, r * 1.00, r * 0.34,
                   r * 0.84);
    cairo_curve_to(cr, r * 0.16, r * 0.70, -r * 0.16, r * 0.70, -r * 0.34,
                   r * 0.84);
    cairo_curve_to(cr, -r * 0.56, r * 1.00, -r * 0.92, r * 0.98, -r * 0.92,
                   r * 0.72);
    cairo_close_path(cr);
    break;
  }
  case MaterialShapeKind::Cookie7Sided: {
    // Smooth 7-lobed rounded cookie matching star(7, 1, 0.75, cornerRound50)
    const int kSteps = 140;
    for (int i = 0; i <= kSteps; ++i) {
      double t = (2.0 * kPi * i) / kSteps - 0.5 * kPi;
      double rad = r * (0.875 + 0.115 * std::cos(7.0 * t));
      double px = rad * std::cos(t);
      double py = rad * std::sin(t);
      if (i == 0)
        cairo_move_to(cr, px, py);
      else
        cairo_line_to(cr, px, py);
    }
    cairo_close_path(cr);
    break;
  }
  case MaterialShapeKind::Clover4Leaf: {
    const int kSteps = 128;
    for (int i = 0; i <= kSteps; ++i) {
      double t = (2.0 * kPi * i) / kSteps + 0.25 * kPi;
      double rad = r * (0.82 + 0.18 * std::cos(4.0 * t));
      double px = rad * std::cos(t);
      double py = rad * std::sin(t);
      if (i == 0)
        cairo_move_to(cr, px, py);
      else
        cairo_line_to(cr, px, py);
    }
    cairo_close_path(cr);
    break;
  }
  }

  lui::setColor(cr, fill);
  cairo_fill(cr);
  cairo_restore(cr);
}

void drawClippedFilledCircularProgress(cairo_t *cr, double cx, double cy,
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
  constexpr double kPi = 3.14159265358979323846;

  // Reuse a scratch surface instead of cairo_push_group so we don't allocate a
  // temporary Pixman surface on every frame for the DEST_OUT icon punch-out.
  cairo_matrix_t ctm{};
  cairo_get_matrix(cr, &ctm);
  double sx = std::max(1.0, std::hypot(ctm.xx, ctm.yx));
  double sy = std::max(1.0, std::hypot(ctm.xy, ctm.yy));
  double pad = r + std::max(2.0, lineWidth);
  int reqW = static_cast<int>(std::ceil((pad * 2.0) * sx));
  int reqH = static_cast<int>(std::ceil((pad * 2.0) * sy));

  struct ScratchGroup {
    cairo_surface_t *surface = nullptr;
    int w = 0;
    int h = 0;
    ~ScratchGroup() {
      if (surface)
        cairo_surface_destroy(surface);
    }
  };
  static ScratchGroup sScratch;
  if (!sScratch.surface || sScratch.w < reqW || sScratch.h < reqH) {
    if (sScratch.surface)
      cairo_surface_destroy(sScratch.surface);
    sScratch.w = std::max(reqW, sScratch.w);
    sScratch.h = std::max(reqH, sScratch.h);
    sScratch.surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                  sScratch.w, sScratch.h);
  }
  cairo_surface_set_device_scale(sScratch.surface, sx, sy);
  cairo_t *gcr = cairo_create(sScratch.surface);
  cairo_set_operator(gcr, CAIRO_OPERATOR_CLEAR);
  cairo_paint(gcr);
  cairo_set_operator(gcr, CAIRO_OPERATOR_OVER);

  // Clip to full circle
  cairo_new_path(gcr);
  cairo_arc(gcr, pad, pad, r, 0.0, 2.0 * kPi);
  cairo_clip(gcr);

  // Track circle
  lui::setColor(gcr, colSecondary);
  cairo_new_path(gcr);
  cairo_arc(gcr, pad, pad, r, 0.0, 2.0 * kPi);
  cairo_fill(gcr);

  // Progress wedge + round stroke matching ShapePath in QML
  if (v > 0.001) {
    double startA = -0.5 * kPi;
    double endA = startA + v * 2.0 * kPi;
    cairo_new_path(gcr);
    if (v >= 0.999) {
      cairo_arc(gcr, pad, pad, std::max(0.5, arcR), 0.0, 2.0 * kPi);
    } else {
      cairo_move_to(gcr, pad, pad);
      cairo_arc(gcr, pad, pad, std::max(0.5, arcR), startA, endA);
      cairo_close_path(gcr);
    }
    lui::setColor(gcr, colPrimary);
    cairo_fill_preserve(gcr);
    cairo_set_line_width(gcr, lineWidth);
    cairo_set_line_cap(gcr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(gcr, CAIRO_LINE_JOIN_ROUND);
    cairo_stroke(gcr);
  }

  // Punch out MaterialSymbol with DEST_OUT
  if (!iconName.empty()) {
    cairo_set_operator(gcr, CAIRO_OPERATOR_DEST_OUT);
    drawSymbol(gcr, iconName, iconSize, Color{1, 1, 1, 1}, pad, pad, 1.0, 600);
  }

  cairo_destroy(gcr);
  cairo_surface_flush(sScratch.surface);

  cairo_save(cr);
  cairo_set_source_surface(cr, sScratch.surface, cx - pad, cy - pad);
  cairo_rectangle(cr, cx - pad, cy - pad, pad * 2.0, pad * 2.0);
  cairo_fill(cr);
  cairo_restore(cr);
}

void drawClippedProgressBar(cairo_t *cr, double x, double y, double w, double h,
                            double value, const Color &highlightColor,
                            const Color &trackColor, const std::string &text,
                            bool showBolt, const std::string &fontFamily,
                            const std::string &iconFontFamily) {
  (void)iconFontFamily;
  if (w <= 0 || h <= 0)
    return;
  double v = std::clamp(std::isfinite(value) ? value : 0.0, 0.0, 1.0);
  double pillR = h * 0.5;

  cairo_save(cr);
  cairo_push_group(cr);

  // Clip to outer pill
  lui::roundedRectPath(cr, x, y, w, h, pillR);
  cairo_clip(cr);

  // Track
  lui::setColor(cr, trackColor);
  cairo_rectangle(cr, x, y, w, h);
  cairo_fill(cr);

  // Progress fill
  double fillW = w * v;
  if (fillW > 0.5) {
    lui::roundedRectPath(cr, x, y, fillW, h, 2.0);
    lui::setColor(cr, highlightColor);
    cairo_fill(cr);
  }

  // Knock out bolt + percentage text
  cairo_set_operator(cr, CAIRO_OPERATOR_DEST_OUT);
  int weight = (text.size() > 2) ? 500 : 600;
  double fontSize = (showBolt || text.size() > 2) ? 11.5 : 12.5;
  UiTextOptions topts;
  topts.family = fontFamily;
  topts.sizePx = fontSize;
  topts.weight = weight;
  topts.width = 0;
  topts.align = Align::Center;
  topts.elideRight = false;

  Vec2 txtSize = measureUiText(cr, text, fontFamily, fontSize, weight, 0);
  double boltW = showBolt ? 6.5 : 0.0;
  double totalW = boltW + txtSize.x;
  double startX = x + (w - totalW) * 0.5;
  double cy = y + h * 0.5;

  if (showBolt) {
    drawSymbol(cr, "bolt", 10.5, Color{1, 1, 1, 1}, startX + 3.0, cy, 1.0, 600);
  }
  drawUiText(cr, text, Color{1, 1, 1, 1},
             Rect{startX + boltW, y, txtSize.x + 1.5, h}, topts);

  cairo_pop_group_to_source(cr);
  cairo_paint(cr);
  cairo_restore(cr);
}

void drawCircularProgress(cairo_t *cr, double cx, double cy, double size,
                          double lineWidth, double value,
                          const Color &colPrimary, const Color &colTrack) {
  if (size <= 0.0)
    return;
  double v = std::clamp(std::isfinite(value) ? value : 0.0, 0.0, 1.0);
  double r = std::max(1.0, (size - lineWidth) * 0.5);
  constexpr double kPi = 3.14159265358979323846;

  cairo_save(cr);
  cairo_set_line_width(cr, lineWidth);
  cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);

  cairo_new_path(cr);
  cairo_arc(cr, cx, cy, r, 0.0, 2.0 * kPi);
  lui::setColor(cr, colTrack);
  cairo_stroke(cr);

  if (v > 0.001) {
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r, -0.5 * kPi, -0.5 * kPi + v * 2.0 * kPi);
    lui::setColor(cr, colPrimary);
    cairo_stroke(cr);
  }
  cairo_restore(cr);
}

// =========================================================================
// M3 Expressive Slider (StyledSlider.qml Configuration.M)
// =========================================================================

void drawM3Slider(cairo_t *cr, const AppearancePalette &ap,
                  const M3SliderProps &props) {
  if (props.rect.w <= 10 || props.rect.h <= 10)
    return;
  double v = std::clamp(props.value, 0.0, 1.0);
  double cy = props.rect.y + props.rect.h * 0.5;
  double trackY = cy - props.trackHeight * 0.5;
  double handleW = props.pressed ? 1.5 : props.handleWidth;
  double effW =
      std::max(1.0, props.rect.w - props.handleMargins * 2.0);
  double handleCenterX = props.rect.x + props.handleMargins + v * effW;
  double gapHalf = handleW * 0.5 + props.handleMargins;

  // Build split points from dividers
  std::vector<double> filtered;
  for (double dv : props.dividers) {
    if (std::abs(dv - v) * effW > gapHalf - props.dividerMargins &&
        dv > 0.01 && dv < 0.99) {
      filtered.push_back(dv);
    }
  }
  std::sort(filtered.begin(), filtered.end());

  cairo_save(cr);
  // Left (highlighted) segments
  std::vector<double> leftPts = {0.0};
  for (double dv : filtered) {
    if (dv < v)
      leftPts.push_back(dv);
  }
  leftPts.push_back(v);
  for (size_t i = 0; i + 1 < leftPts.size(); ++i) {
    double lx =
        (i == 0)
            ? props.rect.x
            : (props.rect.x + props.handleMargins + leftPts[i] * effW +
               props.dividerMargins);
    double rx = (i + 1 == leftPts.size() - 1)
                    ? (handleCenterX - gapHalf)
                    : (props.rect.x + props.handleMargins +
                       leftPts[i + 1] * effW - props.dividerMargins);
    double sw = rx - lx;
    if (sw > 0.5) {
      double rL = (i == 0) ? props.trackRadius : props.unsharpenRadius;
      drawRoundedRectCorners(cr, lx, trackY, sw, props.trackHeight, rL,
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
          cr, lx, trackY, sw, props.trackHeight, props.unsharpenRadius, rR, rR,
          props.unsharpenRadius,
          ap.colors.colSecondaryContainer.withAlpha(props.alpha));
    }
  }

  // Stop indicator dots
  for (double sv : props.stopIndicators) {
    double dotX = props.rect.x + props.handleMargins + sv * effW;
    Color dc = (sv > v) ? ap.colors.colOnSecondaryContainer
                        : ap.colors.colOnPrimary;
    cairo_new_path(cr);
    cairo_arc(cr, dotX, cy, props.trackDotSize * 0.5, 0.0, 2.0 * 3.14159265359);
    lui::setColor(cr, dc, props.alpha);
    cairo_fill(cr);
  }

  // Handle pill
  double hx = handleCenterX - handleW * 0.5;
  double hy = cy - props.handleHeight * 0.5;
  lui::drawRoundedRect(cr, hx, hy, handleW, props.handleHeight, handleW * 0.5,
                       ap.colors.colPrimary.withAlpha(props.alpha));

  // Primary icon (right end or carried left of handle if >= 0.9)
  if (!props.primarySymbol.empty()) {
    bool nearFull = (v >= 0.9);
    double iconX = nearFull ? (handleCenterX - 18.0)
                            : (props.rect.x + props.rect.w - 18.0);
    Color ic = nearFull ? ap.colors.colOnPrimary
                        : ap.colors.colOnSecondaryContainer;
    drawSymbol(cr, props.primarySymbol, 20.0, ic.withAlpha(props.alpha), iconX,
               cy, 0.0);
  }

  // Secondary icon (e.g. gamma/brightness split at 0.3)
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
    drawSymbol(cr, props.secondarySymbol, 20.0, ic.withAlpha(props.alpha),
               iconX, cy, 0.0);
  }

  cairo_restore(cr);
}

// =========================================================================
// Popups, Tooltips, Buttons, Tabs
// =========================================================================

void drawPopupCard(cairo_t *cr, const AppearancePalette &ap, const Rect &rect,
                   double radius, const Color &bg, double alpha) {
  if (rect.w <= 0 || rect.h <= 0 || alpha <= 0.001)
    return;
  cairo_save(cr);
  lui::drawSoftShadow(cr, rect.x, rect.y, rect.w, rect.h, radius,
                      ap.colors.colShadow.withAlpha(ap.colors.colShadow.a *
                                                    alpha),
                      9.0, 1.0);
  lui::drawRoundedRect(
      cr, rect.x, rect.y, rect.w, rect.h, radius, bg.withAlpha(bg.a * alpha),
      ap.colors.colLayer0Border.withAlpha(ap.colors.colLayer0Border.a * alpha),
      1.0);
  cairo_restore(cr);
}

void drawStyledTooltip(cairo_t *cr, const AppearancePalette &ap,
                       const std::string &text, double anchorCenterX,
                       double anchorY, bool belowAnchor, double maxWidth,
                       double alpha) {
  if (text.empty() || alpha <= 0.001)
    return;
  cairo_save(cr);
  double padX = 10.0;
  double padY = 5.0;
  Vec2 sz = measureUiTextWrapped(text, ap.fontFamily.main, ap.fontSize.smaller,
                                 std::max(60.0, maxWidth - padX * 2.0), 450);
  double w = sz.x + padX * 2.0;
  double h = sz.y + padY * 2.0;
  double x = anchorCenterX - w * 0.5;
  double y = belowAnchor ? anchorY : (anchorY - h);

  lui::drawRoundedRect(cr, x, y, w, h, ap.rounding.verysmall,
                       ap.colors.colTooltip.withAlpha(alpha));
  UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.smaller;
  topts.weight = 450;
  topts.align = Align::Center;
  topts.wrap = true;
  topts.maxLines = 4;
  topts.alpha = alpha;
  drawUiText(cr, text, ap.colors.colOnTooltip,
             Rect{x + padX, y + padY, sz.x, sz.y}, topts);
  cairo_restore(cr);
}

void drawPopupHeaderRow(cairo_t *cr, const AppearancePalette &ap, double x,
                        double y, double h, const std::string &icon,
                        const std::string &label) {
  double cy = y + h * 0.5;
  drawSymbol(cr, icon, ap.fontSize.large, ap.colors.colOnSurfaceVariant,
             x + ap.fontSize.large * 0.5, cy, 0.0, 600);
  UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.normal;
  topts.weight = 600;
  topts.elideRight = false;
  drawUiText(cr, label, ap.colors.colOnSurfaceVariant,
             Rect{x + ap.fontSize.large + 5.0, y, 400.0, h}, topts);
}

void drawPopupValueRow(cairo_t *cr, const AppearancePalette &ap, double x,
                       double y, double w, double h, const std::string &icon,
                       const std::string &label, const std::string &value) {
  double cy = y + h * 0.5;
  drawSymbol(cr, icon, ap.fontSize.large, ap.colors.colOnSurfaceVariant,
             x + ap.fontSize.large * 0.5, cy, 0.0);
  double lx = x + ap.fontSize.large + 4.0;
  double valW = value.empty()
                    ? 0.0
                    : measureUiText(cr, value, ap.fontFamily.main,
                                    ap.fontSize.small, 450)
                          .x +
                          8.0;
  UiTextOptions lopts;
  lopts.family = ap.fontFamily.main;
  lopts.sizePx = ap.fontSize.small;
  lopts.weight = 450;
  drawUiText(cr, label, ap.colors.colOnSurfaceVariant,
             Rect{lx, y, std::max(10.0, w - (lx - x) - valW), h}, lopts);

  if (!value.empty()) {
    UiTextOptions vopts = lopts;
    vopts.align = Align::Right;
    vopts.elideRight = false;
    drawUiText(cr, value, ap.colors.colOnSurfaceVariant,
               Rect{x + w - valW, y, valW, h}, vopts);
  }
}

void drawRippleButton(cairo_t *cr, const Rect &rect, double radius,
                      const Color &bg, const Color &hoverBg,
                      const Color &activeBg, double hover, double press,
                      double alpha) {
  double h = std::clamp(hover, 0.0, 1.0);
  double p = std::clamp(press, 0.0, 1.0);
  Color col = Color::mix(hoverBg, bg, h);
  col = Color::mix(activeBg, col, p);
  col.a *= alpha;
  if (col.a > 0.001) {
    lui::drawRoundedRect(cr, rect.x, rect.y, rect.w, rect.h, radius, col);
  }
}

void drawToolbarTabBar(cairo_t *cr, const AppearancePalette &ap,
                       const Rect &barRect,
                       const std::vector<TabBarItem> &items,
                       const std::vector<Rect> &itemRects, double indicatorX,
                       double indicatorW, int currentIndex,
                       const std::vector<double> &hovers, double alpha) {
  // Active sliding pill behind text
  if (indicatorW > 1.0) {
    lui::drawRoundedRect(
        cr, indicatorX, barRect.y, indicatorW, barRect.h, barRect.h * 0.5,
        ap.colors.colSecondaryContainer.withAlpha(alpha));
  }
  for (size_t i = 0; i < items.size() && i < itemRects.size(); ++i) {
    const auto &r = itemRects[i];
    bool isCur = (static_cast<int>(i) == currentIndex);
    double hov = (i < hovers.size()) ? hovers[i] : 0.0;
    if (!isCur && hov > 0.01) {
      lui::drawRoundedRect(
          cr, r.x, r.y, r.w, r.h, r.h * 0.5,
          ap.colors.colOnSurface.withAlpha(0.05 * hov * alpha));
    }
    double iconSize = 22.0;
    Vec2 ts = measureUiText(cr, items[i].label, ap.fontFamily.main,
                            ap.fontSize.small, 450);
    double contentW = iconSize + 6.0 + ts.x;
    double sx = r.x + (r.w - contentW) * 0.5;
    double cy = r.y + r.h * 0.5;
    Color fg = (isCur ? ap.colors.colOnSecondaryContainer
                      : ap.colors.colOnSurface)
                   .withAlpha(alpha);
    drawSymbol(cr, items[i].icon, iconSize, fg, sx + iconSize * 0.5, cy,
               isCur ? 1.0 : 0.0);
    UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.small;
    topts.weight = 450;
    topts.elideRight = false;
    drawUiText(cr, items[i].label, fg,
               Rect{sx + iconSize + 6.0, r.y, ts.x + 2.0, r.h}, topts);
  }
}

void drawSecondaryTabBar(cairo_t *cr, const AppearancePalette &ap,
                         const Rect &barRect,
                         const std::vector<TabBarItem> &items,
                         double indicatorIdx1, double indicatorIdx2,
                         int currentIndex, const std::vector<double> &hovers,
                         double alpha) {
  if (items.empty())
    return;
  double tabW = barRect.w / static_cast<double>(items.size());

  // Bottom border
  drawDivider(cr, barRect.x, barRect.y + barRect.h - 1.0, barRect.w, false,
              ap.colors.colOutlineVariant.withAlpha(alpha));

  // Sliding underline indicator
  double pad = 8.0;
  double leftIdx = std::min(indicatorIdx1, indicatorIdx2);
  double rightIdx = std::max(indicatorIdx1, indicatorIdx2);
  double ix = barRect.x + leftIdx * tabW + pad;
  double iw = std::max(4.0, (rightIdx + 1.0) * tabW - pad - (ix - barRect.x));
  drawRoundedRectCorners(cr, ix, barRect.y + barRect.h - 3.0, iw, 3.0, 3.0, 3.0,
                         0.0, 0.0, ap.colors.colPrimary.withAlpha(alpha));

  for (size_t i = 0; i < items.size(); ++i) {
    Rect tr{barRect.x + i * tabW, barRect.y, tabW, barRect.h};
    bool isCur = (static_cast<int>(i) == currentIndex);
    double hov = (i < hovers.size()) ? hovers[i] : 0.0;
    if (!isCur && hov > 0.01) {
      lui::drawRoundedRect(
          cr, tr.x + 3.0, tr.y + 3.0, tr.w - 6.0, tr.h - 6.0,
          ap.rounding.normal,
          ap.colors.colOnSurface.withAlpha(0.05 * hov * alpha));
    }
    Color fg = (isCur ? ap.colors.colPrimary : ap.colors.colOnSurfaceVariant)
                   .withAlpha(alpha);
    double iconSize = 18.0;
    Vec2 ts = measureUiText(cr, items[i].label, ap.fontFamily.main,
                            ap.fontSize.small, 450);
    double contentW = iconSize + 6.0 + ts.x;
    double sx = tr.x + (tr.w - contentW) * 0.5;
    double cy = tr.y + tr.h * 0.5;
    drawSymbol(cr, items[i].icon, iconSize, fg, sx + iconSize * 0.5, cy,
               isCur ? 1.0 : 0.0);
    UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.small;
    topts.weight = 450;
    topts.elideRight = false;
    drawUiText(cr, items[i].label, fg,
               Rect{sx + iconSize + 6.0, tr.y, ts.x + 2.0, tr.h}, topts);
  }
}

void drawDivider(cairo_t *cr, double x, double y, double len, bool vertical,
                 const Color &color) {
  if (len <= 0 || color.a <= 0.001)
    return;
  cairo_save(cr);
  lui::setColor(cr, color);
  if (vertical)
    cairo_rectangle(cr, snapDevice(cr, x), y, 1.0, len);
  else
    cairo_rectangle(cr, x, snapDevice(cr, y), len, 1.0);
  cairo_fill(cr);
  cairo_restore(cr);
}

void clearPrimitiveCaches() {
  gMeasureCache.clear();
  gMeasureLru.clear();
  gWrappedMeasureCache.clear();
  for (auto &[k, d] : gTextFontCache)
    pango_font_description_free(d);
  gTextFontCache.clear();
  for (auto &[k, d] : gSymbolFontCache)
    pango_font_description_free(d);
  gSymbolFontCache.clear();
  if (gFontOptsHintOn) {
    cairo_font_options_destroy(gFontOptsHintOn);
    gFontOptsHintOn = nullptr;
  }
  if (gFontOptsHintOff) {
    cairo_font_options_destroy(gFontOptsHintOff);
    gFontOptsHintOff = nullptr;
  }
  gScratchMeasure.reset();
  lui::clearRenderCaches();
}

} // namespace lbar::ui
