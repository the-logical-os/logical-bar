#pragma once

#include "sidebar_right/SidebarRightRender.hpp"

#include "ui/BarPrimitives.hpp"

#include <logical-ui/LogicalUI.hpp>

#include <algorithm>
#include <cairo/cairo.h>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <string>

namespace lbar::sr::detail {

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

inline void pushHit(SidebarRightViewState &vs, SrHitKind kind, const Rect &r,
                    int index = -1, const std::string &strData = "",
                    int animId = 0) {
  vs.hits.push_back({kind, r, index, strData, animId});
}

inline Color stateBg(const Color &base, const Color &hov, const Color &act,
                     double h, double p) {
  Color c = Color::mix(hov, base, std::clamp(h, 0.0, 1.0));
  return Color::mix(act, c, std::clamp(p, 0.0, 1.0));
}

inline uint64_t hashCombine(uint64_t h, uint64_t v) {
  h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
  return h;
}

inline uint64_t hashStr(uint64_t h, const std::string &s) {
  for (unsigned char c : s) {
    h = (h ^ c) * 1099511628211ULL;
  }
  return hashCombine(h, s.size());
}

inline uint64_t hashDouble(uint64_t h, double v) {
  return hashCombine(h, static_cast<uint64_t>(std::llround(v * 100.0)));
}

inline uint64_t hashColor(uint64_t h, const Color &c) {
  uint64_t r = static_cast<uint64_t>(std::llround(c.r * 255.0)) & 0xFF;
  uint64_t g = static_cast<uint64_t>(std::llround(c.g * 255.0)) & 0xFF;
  uint64_t b = static_cast<uint64_t>(std::llround(c.b * 255.0)) & 0xFF;
  uint64_t a = static_cast<uint64_t>(std::llround(c.a * 255.0)) & 0xFF;
  return hashCombine(h, (r << 24) | (g << 16) | (b << 8) | a);
}

// SidebarRightRender.cpp
std::string formatTimeShort(int64_t timeMs, const std::tm &fallback);
std::string formatMmSs(int totalSec);
std::string formatStopwatchMmSs(int64_t centis);
std::string formatCentis(int64_t centis);
std::string formatLapDelta(int64_t deltaCs);
std::string formatMonthYear(int year, int month0);
int daysInMonth(int year, int month0);
int weekdayMondayZero(int year, int month0, int day);
void drawSwitchRow(cairo_t *cr, const AppearancePalette &ap, const Rect &r,
                   const std::string &icon, const std::string &label,
                   bool checked, double hov, double press);

// SidebarRightNotifications.cpp
void roundedRectCornersPath(cairo_t *cr, double x, double y, double w, double h,
                            double rTL, double rTR, double rBR, double rBL);
void drawRoundedThumbnail(cairo_t *cr, cairo_surface_t *surf, const Rect &r,
                          double radius, double alpha);
void drawCenterNotifications(cairo_t *cr, const BarServices &svc,
                             const Rect &area, SidebarRightViewState &vs,
                             double opacity, uint64_t nowMs);

// SidebarRightBottom.cpp
void drawBottomWidgetGroup(cairo_t *cr, const BarServices &svc,
                           const Rect &area, SidebarRightViewState &vs);

// SidebarRightDialogs.cpp
void getEffectiveScale(cairo_t *cr, double &sx, double &sy);
bool ensureCachedSurface(CachedCairoSurface &cache, double logicalW,
                         double logicalH, double sx, double sy);
uint64_t computeBackdropKey(const BarServices &svc, int winW, int winH,
                            double effSx, double effSy,
                            const SidebarRightViewState &vs);
void drawIndeterminateProgressBar(cairo_t *cr, const AppearancePalette &ap,
                                  double x, double y, double w, bool active,
                                  uint64_t nowMs, double alpha = 1.0);
void drawActiveDialog(cairo_t *cr, const BarServices &svc, const Rect &card,
                      SidebarRightViewState &vs, uint64_t nowMs, double effSx,
                      double effSy);

} // namespace lbar::sr::detail
