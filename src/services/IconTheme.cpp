#include "services/IconTheme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>

namespace fs = std::filesystem;

namespace lbar {

IconTheme::IconTheme() = default;
IconTheme::~IconTheme() { clearCaches(); }

void IconTheme::clearCaches() {
  imageCache_.clear();
  pathCache_.clear();
}

void IconTheme::init() {
  assetDirs_.clear();
#ifdef LOGICAL_BAR_SOURCE_ASSETS_DIR
  assetDirs_.push_back(LOGICAL_BAR_SOURCE_ASSETS_DIR);
#endif
#ifdef LOGICAL_BAR_INSTALLED_ASSETS_DIR
  assetDirs_.push_back(LOGICAL_BAR_INSTALLED_ASSETS_DIR);
#endif
  assetDirs_.push_back(configDir() + "/quickshell/ii/assets/icons");

  themeSearchDirs_.clear();
  std::vector<std::string> baseDirs = {
      homeDir() + "/.local/share/icons",
      homeDir() + "/.icons",
      "/usr/local/share/icons",
      "/usr/share/icons",
      "/usr/share/pixmaps",
      "/var/lib/flatpak/exports/share/icons",
      homeDir() + "/.local/share/flatpak/exports/share/icons",
  };

  std::vector<std::string> themes;
  {
    std::ifstream f(configDir() + "/gtk-3.0/settings.ini");
    std::string line;
    while (std::getline(f, line)) {
      auto t = trimCopy(line);
      if (t.rfind("gtk-icon-theme-name", 0) == 0) {
        size_t eq = t.find('=');
        if (eq != std::string::npos) {
          std::string th = trimCopy(t.substr(eq + 1));
          if (!th.empty())
            themes.push_back(th);
        }
      }
    }
  }
  for (const char *fb : {"WhiteSur-dark", "WhiteSur", "Papirus-Dark", "Papirus",
                         "Tela-dark", "Tela", "Adwaita", "breeze-dark",
                         "breeze", "hicolor"}) {
    if (std::find(themes.begin(), themes.end(), fb) == themes.end()) {
      themes.push_back(fb);
    }
  }

  std::set<std::string> seenDirs;
  const std::vector<std::string> subdirs = {
      "scalable/apps",      "scalable/status",  "scalable/actions",
      "scalable/places",    "scalable/devices", "scalable/categories",
      "symbolic/apps",      "symbolic/status",  "256x256/apps",
      "128x128/apps",       "64x64/apps",       "48x48/apps",
      "32x32/apps",         "24x24/apps",       "22x22/status",
      "24x24/status",       "32x32/status",     "48x48/status",
      "apps/scalable",      "status/symbolic",  "apps/48",
      "apps/64",            "apps/128",         "status/24",
      "status/32",
  };
  for (const auto &theme : themes) {
    for (const auto &base : baseDirs) {
      fs::path tp = fs::path(base) / theme;
      std::error_code ec;
      if (!fs::is_directory(tp, ec))
        continue;
      for (const auto &sub : subdirs) {
        fs::path dp = tp / sub;
        if (fs::is_directory(dp, ec) && seenDirs.insert(dp.string()).second) {
          themeSearchDirs_.push_back(dp.string());
        }
      }
    }
  }
  for (const auto &base : {"/usr/share/pixmaps", "/usr/local/share/pixmaps"}) {
    std::error_code ec;
    if (fs::is_directory(base, ec))
      themeSearchDirs_.push_back(base);
  }
}

std::string IconTheme::resolveSymbolicAsset(const std::string &name) {
  std::string n = name;
  if (n.size() < 4 || n.substr(n.size() - 4) != ".svg") {
    n += ".svg";
  }
  std::error_code ec;
  for (const auto &dir : assetDirs_) {
    fs::path p = fs::path(dir) / n;
    if (fs::is_regular_file(p, ec))
      return p.string();
  }
  return "";
}

std::string IconTheme::findInThemes(const std::string &iconName) const {
  std::error_code ec;
  if (iconName.empty())
    return "";
  if (iconName[0] == '/' && fs::is_regular_file(iconName, ec))
    return iconName;
  const char *exts[] = {".svg", ".png", ".xpm", ""};
  for (const auto &dir : themeSearchDirs_) {
    for (const char *ext : exts) {
      fs::path cand = fs::path(dir) / (iconName + ext);
      if (fs::is_regular_file(cand, ec))
        return cand.string();
    }
  }
  return "";
}

std::string IconTheme::resolveIconPath(const std::string &nameOrPath) {
  if (nameOrPath.empty())
    return "";
  auto it = pathCache_.find(nameOrPath);
  if (it != pathCache_.end())
    return it->second;
  std::string res = findInThemes(nameOrPath);
  pathCache_[nameOrPath] = res;
  return res;
}

bool IconTheme::iconExists(const std::string &nameOrPath) {
  return !resolveIconPath(nameOrPath).empty();
}

ltk::Image IconTheme::loadRawImage(const std::string &filePath,
                                   int targetSize) {
  if (filePath.empty() || targetSize <= 0)
    return {};
  ltk::Image raw = ltk::Image::fromFile(filePath, targetSize, targetSize);
  if (!raw.valid())
    return {};
  if (raw.width() == targetSize && raw.height() == targetSize)
    return raw;
  ltk::Painter p = ltk::Painter::createOffscreen(targetSize, targetSize, 1.0);
  if (!p.valid())
    return raw;
  p.clear();
  p.drawImage(raw, {0.0, 0.0, static_cast<double>(targetSize),
                    static_cast<double>(targetSize)},
              ltk::ImageFit::Contain);
  return p.snapshotImage();
}

ltk::Image IconTheme::getIcon(const std::string &nameOrPath, int pixelSize) {
  std::string key = "raw:" + nameOrPath + ":" + std::to_string(pixelSize);
  if (auto it = imageCache_.find(key); it != imageCache_.end())
    return it->second;
  std::string path = resolveIconPath(nameOrPath);
  ltk::Image img = path.empty() ? ltk::Image{} : loadRawImage(path, pixelSize);
  imageCache_[key] = img;
  return img;
}

ltk::Image IconTheme::getTintedSymbolicAsset(const std::string &name,
                                             int pixelSize,
                                             const Color &color) {
  char colorBuf[16];
  std::snprintf(
      colorBuf, sizeof(colorBuf), "%02x%02x%02x%02x",
      std::clamp(static_cast<int>(std::round(color.r * 255.0)), 0, 255),
      std::clamp(static_cast<int>(std::round(color.g * 255.0)), 0, 255),
      std::clamp(static_cast<int>(std::round(color.b * 255.0)), 0, 255),
      std::clamp(static_cast<int>(std::round(color.a * 255.0)), 0, 255));
  std::string key =
      "sym|" + name + "|" + std::to_string(pixelSize) + "|" + colorBuf;
  if (auto it = imageCache_.find(key); it != imageCache_.end())
    return it->second;

  std::string path = resolveSymbolicAsset(name);
  if (path.empty())
    path = resolveIconPath(name);
  if (path.empty()) {
    imageCache_[key] = {};
    return {};
  }

  ltk::Image raw = loadRawImage(path, pixelSize);
  if (!raw.valid()) {
    imageCache_[key] = {};
    return {};
  }
  std::vector<uint8_t> bytes;
  int w = 0, h = 0, stride = 0;
  if (!raw.copyArgb32Premul(bytes, w, h, stride) || w <= 0 || h <= 0) {
    imageCache_[key] = {};
    return {};
  }
  for (int y = 0; y < h; ++y) {
    auto *row = reinterpret_cast<uint32_t *>(bytes.data() + y * stride);
    for (int x = 0; x < w; ++x) {
      uint32_t srcA = (row[x] >> 24) & 0xFFu;
      if (srcA == 0) {
        row[x] = 0;
        continue;
      }
      double fa = (static_cast<double>(srcA) / 255.0) * Color::clamp01(color.a);
      uint32_t oa =
          static_cast<uint32_t>(std::clamp(std::round(fa * 255.0), 0.0, 255.0));
      uint32_t pr = static_cast<uint32_t>(
          std::clamp(std::round(color.r * fa * 255.0), 0.0, 255.0));
      uint32_t pg = static_cast<uint32_t>(
          std::clamp(std::round(color.g * fa * 255.0), 0.0, 255.0));
      uint32_t pb = static_cast<uint32_t>(
          std::clamp(std::round(color.b * fa * 255.0), 0.0, 255.0));
      row[x] = (oa << 24) | (pr << 16) | (pg << 8) | pb;
    }
  }
  ltk::Image tinted = ltk::Image::fromArgb32Premul(bytes.data(), w, h, stride);
  imageCache_[key] = tinted;
  return tinted;
}

ltk::Image IconTheme::makeDesaturatedOverlay(const ltk::Image &src, int size,
                                             double desat, const Color &overlay,
                                             double overlayAlpha,
                                             bool multiplyBlend) {
  if (!src.valid() || size <= 0)
    return {};
  std::vector<uint8_t> bytes;
  int w = 0, h = 0, stride = 0;
  if (!src.copyArgb32Premul(bytes, w, h, stride) || w <= 0 || h <= 0)
    return {};
  for (int y = 0; y < h; ++y) {
    auto *row = reinterpret_cast<uint32_t *>(bytes.data() + y * stride);
    for (int x = 0; x < w; ++x) {
      uint32_t px = row[x];
      uint32_t a = (px >> 24) & 0xFFu;
      if (a == 0)
        continue;
      double invA = 255.0 / static_cast<double>(a);
      double r = ((px >> 16) & 0xFFu) * invA / 255.0;
      double g = ((px >> 8) & 0xFFu) * invA / 255.0;
      double b = (px & 0xFFu) * invA / 255.0;

      double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
      r = r * (1.0 - desat) + lum * desat;
      g = g * (1.0 - desat) + lum * desat;
      b = b * (1.0 - desat) + lum * desat;

      if (multiplyBlend) {
        double tr = r * overlay.r;
        double tg = g * overlay.g;
        double tb = b * overlay.b;
        r = r * (1.0 - overlayAlpha) + tr * overlayAlpha;
        g = g * (1.0 - overlayAlpha) + tg * overlayAlpha;
        b = b * (1.0 - overlayAlpha) + tb * overlayAlpha;
      } else {
        r = r * (1.0 - overlayAlpha) + overlay.r * overlayAlpha;
        g = g * (1.0 - overlayAlpha) + overlay.g * overlayAlpha;
        b = b * (1.0 - overlayAlpha) + overlay.b * overlayAlpha;
      }

      double fa = static_cast<double>(a) / 255.0;
      uint32_t pr =
          static_cast<uint32_t>(std::clamp(r * fa * 255.0, 0.0, 255.0));
      uint32_t pg =
          static_cast<uint32_t>(std::clamp(g * fa * 255.0, 0.0, 255.0));
      uint32_t pb =
          static_cast<uint32_t>(std::clamp(b * fa * 255.0, 0.0, 255.0));
      row[x] = (a << 24) | (pr << 16) | (pg << 8) | pb;
    }
  }
  return ltk::Image::fromArgb32Premul(bytes.data(), w, h, stride);
}

ltk::Image IconTheme::getWorkspaceIcon(const std::string &nameOrPath,
                                       int pixelSize, const Color &tintColor,
                                       double colorization) {
  char colorBuf[16];
  std::snprintf(
      colorBuf, sizeof(colorBuf), "%02x%02x%02x",
      std::clamp(static_cast<int>(std::round(tintColor.r * 255.0)), 0, 255),
      std::clamp(static_cast<int>(std::round(tintColor.g * 255.0)), 0, 255),
      std::clamp(static_cast<int>(std::round(tintColor.b * 255.0)), 0, 255));
  std::string key = "ws|" + nameOrPath + "|" + std::to_string(pixelSize) + "|" +
                    colorBuf + "|" +
                    std::to_string(static_cast<int>(colorization * 100));
  if (auto it = imageCache_.find(key); it != imageCache_.end())
    return it->second;

  ltk::Image raw = getIcon(nameOrPath, pixelSize);
  if (!raw.valid()) {
    imageCache_[key] = {};
    return {};
  }
  ltk::Image tinted =
      makeDesaturatedOverlay(raw, pixelSize, 1.0, tintColor, colorization, true);
  if (!tinted.valid()) {
    imageCache_[key] = {};
    return {};
  }

  // Circular clip matching iconMask in Workspaces.qml
  ltk::Painter p = ltk::Painter::createOffscreen(pixelSize, pixelSize, 1.0);
  if (!p.valid()) {
    imageCache_[key] = tinted;
    return tinted;
  }
  p.clear();
  Rect r{0.0, 0.0, static_cast<double>(pixelSize),
         static_cast<double>(pixelSize)};
  p.clipRoundedRect(r, CornerRadii::pill());
  p.drawImage(tinted, r, ltk::ImageFit::Fill);
  ltk::Image out = p.snapshotImage();
  imageCache_[key] = out;
  return out;
}

ltk::Image IconTheme::getTrayIcon(const std::string &nameOrPath, int pixelSize,
                                  bool monochrome, const Color &overlayColor,
                                  const std::string &extraDir) {
  auto resolveWithExtra = [&]() -> std::string {
    if (!extraDir.empty()) {
      std::error_code ec;
      const char *exts[] = {".svg", ".png", ".xpm", ""};
      for (const char *ext : exts) {
        fs::path cand = fs::path(extraDir) / (nameOrPath + ext);
        if (fs::is_regular_file(cand, ec))
          return cand.string();
      }
    }
    return resolveIconPath(nameOrPath);
  };
  if (!monochrome) {
    std::string key = "raw:" + extraDir + ":" + nameOrPath + ":" +
                      std::to_string(pixelSize);
    if (auto it = imageCache_.find(key); it != imageCache_.end())
      return it->second;
    std::string path = resolveWithExtra();
    ltk::Image img =
        path.empty() ? ltk::Image{} : loadRawImage(path, pixelSize);
    imageCache_[key] = img;
    return img;
  }
  char colorBuf[16];
  std::snprintf(colorBuf, sizeof(colorBuf), "%02x%02x%02x",
                static_cast<int>(overlayColor.r * 255),
                static_cast<int>(overlayColor.g * 255),
                static_cast<int>(overlayColor.b * 255));
  std::string key = "tray|" + extraDir + "|" + nameOrPath + "|" +
                    std::to_string(pixelSize) + "|" + colorBuf;
  if (auto it = imageCache_.find(key); it != imageCache_.end())
    return it->second;

  std::string path = resolveWithExtra();
  ltk::Image raw = path.empty() ? ltk::Image{} : loadRawImage(path, pixelSize);
  if (!raw.valid()) {
    imageCache_[key] = {};
    return {};
  }
  ltk::Image out = raw.monochromeTinted(overlayColor, 0.8, 0.10);
  imageCache_[key] = out;
  return out;
}

ltk::Image IconTheme::getTrayFromImage(const ltk::Image &src,
                                       const std::string &cacheKey,
                                       int pixelSize, bool monochrome,
                                       const Color &overlayColor) {
  if (!src.valid())
    return {};
  if (!monochrome)
    return src;
  std::string key = "trayraw|" + cacheKey + "|" + std::to_string(pixelSize) +
                    "|" +
                    std::to_string(static_cast<int>(overlayColor.r * 255)) +
                    "," +
                    std::to_string(static_cast<int>(overlayColor.g * 255)) +
                    "," +
                    std::to_string(static_cast<int>(overlayColor.b * 255));
  if (auto it = imageCache_.find(key); it != imageCache_.end())
    return it->second;

  size_t lastColon = cacheKey.rfind(':');
  if (lastColon != std::string::npos) {
    std::string prefix = "trayraw|" + cacheKey.substr(0, lastColon + 1);
    for (auto cit = imageCache_.begin(); cit != imageCache_.end();) {
      if (cit->first.rfind(prefix, 0) == 0)
        cit = imageCache_.erase(cit);
      else
        ++cit;
    }
  }
  ltk::Painter p = ltk::Painter::createOffscreen(pixelSize, pixelSize, 1.0);
  if (!p.valid())
    return {};
  p.clear();
  p.drawImage(src, {0.0, 0.0, static_cast<double>(pixelSize),
                    static_cast<double>(pixelSize)},
              ltk::ImageFit::Contain);
  ltk::Image out = p.snapshotImage().monochromeTinted(overlayColor, 0.8, 0.10);
  imageCache_[key] = out;
  return out;
}

} // namespace lbar
