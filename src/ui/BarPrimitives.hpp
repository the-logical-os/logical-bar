#pragma once

#include "core/Types.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace lbar::ui {

enum class CornerKind { TopLeft, TopRight, BottomLeft, BottomRight };
enum class Align { Left, Center, Right };

class HoverAnimSet {
public:
  void setHovered(int id, double nowMs);
  void setPressed(int id, bool pressed, double nowMs);
  void onPointerLeave(double nowMs);
  bool tick(double nowMs, bool active = true);
  bool running() const;
  double hover(int id) const;
  double press(int id) const;
  int hoveredId() const { return hoveredId_; }
  int pressedId() const { return pressedId_; }
  void eraseRange(int minId, int maxId = 0x7fffffff);
  void clear();

private:
  struct Entry {
    SpringValue hover{0.0};
    SpringValue press{0.0};
  };
  Entry &ensure(int id);
  std::unordered_map<int, Entry> map_;
  int hoveredId_ = 0;
  int pressedId_ = 0;
};

struct UiTextOptions {
  std::string family = "Google Sans Flex";
  double sizePx = 15.0;
  int weight = 450;
  int width = 100; // variable axis wdth (0 = omit)
  Align align = Align::Left;
  bool elideRight = true;
  bool elideMiddle = false;
  bool wrap = false;
  int maxLines = 1;
  double alpha = 1.0;
};

Vec2 measureUiText(const ltk::Painter *p, const std::string &text,
                   const std::string &family, double sizePx, int weight = 450,
                   int widthAxis = 100);
Vec2 measureUiTextWrapped(const std::string &text, const std::string &family,
                          double sizePx, double maxWidth, int weight = 450);

void drawUiText(ltk::Painter &p, const std::string &text, const Color &color,
                const Rect &box, const UiTextOptions &opts);

// Draws Material Symbols Rounded ligature centered at (cx, cy) with exact
// FILL, opsz, and wght variable axes matching MaterialSymbol.qml.
void drawSymbol(ltk::Painter &p, const std::string &name, double iconSizePx,
                const Color &color, double cx, double cy, double fill = 0.0,
                int weightOverride = -1, double rotationRad = 0.0);

void drawRoundedRectCorners(ltk::Painter &p, double x, double y, double w,
                            double h, double rTL, double rTR, double rBR,
                            double rBL, const Color &fill,
                            const Color &border = Color{0, 0, 0, 0},
                            double borderWidth = 0.0);

void drawDashedRoundedRect(ltk::Painter &p, const Rect &r, double radius,
                           const Color &fill, const Color &stroke,
                           double lineWidth = 1.0, double dashLen = 3.5,
                           double gapLen = 3.0);

// Exact RoundCorner.qml concave decorator wedge
void drawRoundCorner(ltk::Painter &p, double x, double y, double size,
                     CornerKind kind, const Color &color);

// Expressive Material 3 shapes matching MaterialShape.qml / material-shapes.js
enum class MaterialShapeKind {
  Ghostish,
  PixelCircle,
  Cookie7Sided,
  Clover4Leaf
};
void drawMaterialShape(ltk::Painter &p, MaterialShapeKind kind, double cx,
                       double cy, double size, const Color &fill,
                       double rotationRad = 0.0);

void drawExpressiveLoadingIndicator(ltk::Painter &p, double cx, double cy,
                                    double radius, uint64_t nowMs,
                                    const Color &containerColor,
                                    const Color &shapeColor,
                                    double alpha = 1.0);

// Exact ClippedFilledCircularProgress.qml (pie arc with punched-out icon mask)
void drawClippedFilledCircularProgress(ltk::Painter &p, double cx, double cy,
                                       double size, double lineWidth,
                                       double value, const Color &colPrimary,
                                       const Color &colSecondary,
                                       const std::string &iconName,
                                       double iconSize,
                                       bool accountForLightBleeding = true);

// Exact ClippedProgressBar.qml (OneUI 7 battery pill with punched-out bolt + %)
void drawClippedProgressBar(ltk::Painter &p, double x, double y, double w,
                            double h, double value, const Color &highlightColor,
                            const Color &trackColor, const std::string &text,
                            bool showBolt, const std::string &fontFamily,
                            const std::string &iconFontFamily);

// Ring progress for PomodoroTimer.qml
void drawCircularProgress(ltk::Painter &p, double cx, double cy, double size,
                          double lineWidth, double value,
                          const Color &colPrimary, const Color &colTrack);

// Exact StyledSlider.qml Configuration.M
struct M3SliderProps {
  Rect rect{};
  double value = 0.0; // normalized 0..1
  double trackHeight = 30.0;
  double trackRadius = 9.0;
  double unsharpenRadius = 2.0;
  double handleWidth = 3.0;
  double handleHeight = 39.0;
  double handleMargins = 4.0;
  double dividerMargins = 2.0;
  double trackDotSize = 3.0;
  bool pressed = false;
  std::string primarySymbol;
  std::string secondarySymbol;
  double secondaryLocation = -1.0; // e.g. 0.3 for brightness/gamma divider
  std::vector<double> stopIndicators;
  std::vector<double> dividers;
  double alpha = 1.0;
};
void drawM3Slider(ltk::Painter &p, const AppearancePalette &ap,
                  const M3SliderProps &props);

// Exact StyledPopup card (shadow + m3surfaceContainer + 1px colLayer0Border)
void drawPopupCard(ltk::Painter &p, const AppearancePalette &ap,
                   const Rect &rect, double radius, const Color &bg,
                   double alpha = 1.0);

void drawStyledTooltip(ltk::Painter &p, const AppearancePalette &ap,
                       const std::string &text, double anchorCenterX,
                       double anchorY, bool belowAnchor, double maxWidth,
                       double alpha = 1.0);

void drawPopupHeaderRow(ltk::Painter &p, const AppearancePalette &ap, double x,
                        double y, double h, const std::string &icon,
                        const std::string &label);

void drawPopupValueRow(ltk::Painter &p, const AppearancePalette &ap, double x,
                       double y, double w, double h, const std::string &icon,
                       const std::string &label, const std::string &value);

// Flat pill button matching RippleButton.qml
void drawRippleButton(ltk::Painter &p, const Rect &rect, double radius,
                      const Color &bg, const Color &hoverBg,
                      const Color &activeBg, double hover, double press,
                      double alpha = 1.0);

// Animated tab bar matching ToolbarTabBar.qml
struct TabBarItem {
  std::string icon;
  std::string label;
};
void drawToolbarTabBar(ltk::Painter &p, const AppearancePalette &ap,
                       const Rect &barRect,
                       const std::vector<TabBarItem> &items,
                       const std::vector<Rect> &itemRects, double indicatorX,
                       double indicatorW, int currentIndex,
                       const std::vector<double> &hovers, double alpha = 1.0);

// Animated underline tab bar matching SecondaryTabBar.qml
void drawSecondaryTabBar(ltk::Painter &p, const AppearancePalette &ap,
                         const Rect &barRect,
                         const std::vector<TabBarItem> &items,
                         double indicatorIdx1, double indicatorIdx2,
                         int currentIndex, const std::vector<double> &hovers,
                         double alpha = 1.0);

// Crisp horizontal/vertical divider
void drawDivider(ltk::Painter &p, double x, double y, double len, bool vertical,
                 const Color &color);

// Clear internal Painter caches
void clearPrimitiveCaches();

} // namespace lbar::ui
