#include <logical-core/Paths.hpp>
#include <logical-core/String.hpp>
#include <logical-core/Time.hpp>
#include "core/Types.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <unordered_map>

namespace lbar {

uint64_t steadyNowMs() { return lcore::steadyNowMs(); }

double steadyNowMsF() { return lcore::steadyNowMsF(); }

std::string homeDir() { return lcore::homeDir(); }

std::string configDir() { return lcore::configDir(); }

std::string stateDir() { return lcore::stateDir(); }

std::string cacheDir() { return lcore::cacheDir(); }

std::string runtimeDir() { return lcore::runtimeDir(); }

std::string trimCopy(const std::string &s) { return lcore::trimCopy(s); }

std::string toLowerCopy(const std::string &s) { return lcore::toLowerCopy(s); }

std::string toTitleCase(const std::string &s) {
  std::string out = s;
  bool startWord = true;
  for (char &c : out) {
    if (c == '-' || c == '_') {
      c = ' ';
      startWord = true;
    } else if (std::isspace(static_cast<unsigned char>(c))) {
      startWord = true;
    } else if (startWord) {
      c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      startWord = false;
    } else {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
  }
  return out;
}

namespace {
std::string stripLeadingBracketGroup(const std::string &in,
                                     const std::string &openTok,
                                     const std::string &closeTok,
                                     bool replaceWithSpace) {
  std::string s = in;
  while (true) {
    size_t pos = 0;
    while (pos < s.size() && s[pos] == ' ')
      ++pos;
    if (s.compare(pos, openTok.size(), openTok) != 0)
      break;
    size_t end = s.find(closeTok, pos + openTok.size());
    if (end == std::string::npos)
      break;
    size_t after = end + closeTok.size();
    while (after < s.size() && s[after] == ' ')
      ++after;
    s.replace(0, after, replaceWithSpace ? " " : "");
  }
  return s;
}
} // namespace

std::string cleanMusicTitle(const std::string &title) {
  if (title.empty())
    return "";
  std::string t = title;
  t = stripLeadingBracketGroup(t, "(", ")", true);
  t = stripLeadingBracketGroup(t, "[", "]", true);
  t = stripLeadingBracketGroup(t, "{", "}", true);
  t = stripLeadingBracketGroup(t, "\xe3\x80\x90", "\xe3\x80\x91", false); // 【】
  t = stripLeadingBracketGroup(t, "\xe3\x80\x8a", "\xe3\x80\x8b", false); // 《》
  t = stripLeadingBracketGroup(t, "\xe3\x80\x8c", "\xe3\x80\x8d", false); // 「」
  t = stripLeadingBracketGroup(t, "\xe3\x80\x8e", "\xe3\x80\x8f", false); // 『』
  return trimCopy(t);
}

std::string formatKBToGB(double kb) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.1f GB", kb / (1024.0 * 1024.0));
  return std::string(buf);
}

std::string formatDurationMmSs(int totalSeconds) {
  int total = std::max(0, totalSeconds);
  int hrs = total / 3600;
  int mins = (total % 3600) / 60;
  int secs = total % 60;
  char buf[64];
  if (hrs > 0) {
    std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", hrs, mins, secs);
  } else {
    std::snprintf(buf, sizeof(buf), "%02d:%02d", mins, secs);
  }
  return std::string(buf);
}

std::string formatUptime(double uptimeSeconds) {
  long long s = std::max<long long>(0, static_cast<long long>(uptimeSeconds));
  long long days = s / 86400;
  long long hours = (s % 86400) / 3600;
  long long minutes = (s % 3600) / 60;
  std::string out;
  if (days > 0)
    out += std::to_string(days) + "d";
  if (hours > 0)
    out += (out.empty() ? "" : ", ") + std::to_string(hours) + "h";
  if (minutes > 0 || out.empty())
    out += (out.empty() ? "" : ", ") + std::to_string(minutes) + "m";
  return out;
}

std::string formatTimeFromQtPattern(const std::tm &tmVal,
                                    const std::string &qtPattern,
                                    const std::string &) {
  static constexpr std::array<const char *, 7> kShortDays = {
      "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static constexpr std::array<const char *, 7> kLongDays = {
      "Sunday",   "Monday", "Tuesday", "Wednesday",
      "Thursday", "Friday", "Saturday"};
  static constexpr std::array<const char *, 12> kShortMonths = {
      "Jan", "Feb", "Mar", "Apr", "May", "Jun",
      "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  static constexpr std::array<const char *, 12> kLongMonths = {
      "January", "February", "March",     "April",   "May",      "June",
      "July",    "August",   "September", "October", "November", "December"};

  int wday = std::clamp(tmVal.tm_wday, 0, 6);
  int mon = std::clamp(tmVal.tm_mon, 0, 11);
  int year = tmVal.tm_year + 1900;
  int day = tmVal.tm_mday;
  int hour24 = tmVal.tm_hour;
  int min = tmVal.tm_min;
  int sec = tmVal.tm_sec;

  auto pad2 = [](int v) {
    char b[8];
    std::snprintf(b, sizeof(b), "%02d", v);
    return std::string(b);
  };

  std::string out;
  out.reserve(qtPattern.size() + 16);
  bool inQuote = false;
  for (size_t i = 0; i < qtPattern.size();) {
    char c = qtPattern[i];
    if (c == '\'') {
      if (i + 1 < qtPattern.size() && qtPattern[i + 1] == '\'') {
        out.push_back('\'');
        i += 2;
      } else {
        inQuote = !inQuote;
        ++i;
      }
      continue;
    }
    if (inQuote) {
      out.push_back(c);
      ++i;
      continue;
    }

    size_t j = i;
    while (j < qtPattern.size() && qtPattern[j] == c)
      ++j;
    size_t run = j - i;

    switch (c) {
    case 'y':
      if (run == 2)
        out += pad2(year % 100);
      else
        out += std::to_string(year);
      break;
    case 'M':
      if (run >= 4)
        out += kLongMonths[mon];
      else if (run == 3)
        out += kShortMonths[mon];
      else if (run == 2)
        out += pad2(mon + 1);
      else
        out += std::to_string(mon + 1);
      break;
    case 'd':
      if (run >= 4)
        out += kLongDays[wday];
      else if (run == 3)
        out += kShortDays[wday];
      else if (run == 2)
        out += pad2(day);
      else
        out += std::to_string(day);
      break;
    case 'h':
    case 'H':
      if (run >= 2)
        out += pad2(hour24);
      else
        out += std::to_string(hour24);
      break;
    case 'm':
      if (run >= 2)
        out += pad2(min);
      else
        out += std::to_string(min);
      break;
    case 's':
      if (run >= 2)
        out += pad2(sec);
      else
        out += std::to_string(sec);
      break;
    default:
      out.append(qtPattern, i, run);
      break;
    }
    i = j;
  }
  return out;
}

std::string shellQuote(const std::string &s) {
  std::string out = "'";
  for (char c : s) {
    if (c == '\'')
      out += "'\\''";
    else
      out.push_back(c);
  }
  out.push_back('\'');
  return out;
}

std::string weatherIconForCode(const std::string &code) {
  static const std::unordered_map<std::string, std::string> kMap = {
      {"113", "clear_day"},
      {"116", "partly_cloudy_day"},
      {"119", "cloud"},
      {"122", "cloud"},
      {"143", "foggy"},
      {"176", "rainy"},
      {"179", "rainy"},
      {"182", "rainy"},
      {"185", "rainy"},
      {"200", "thunderstorm"},
      {"227", "cloudy_snowing"},
      {"230", "snowing_heavy"},
      {"248", "foggy"},
      {"260", "foggy"},
      {"263", "rainy"},
      {"266", "rainy"},
      {"281", "rainy"},
      {"284", "rainy"},
      {"293", "rainy"},
      {"296", "rainy"},
      {"299", "rainy"},
      {"302", "weather_hail"},
      {"305", "rainy"},
      {"308", "weather_hail"},
      {"311", "rainy"},
      {"314", "rainy"},
      {"317", "rainy"},
      {"320", "cloudy_snowing"},
      {"323", "cloudy_snowing"},
      {"326", "cloudy_snowing"},
      {"329", "snowing_heavy"},
      {"332", "snowing_heavy"},
      {"335", "snowing"},
      {"338", "snowing_heavy"},
      {"350", "rainy"},
      {"353", "rainy"},
      {"356", "rainy"},
      {"359", "weather_hail"},
      {"362", "rainy"},
      {"365", "rainy"},
      {"368", "cloudy_snowing"},
      {"371", "snowing"},
      {"374", "rainy"},
      {"377", "rainy"},
      {"386", "thunderstorm"},
      {"389", "thunderstorm"},
      {"392", "thunderstorm"},
      {"395", "snowing"},
  };
  auto it = kMap.find(code);
  return (it != kMap.end()) ? it->second : "cloud";
}

std::string friendlyNotifTimeString(int64_t timestampMs, int64_t nowMs) {
  if (timestampMs <= 0)
    return "Now";
  int64_t diffSec = (nowMs - timestampMs) / 1000;
  if (diffSec < 60)
    return "Now";
  if (diffSec < 3600)
    return std::to_string(diffSec / 60) + "m";
  if (diffSec < 86400)
    return std::to_string(diffSec / 3600) + "h";
  std::time_t tt = static_cast<std::time_t>(timestampMs / 1000);
  std::tm lt{};
  localtime_r(&tt, &lt);
  return formatTimeFromQtPattern(lt, "dd/MM");
}

std::string abbreviateLayoutCode(const std::string &fullCode) {
  if (fullCode.empty())
    return "";
  std::string out;
  size_t start = 0;
  while (start <= fullCode.size()) {
    size_t colon = fullCode.find(':', start);
    std::string part = (colon == std::string::npos)
                           ? fullCode.substr(start)
                           : fullCode.substr(start, colon - start);
    size_t dash = part.find('-');
    std::string base = (dash == std::string::npos) ? part : part.substr(0, dash);
    if (base.size() > 4)
      base.resize(4);
    if (!out.empty())
      out.push_back('\n');
    out += base;
    if (colon == std::string::npos)
      break;
    start = colon + 1;
  }
  return out;
}

double parseHexLuminance(const Color &c) {
  return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
}

bool AppearancePalette::applyColorToken(std::string_view key,
                                        const Color &c) {
  std::string k;
  k.reserve(key.size());
  for (char ch : key) {
    if (ch == '_' || ch == '-')
      continue;
    k.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
  }
  if (k.rfind("m3", 0) == 0 && k.size() > 2)
    k.erase(0, 2);

  if (k == "background")
    m3.m3background = c;
  else if (k == "onbackground")
    m3.m3onBackground = c;
  else if (k == "surface")
    m3.m3surface = c;
  else if (k == "surfacebright")
    m3.m3surfaceBright = c;
  else if (k == "surfacecontainerlowest")
    m3.m3surfaceContainerLowest = c;
  else if (k == "surfacecontainerlow")
    m3.m3surfaceContainerLow = c;
  else if (k == "surfacecontainer")
    m3.m3surfaceContainer = c;
  else if (k == "surfacecontainerhigh")
    m3.m3surfaceContainerHigh = c;
  else if (k == "surfacecontainerhighest")
    m3.m3surfaceContainerHighest = c;
  else if (k == "onsurface")
    m3.m3onSurface = c;
  else if (k == "onsurfacevariant")
    m3.m3onSurfaceVariant = c;
  else if (k == "inversesurface")
    m3.m3inverseSurface = c;
  else if (k == "inverseonsurface")
    m3.m3inverseOnSurface = c;
  else if (k == "outline")
    m3.m3outline = c;
  else if (k == "outlinevariant")
    m3.m3outlineVariant = c;
  else if (k == "shadow")
    m3.m3shadow = c;
  else if (k == "primary")
    m3.m3primary = c;
  else if (k == "onprimary")
    m3.m3onPrimary = c;
  else if (k == "primarycontainer")
    m3.m3primaryContainer = c;
  else if (k == "onprimarycontainer")
    m3.m3onPrimaryContainer = c;
  else if (k == "secondary")
    m3.m3secondary = c;
  else if (k == "onsecondary")
    m3.m3onSecondary = c;
  else if (k == "secondarycontainer")
    m3.m3secondaryContainer = c;
  else if (k == "onsecondarycontainer")
    m3.m3onSecondaryContainer = c;
  else if (k == "tertiary")
    m3.m3tertiary = c;
  else if (k == "ontertiary")
    m3.m3onTertiary = c;
  else if (k == "tertiarycontainer")
    m3.m3tertiaryContainer = c;
  else if (k == "ontertiarycontainer")
    m3.m3onTertiaryContainer = c;
  else if (k == "error")
    m3.m3error = c;
  else if (k == "onerror")
    m3.m3onError = c;
  else if (k == "errorcontainer")
    m3.m3errorContainer = c;
  else if (k == "onerrorcontainer")
    m3.m3onErrorContainer = c;
  else if (k == "surfacedim")
    extra.m3surfaceDim = c;
  else if (k == "surfacevariant")
    extra.m3surfaceVariant = c;
  else if (k == "scrim")
    extra.m3scrim = c;
  else if (k == "surfacetint")
    extra.m3surfaceTint = c;
  else if (k == "success")
    extra.m3success = c;
  else if (k == "onsuccess")
    extra.m3onSuccess = c;
  else if (k == "successcontainer")
    extra.m3successContainer = c;
  else if (k == "onsuccesscontainer")
    extra.m3onSuccessContainer = c;
  else
    return false;
  return true;
}

void AppearancePalette::applyBaselineScheme(bool dark) {
  m3.darkmode = dark;
  if (dark) {
    // Default scheme from Appearance.qml
    m3.m3background = Color::fromHex("#141313");
    m3.m3onBackground = Color::fromHex("#e6e1e1");
    m3.m3surface = Color::fromHex("#141313");
    m3.m3surfaceBright = Color::fromHex("#3a3939");
    m3.m3surfaceContainerLowest = Color::fromHex("#0f0e0e");
    m3.m3surfaceContainerLow = Color::fromHex("#1c1b1c");
    m3.m3surfaceContainer = Color::fromHex("#201f20");
    m3.m3surfaceContainerHigh = Color::fromHex("#2b2a2a");
    m3.m3surfaceContainerHighest = Color::fromHex("#363435");
    m3.m3onSurface = Color::fromHex("#e6e1e1");
    m3.m3onSurfaceVariant = Color::fromHex("#cbc5ca");
    m3.m3inverseSurface = Color::fromHex("#e6e1e1");
    m3.m3inverseOnSurface = Color::fromHex("#313030");
    m3.m3outline = Color::fromHex("#948f94");
    m3.m3outlineVariant = Color::fromHex("#49464a");
    m3.m3shadow = Color::fromHex("#000000");
    m3.m3primary = Color::fromHex("#cbc4cb");
    m3.m3onPrimary = Color::fromHex("#322f34");
    m3.m3primaryContainer = Color::fromHex("#2d2a2f");
    m3.m3onPrimaryContainer = Color::fromHex("#bcb6bc");
    m3.m3secondary = Color::fromHex("#cac5c8");
    m3.m3onSecondary = Color::fromHex("#323032");
    m3.m3secondaryContainer = Color::fromHex("#4d4b4d");
    m3.m3onSecondaryContainer = Color::fromHex("#ece6e9");
    m3.m3tertiary = Color::fromHex("#d1c3c6");
    m3.m3onTertiary = Color::fromHex("#372e30");
    m3.m3tertiaryContainer = Color::fromHex("#31292b");
    m3.m3onTertiaryContainer = Color::fromHex("#c1b4b7");
    m3.m3error = Color::fromHex("#ffb4ab");
    m3.m3onError = Color::fromHex("#690005");
    m3.m3errorContainer = Color::fromHex("#93000a");
    m3.m3onErrorContainer = Color::fromHex("#ffdad6");
    extra.m3scrim = Color::fromHex("#000000");
    extra.m3surfaceDim = Color::fromHex("#141313");
    extra.m3surfaceVariant = Color::fromHex("#49464a");
    extra.m3surfaceTint = m3.m3primary;
  } else {
    m3.m3background = Color::fromHex("#faf8ff");
    m3.m3onBackground = Color::fromHex("#1a1b21");
    m3.m3surface = Color::fromHex("#faf8ff");
    m3.m3surfaceBright = Color::fromHex("#faf8ff");
    m3.m3surfaceContainerLowest = Color::fromHex("#ffffff");
    m3.m3surfaceContainerLow = Color::fromHex("#f4f2fa");
    m3.m3surfaceContainer = Color::fromHex("#eeedf4");
    m3.m3surfaceContainerHigh = Color::fromHex("#e8e7ef");
    m3.m3surfaceContainerHighest = Color::fromHex("#e3e1e9");
    m3.m3onSurface = Color::fromHex("#1a1b21");
    m3.m3onSurfaceVariant = Color::fromHex("#45464f");
    m3.m3inverseSurface = Color::fromHex("#2f3036");
    m3.m3inverseOnSurface = Color::fromHex("#f1f0f7");
    m3.m3outline = Color::fromHex("#767680");
    m3.m3outlineVariant = Color::fromHex("#c6c5d0");
    m3.m3shadow = Color::fromHex("#000000");
    m3.m3primary = Color::fromHex("#505b92");
    m3.m3onPrimary = Color::fromHex("#ffffff");
    m3.m3primaryContainer = Color::fromHex("#dde1ff");
    m3.m3onPrimaryContainer = Color::fromHex("#08164b");
    m3.m3secondary = Color::fromHex("#5a5d72");
    m3.m3onSecondary = Color::fromHex("#ffffff");
    m3.m3secondaryContainer = Color::fromHex("#dfe1f9");
    m3.m3onSecondaryContainer = Color::fromHex("#171b2c");
    m3.m3tertiary = Color::fromHex("#76546d");
    m3.m3onTertiary = Color::fromHex("#ffffff");
    m3.m3tertiaryContainer = Color::fromHex("#ffd7f3");
    m3.m3onTertiaryContainer = Color::fromHex("#2d1228");
    m3.m3error = Color::fromHex("#ba1a1a");
    m3.m3onError = Color::fromHex("#ffffff");
    m3.m3errorContainer = Color::fromHex("#ffdad6");
    m3.m3onErrorContainer = Color::fromHex("#410002");
    extra.m3scrim = Color::fromHex("#000000");
    extra.m3surfaceDim = Color::fromHex("#dad9e0");
    extra.m3surfaceVariant = Color::fromHex("#e3e1ec");
    extra.m3surfaceTint = m3.m3primary;
  }
}

void AppearancePalette::recompute(bool extraBackgroundTint,
                                  bool transparencyEnable,
                                  bool transparencyAutomatic,
                                  double manualBgTransparency,
                                  double manualContentTransparency,
                                  int cornerStyle, bool barVerbose,
                                  double vibrancy) {
  m3.darkmode = m3.m3background.hslLightness() < 0.5;
  wallpaperVibrancy = std::clamp(vibrancy, 0.0, 1.0);

  double autoBg = 0.5768 * (wallpaperVibrancy * wallpaperVibrancy) -
                  0.759 * wallpaperVibrancy + 0.2896;
  autoBg = std::clamp(autoBg, 0.0, 0.22) - 0.12 * (m3.darkmode ? 0.0 : 1.0);
  autoBg = std::clamp(autoBg, 0.0, 1.0);
  constexpr double autoContent = 0.9;

  backgroundTransparency =
      transparencyEnable
          ? (transparencyAutomatic ? autoBg
                                   : std::clamp(manualBgTransparency, 0.0, 0.95))
          : 0.0;
  contentTransparency =
      transparencyAutomatic
          ? autoContent
          : std::clamp(manualContentTransparency, 0.0, 0.95);
  double alphaContent = std::max(0.05, 1.0 - contentTransparency);

  auto solve = [&](const Color &base, const Color &target) {
    return Color::solveOverlayColor(base, target, alphaContent);
  };

  // Exact Appearance.qml derivation formulas
  colors.colSubtext = m3.m3outline;

  // Layer 0
  colors.colLayer0Base = Color::mix(m3.m3background, m3.m3primary,
                                    extraBackgroundTint ? 0.99 : 1.0);
  colors.colLayer0 =
      Color::transparentize(colors.colLayer0Base, backgroundTransparency);
  colors.colOnLayer0 = m3.m3onBackground;
  colors.colLayer0Hover = Color::transparentize(
      Color::mix(colors.colLayer0, colors.colOnLayer0, 0.9),
      contentTransparency);
  colors.colLayer0Active = Color::transparentize(
      Color::mix(colors.colLayer0, colors.colOnLayer0, 0.8),
      contentTransparency);
  colors.colLayer0Border =
      Color::mix(m3.m3outlineVariant, colors.colLayer0, 0.4);

  // Layer 1
  colors.colLayer1Base = m3.m3surfaceContainerLow;
  colors.colLayer1 = solve(colors.colLayer0Base, colors.colLayer1Base);
  colors.colOnLayer1 = m3.m3onSurfaceVariant;
  colors.colOnLayer1Inactive =
      Color::mix(colors.colOnLayer1, colors.colLayer1, 0.45);
  colors.colLayer1Hover = Color::transparentize(
      Color::mix(colors.colLayer1, colors.colOnLayer1, 0.92),
      contentTransparency);
  colors.colLayer1Active = Color::transparentize(
      Color::mix(colors.colLayer1, colors.colOnLayer1, 0.85),
      contentTransparency);

  // Layer 2
  colors.colLayer2Base = m3.m3surfaceContainer;
  colors.colLayer2 = solve(colors.colLayer1Base, colors.colLayer2Base);
  colors.colOnLayer2 = m3.m3onSurface;
  colors.colLayer2Hover =
      solve(colors.colLayer1Base,
            Color::mix(colors.colLayer2Base, colors.colOnLayer2, 0.90));
  colors.colLayer2Active =
      solve(colors.colLayer1Base,
            Color::mix(colors.colLayer2Base, colors.colOnLayer2, 0.80));
  colors.colLayer2Disabled =
      solve(colors.colLayer1Base,
            Color::mix(colors.colLayer2Base, m3.m3background, 0.80));
  colors.colOnLayer2Disabled =
      Color::mix(colors.colOnLayer2, m3.m3background, 0.40);

  // Layer 3
  colors.colLayer3Base = m3.m3surfaceContainerHigh;
  colors.colLayer3 = solve(colors.colLayer2Base, colors.colLayer3Base);
  colors.colOnLayer3 = m3.m3onSurface;
  colors.colLayer3Hover =
      solve(colors.colLayer2Base,
            Color::mix(colors.colLayer3Base, colors.colOnLayer3, 0.90));
  colors.colLayer3Active =
      solve(colors.colLayer2Base,
            Color::mix(colors.colLayer3Base, colors.colOnLayer3, 0.80));

  // Layer 4
  colors.colLayer4Base = m3.m3surfaceContainerHighest;
  colors.colLayer4 = solve(colors.colLayer3Base, colors.colLayer4Base);
  colors.colOnLayer4 = m3.m3onSurface;
  colors.colLayer4Hover =
      solve(colors.colLayer3Base,
            Color::mix(colors.colLayer4Base, colors.colOnLayer4, 0.90));
  colors.colLayer4Active =
      solve(colors.colLayer3Base,
            Color::mix(colors.colLayer4Base, colors.colOnLayer4, 0.80));

  // Primary
  colors.colPrimary = m3.m3primary;
  colors.colOnPrimary = m3.m3onPrimary;
  colors.colPrimaryHover =
      Color::mix(colors.colPrimary, colors.colLayer1Hover, 0.87);
  colors.colPrimaryActive =
      Color::mix(colors.colPrimary, colors.colLayer1Active, 0.70);
  colors.colPrimaryContainer = m3.m3primaryContainer;
  colors.colOnPrimaryContainer = m3.m3onPrimaryContainer;
  colors.colPrimaryContainerHover = Color::mix(
      colors.colPrimaryContainer, colors.colOnPrimaryContainer, 0.90);
  colors.colPrimaryContainerActive = Color::mix(
      colors.colPrimaryContainer, colors.colOnPrimaryContainer, 0.80);

  // Secondary
  colors.colSecondary = m3.m3secondary;
  colors.colOnSecondary = m3.m3onSecondary;
  colors.colSecondaryHover =
      Color::mix(colors.colSecondary, colors.colLayer1Hover, 0.85);
  colors.colSecondaryActive =
      Color::mix(colors.colSecondary, colors.colLayer1Active, 0.40);
  colors.colSecondaryContainer = m3.m3secondaryContainer;
  colors.colOnSecondaryContainer = m3.m3onSecondaryContainer;
  colors.colSecondaryContainerHover = Color::mix(
      colors.colSecondaryContainer, m3.m3onSecondaryContainer, 0.90);
  colors.colSecondaryContainerActive = Color::mix(
      colors.colSecondaryContainer, m3.m3onSecondaryContainer, 0.54);

  // Tertiary
  colors.colTertiary = m3.m3tertiary;
  colors.colOnTertiary = m3.m3onTertiary;
  colors.colTertiaryHover =
      Color::mix(colors.colTertiary, colors.colLayer1Hover, 0.85);
  colors.colTertiaryActive =
      Color::mix(colors.colTertiary, colors.colLayer1Active, 0.40);
  colors.colTertiaryContainer = m3.m3tertiaryContainer;
  colors.colOnTertiaryContainer = m3.m3onTertiaryContainer;
  colors.colTertiaryContainerHover = Color::mix(
      colors.colTertiaryContainer, m3.m3onTertiaryContainer, 0.90);
  colors.colTertiaryContainerActive =
      Color::mix(colors.colTertiaryContainer, colors.colLayer1Active, 0.54);

  // Surface
  colors.colBackgroundSurfaceContainer =
      Color::transparentize(m3.m3surfaceContainer, backgroundTransparency);
  colors.colSurfaceContainerLow =
      solve(m3.m3background, m3.m3surfaceContainerLow);
  colors.colSurfaceContainer =
      solve(m3.m3surfaceContainerLow, m3.m3surfaceContainer);
  colors.colSurfaceContainerHigh =
      solve(m3.m3surfaceContainer, m3.m3surfaceContainerHigh);
  colors.colSurfaceContainerHighest =
      solve(m3.m3surfaceContainerHigh, m3.m3surfaceContainerHighest);
  colors.colSurfaceContainerHighestHover =
      Color::mix(m3.m3surfaceContainerHighest, m3.m3onSurface, 0.95);
  colors.colSurfaceContainerHighestActive =
      Color::mix(m3.m3surfaceContainerHighest, m3.m3onSurface, 0.85);
  colors.colOnSurface = m3.m3onSurface;
  colors.colOnSurfaceVariant = m3.m3onSurfaceVariant;

  // Misc
  colors.colTooltip = m3.m3inverseSurface;
  colors.colOnTooltip = m3.m3inverseOnSurface;
  colors.colScrim = Color::transparentize(extra.m3scrim, 0.5);
  colors.colShadow = Color::transparentize(m3.m3shadow, 0.7);
  colors.colOutline = m3.m3outline;
  colors.colOutlineVariant = m3.m3outlineVariant;
  colors.colError = m3.m3error;
  colors.colOnError = m3.m3onError;
  colors.colErrorHover =
      Color::mix(colors.colError, colors.colLayer1Hover, 0.85);
  colors.colErrorActive =
      Color::mix(colors.colError, colors.colLayer1Active, 0.70);
  colors.colErrorContainer = m3.m3errorContainer;
  colors.colOnErrorContainer = m3.m3onErrorContainer;
  colors.colErrorContainerHover =
      Color::mix(colors.colErrorContainer, colors.colOnErrorContainer, 0.90);
  colors.colErrorContainerActive =
      Color::mix(colors.colErrorContainer, colors.colOnErrorContainer, 0.70);

  // Sizes
  sizes.barHeight =
      (cornerStyle == 1) ? (sizes.baseBarHeight + sizes.hyprlandGapsOut * 2.0)
                         : sizes.baseBarHeight;
  sizes.barCenterSideModuleWidth = barVerbose ? 360.0 : 140.0;

  // Sync ltk::Theme for SurfaceHost / UiContext / Painter
  ltkTheme.darkMode = m3.darkmode;
  ltkTheme.background = m3.m3background;
  ltkTheme.onBackground = m3.m3onBackground;
  ltkTheme.surface = m3.m3surface;
  ltkTheme.surfaceDim = extra.m3surfaceDim;
  ltkTheme.surfaceBright = m3.m3surfaceBright;
  ltkTheme.surfaceContainerLowest = m3.m3surfaceContainerLowest;
  ltkTheme.surfaceContainerLow = m3.m3surfaceContainerLow;
  ltkTheme.surfaceContainer = m3.m3surfaceContainer;
  ltkTheme.surfaceContainerHigh = m3.m3surfaceContainerHigh;
  ltkTheme.surfaceContainerHighest = m3.m3surfaceContainerHighest;
  ltkTheme.onSurface = m3.m3onSurface;
  ltkTheme.onSurfaceVariant = m3.m3onSurfaceVariant;
  ltkTheme.inverseSurface = m3.m3inverseSurface;
  ltkTheme.inverseOnSurface = m3.m3inverseOnSurface;
  ltkTheme.outline = m3.m3outline;
  ltkTheme.outlineVariant = m3.m3outlineVariant;
  ltkTheme.shadow = m3.m3shadow;
  ltkTheme.scrim = colors.colScrim;
  ltkTheme.primary = m3.m3primary;
  ltkTheme.onPrimary = m3.m3onPrimary;
  ltkTheme.primaryContainer = m3.m3primaryContainer;
  ltkTheme.onPrimaryContainer = m3.m3onPrimaryContainer;
  ltkTheme.secondary = m3.m3secondary;
  ltkTheme.onSecondary = m3.m3onSecondary;
  ltkTheme.secondaryContainer = m3.m3secondaryContainer;
  ltkTheme.onSecondaryContainer = m3.m3onSecondaryContainer;
  ltkTheme.tertiary = m3.m3tertiary;
  ltkTheme.onTertiary = m3.m3onTertiary;
  ltkTheme.tertiaryContainer = m3.m3tertiaryContainer;
  ltkTheme.onTertiaryContainer = m3.m3onTertiaryContainer;
  ltkTheme.error = m3.m3error;
  ltkTheme.onError = m3.m3onError;
  ltkTheme.errorContainer = m3.m3errorContainer;
  ltkTheme.onErrorContainer = m3.m3onErrorContainer;
  ltkTheme.success = extra.m3success;
  ltkTheme.onSuccess = extra.m3onSuccess;
  ltkTheme.successContainer = extra.m3successContainer;
  ltkTheme.onSuccessContainer = extra.m3onSuccessContainer;

  ltk::ThemeOptions opts;
  opts.extraBackgroundTint = extraBackgroundTint;
  opts.transparencyEnable = transparencyEnable;
  opts.transparencyAutomatic = transparencyAutomatic;
  opts.backgroundTransparency = manualBgTransparency;
  opts.contentTransparency = manualContentTransparency;
  opts.wallpaperVibrancy = wallpaperVibrancy;
  opts.fontMain = fontFamily.main;
  opts.fontMono = fontFamily.monospace;
  opts.fontIcon = fontFamily.iconMaterial;
  ltkTheme.recomputeDerived(opts);

  ltkTheme.subtext = colors.colSubtext;
  ltkTheme.layer0Base = colors.colLayer0Base;
  ltkTheme.layer0 = colors.colLayer0;
  ltkTheme.onLayer0 = colors.colOnLayer0;
  ltkTheme.layer0Hover = colors.colLayer0Hover;
  ltkTheme.layer0Active = colors.colLayer0Active;
  ltkTheme.layer0Border = colors.colLayer0Border;
  ltkTheme.layer1Base = colors.colLayer1Base;
  ltkTheme.layer1 = colors.colLayer1;
  ltkTheme.onLayer1 = colors.colOnLayer1;
  ltkTheme.onLayer1Inactive = colors.colOnLayer1Inactive;
  ltkTheme.layer1Hover = colors.colLayer1Hover;
  ltkTheme.layer1Active = colors.colLayer1Active;
  ltkTheme.layer2Base = colors.colLayer2Base;
  ltkTheme.layer2 = colors.colLayer2;
  ltkTheme.onLayer2 = colors.colOnLayer2;
  ltkTheme.layer2Hover = colors.colLayer2Hover;
  ltkTheme.layer2Active = colors.colLayer2Active;
  ltkTheme.layer3Base = colors.colLayer3Base;
  ltkTheme.layer3 = colors.colLayer3;
  ltkTheme.onLayer3 = colors.colOnLayer3;
  ltkTheme.layer3Hover = colors.colLayer3Hover;
  ltkTheme.layer3Active = colors.colLayer3Active;
  ltkTheme.primaryHover = colors.colPrimaryHover;
  ltkTheme.primaryActive = colors.colPrimaryActive;
  ltkTheme.tooltip = colors.colTooltip;
  ltkTheme.onTooltip = colors.colOnTooltip;
  ltkTheme.shadowSoft = colors.colShadow;

  ltkTheme.radiusUnsharpen = rounding.unsharpen;
  ltkTheme.radiusXs = rounding.verysmall;
  ltkTheme.radiusSm = rounding.small;
  ltkTheme.radiusMd = rounding.normal;
  ltkTheme.radiusLg = rounding.large;
  ltkTheme.radiusXl = rounding.verylarge;
  ltkTheme.radiusFull = rounding.full;

  ltkTheme.fontMain = fontFamily.main;
  ltkTheme.fontMono = fontFamily.monospace;
  ltkTheme.fontIcon = fontFamily.iconMaterial;
  ltkTheme.fontSmallest = fontSize.smallest;
  ltkTheme.fontSmaller = fontSize.smaller;
  ltkTheme.fontSmallie = fontSize.smallie;
  ltkTheme.fontSmall = fontSize.small;
  ltkTheme.fontNormal = fontSize.normal;
  ltkTheme.fontLarge = fontSize.large;
  ltkTheme.fontLarger = fontSize.larger;
  ltkTheme.fontTitle = fontSize.title;
}

} // namespace lbar
