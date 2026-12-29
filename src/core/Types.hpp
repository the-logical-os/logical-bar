#pragma once

#include <logical-toolkit/Toolkit.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

namespace lbar {

using ltk::AnimValue;
using ltk::Color;
using ltk::CornerRadii;
using ltk::EasingType;
using ltk::Rect;
using ltk::SpringSpec;
using ltk::SpringValue;
using ltk::Vec2;

struct MaterialColors {
  bool darkmode = true;
  Color m3background{};
  Color m3onBackground{};
  Color m3surface{};
  Color m3surfaceBright{};
  Color m3surfaceContainerLowest{};
  Color m3surfaceContainerLow{};
  Color m3surfaceContainer{};
  Color m3surfaceContainerHigh{};
  Color m3surfaceContainerHighest{};
  Color m3onSurface{};
  Color m3onSurfaceVariant{};
  Color m3inverseSurface{};
  Color m3inverseOnSurface{};
  Color m3outline{};
  Color m3outlineVariant{};
  Color m3shadow{};
  Color m3primary{};
  Color m3onPrimary{};
  Color m3primaryContainer{};
  Color m3onPrimaryContainer{};
  Color m3secondary{};
  Color m3onSecondary{};
  Color m3secondaryContainer{};
  Color m3onSecondaryContainer{};
  Color m3tertiary{};
  Color m3onTertiary{};
  Color m3tertiaryContainer{};
  Color m3onTertiaryContainer{};
  Color m3error{};
  Color m3onError{};
  Color m3errorContainer{};
  Color m3onErrorContainer{};
};

// Material 3 Expressive motion physics tokens (mass = 1.0)
namespace motion {
inline constexpr SpringSpec spatialFast() {
  return SpringSpec::SpatialFast(); // k=800, zeta=0.60
}
inline constexpr SpringSpec spatialDefault() {
  return SpringSpec::SpatialDefault(); // k=380, zeta=0.80
}
inline constexpr SpringSpec spatialSlow() {
  return SpringSpec::SpatialSlow(); // k=200, zeta=0.80
}
inline constexpr SpringSpec effectsFast() {
  return SpringSpec::EffectsFast(); // k=3800, zeta=1.00
}
inline constexpr SpringSpec effectsDefault() {
  return SpringSpec::EffectsDefault(); // k=1600, zeta=1.00
}
inline constexpr SpringSpec effectsSlow() {
  return SpringSpec::EffectsSlow(); // k=800, zeta=1.00
}
inline constexpr SpringSpec pixelSpatialFast() {
  return {800.0, 0.60, 0.02, 0.15};
}
inline constexpr SpringSpec pixelSpatialDefault() {
  return {380.0, 0.80, 0.02, 0.15};
}
inline constexpr SpringSpec pixelSmooth() {
  return {380.0, 1.00, 0.02, 0.15};
}
inline bool driveSpring(SpringValue &s, double target, SpringSpec spec,
                        double nowMs) {
  bool wasRunning = s.running();
  double before = s.value();
  bool changed = s.update(nowMs);
  s.animateTo(target, spec, nowMs);
  return changed || s.running() || (wasRunning != s.running()) ||
         std::abs(s.value() - before) > 1e-7;
}
} // namespace motion

uint64_t steadyNowMs();
double steadyNowMsF();
std::string homeDir();
std::string configDir();
std::string stateDir();
std::string cacheDir();
std::string runtimeDir();

std::string trimCopy(const std::string &s);
std::string toLowerCopy(const std::string &s);
std::string toTitleCase(const std::string &s);
std::string cleanMusicTitle(const std::string &title);
std::string formatKBToGB(double kb);
std::string formatDurationMmSs(int totalSeconds);
std::string formatUptime(double uptimeSeconds);
std::string formatTimeFromQtPattern(const std::tm &tmVal,
                                    const std::string &qtPattern,
                                    const std::string &localeName = "");
std::string shellQuote(const std::string &s);
std::string weatherIconForCode(const std::string &code);
std::string friendlyNotifTimeString(int64_t timestampMs, int64_t nowMs);
std::string abbreviateLayoutCode(const std::string &fullCode);
double parseHexLuminance(const Color &c);

struct AppearanceColors {
  Color colSubtext{};
  // Layer 0
  Color colLayer0Base{};
  Color colLayer0{};
  Color colOnLayer0{};
  Color colLayer0Hover{};
  Color colLayer0Active{};
  Color colLayer0Border{};
  // Layer 1
  Color colLayer1Base{};
  Color colLayer1{};
  Color colOnLayer1{};
  Color colOnLayer1Inactive{};
  Color colLayer1Hover{};
  Color colLayer1Active{};
  // Layer 2
  Color colLayer2Base{};
  Color colLayer2{};
  Color colLayer2Hover{};
  Color colLayer2Active{};
  Color colLayer2Disabled{};
  Color colOnLayer2{};
  Color colOnLayer2Disabled{};
  // Layer 3
  Color colLayer3Base{};
  Color colLayer3{};
  Color colLayer3Hover{};
  Color colLayer3Active{};
  Color colOnLayer3{};
  // Layer 4
  Color colLayer4Base{};
  Color colLayer4{};
  Color colLayer4Hover{};
  Color colLayer4Active{};
  Color colOnLayer4{};
  // Primary
  Color colPrimary{};
  Color colOnPrimary{};
  Color colPrimaryHover{};
  Color colPrimaryActive{};
  Color colPrimaryContainer{};
  Color colPrimaryContainerHover{};
  Color colPrimaryContainerActive{};
  Color colOnPrimaryContainer{};
  // Secondary
  Color colSecondary{};
  Color colSecondaryHover{};
  Color colSecondaryActive{};
  Color colOnSecondary{};
  Color colSecondaryContainer{};
  Color colSecondaryContainerHover{};
  Color colSecondaryContainerActive{};
  Color colOnSecondaryContainer{};
  // Tertiary
  Color colTertiary{};
  Color colTertiaryHover{};
  Color colTertiaryActive{};
  Color colTertiaryContainer{};
  Color colTertiaryContainerHover{};
  Color colTertiaryContainerActive{};
  Color colOnTertiary{};
  Color colOnTertiaryContainer{};
  // Surface
  Color colBackgroundSurfaceContainer{};
  Color colSurfaceContainerLow{};
  Color colSurfaceContainer{};
  Color colSurfaceContainerHigh{};
  Color colSurfaceContainerHighest{};
  Color colSurfaceContainerHighestHover{};
  Color colSurfaceContainerHighestActive{};
  Color colOnSurface{};
  Color colOnSurfaceVariant{};
  // Misc
  Color colTooltip{};
  Color colOnTooltip{};
  Color colScrim{};
  Color colShadow{};
  Color colOutline{};
  Color colOutlineVariant{};
  Color colError{};
  Color colErrorHover{};
  Color colErrorActive{};
  Color colOnError{};
  Color colErrorContainer{};
  Color colErrorContainerHover{};
  Color colErrorContainerActive{};
  Color colOnErrorContainer{};
};

struct AppearanceRounding {
  double unsharpen = 2.0;
  double unsharpenmore = 6.0;
  double verysmall = 8.0;
  double small = 12.0;
  double normal = 17.0;
  double large = 23.0;
  double verylarge = 30.0;
  double full = 9999.0;
  double screenRounding = 23.0;
  double windowRounding = 18.0;
};

struct AppearanceFontSizes {
  double smallest = 10.0;
  double smaller = 12.0;
  double smallie = 13.0;
  double small = 15.0;
  double normal = 16.0;
  double large = 17.0;
  double larger = 19.0;
  double huge = 22.0;
  double hugeass = 23.0;
  double title = 22.0;
};

struct AppearanceFontFamilies {
  std::string main = "Google Sans Flex";
  std::string numbers = "Google Sans Flex";
  std::string title = "Google Sans Flex";
  std::string iconMaterial = "Material Symbols Rounded";
  std::string iconNerd = "JetBrains Mono NF";
  std::string monospace = "JetBrains Mono NF";
  std::string reading = "Readex Pro";
  std::string expressive = "Space Grotesk";
};

struct AppearanceSizes {
  double baseBarHeight = 40.0;
  double barHeight = 40.0;
  double barCenterSideModuleWidth = 360.0;
  double barCenterSideModuleWidthShortened = 280.0;
  double barCenterSideModuleWidthHellaShortened = 190.0;
  double barShortenScreenWidthThreshold = 1200.0;
  double barHellaShortenScreenWidthThreshold = 1000.0;
  double elevationMargin = 10.0;
  double hyprlandGapsOut = 5.0;
  double sidebarWidth = 460.0;
  double sidebarWidthExtended = 750.0;
  double panelGapFromBar = 8.0;

  double barVisualEdge(int cornerStyle) const {
    return (cornerStyle == 1) ? (baseBarHeight + hyprlandGapsOut) : barHeight;
  }

  double barVisualOffset(bool barOpen, int cornerStyle) const {
    return barOpen ? barVisualEdge(cornerStyle) : 0.0;
  }

  int32_t barActiveExclusiveZone(bool barOpen, int cornerStyle,
                                 bool autoHideEnable, bool autoHidePushWindows,
                                 bool mustShow) const {
    if (!barOpen || (autoHideEnable && (!mustShow || !autoHidePushWindows)))
      return 0;
    return static_cast<int32_t>(std::round(barVisualEdge(cornerStyle)));
  }

  int32_t panelMarginFromBar(bool barOpen, int cornerStyle,
                             double cardEdgeInset) const {
    return std::max<int32_t>(
        0, static_cast<int32_t>(std::round(
               barVisualOffset(barOpen, cornerStyle) + panelGapFromBar -
               cardEdgeInset)));
  }
};

struct ExtraM3Colors {
  Color m3scrim = Color::fromHex("#000000");
  Color m3surfaceDim = Color::fromHex("#141313");
  Color m3surfaceVariant = Color::fromHex("#49464a");
  Color m3surfaceTint = Color::fromHex("#cbc4cb");
  Color m3success = Color::fromHex("#B5CCBA");
  Color m3onSuccess = Color::fromHex("#213528");
  Color m3successContainer = Color::fromHex("#374B3E");
  Color m3onSuccessContainer = Color::fromHex("#D1E9D6");
};

// Mirrors /home/fb24m/.config/quickshell/ii/modules/common/Appearance.qml
struct AppearancePalette {
  MaterialColors m3{};
  ExtraM3Colors extra{};
  AppearanceColors colors{};
  AppearanceRounding rounding{};
  AppearanceFontSizes fontSize{};
  AppearanceFontFamilies fontFamily{};
  AppearanceSizes sizes{};
  ltk::Theme ltkTheme{};
  double backgroundTransparency = 0.0;
  double contentTransparency = 0.9;
  double wallpaperVibrancy = 0.3;

  bool applyColorToken(std::string_view key, const Color &c);
  void applyBaselineScheme(bool dark);
  void recompute(bool extraBackgroundTint, bool transparencyEnable,
                 bool transparencyAutomatic, double manualBgTransparency,
                 double manualContentTransparency, int cornerStyle,
                 bool barVerbose, double vibrancy = 0.3);
};

} // namespace lbar
