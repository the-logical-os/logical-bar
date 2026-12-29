#pragma once

#include "core/Types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace lbar {

class IconTheme {
public:
  IconTheme();
  ~IconTheme();

  void init();
  void clearCaches();

  bool iconExists(const std::string &nameOrPath);
  std::string resolveIconPath(const std::string &nameOrPath);
  std::string resolveSymbolicAsset(const std::string &name);

  ltk::Image getIcon(const std::string &nameOrPath, int pixelSize);
  ltk::Image getTintedSymbolicAsset(const std::string &name, int pixelSize,
                                    const Color &color);
  // Circularly masked monochrome icon matching Workspaces.qml Colorizer
  ltk::Image getWorkspaceIcon(const std::string &nameOrPath, int pixelSize,
                              const Color &tintColor,
                              double colorization = 0.8);
  // Desaturated + overlay icon matching SysTrayItem.qml
  ltk::Image getTrayIcon(const std::string &nameOrPath, int pixelSize,
                         bool monochrome, const Color &overlayColor,
                         const std::string &extraDir = "");
  ltk::Image getTrayFromImage(const ltk::Image &src,
                              const std::string &cacheKey, int pixelSize,
                              bool monochrome, const Color &overlayColor);

private:
  std::string findInThemes(const std::string &iconName) const;
  ltk::Image loadRawImage(const std::string &filePath, int targetSize);
  ltk::Image makeDesaturatedOverlay(const ltk::Image &src, int size,
                                    double desat, const Color &overlay,
                                    double overlayAlpha,
                                    bool multiplyBlend = false);

  std::vector<std::string> themeSearchDirs_;
  std::vector<std::string> assetDirs_;
  std::unordered_map<std::string, std::string> pathCache_;
  std::unordered_map<std::string, ltk::Image> imageCache_;
};

} // namespace lbar
