#pragma once

#include "bar/BarState.hpp"
#include "sidebar_left/SidebarLeftRender.hpp"

#include <logical-toolkit/SurfaceHost.hpp>

#include <cstdint>
#include <functional>

namespace lbar::sl {

class SidebarLeft {
public:
  SidebarLeft(ltk::wayland::AppLoop &wl, BarServices &svc);
  ~SidebarLeft();

  void setOutput(ltk::wayland::OutputInfo *out) {
    if (output_ == out)
      return;
    output_ = out;
    if (open_ && !vs_.detached && layerSurface_.isCreated())
      close();
  }
  void setTheme(const ltk::Theme &theme) {
    layerHost_.setTheme(theme);
    xdgHost_.setTheme(theme);
  }
  void open();
  void close();
  void toggle();
  void toggleDetach();
  void toggleExtend();
  void togglePin();
  void applyConfig();
  bool isOpen() const { return open_; }

  void tick(double nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void requestRedraw();

  SidebarLeftViewState &viewState() { return vs_; }
  std::function<void()> onStateChanged;

private:
  void bindHost(ltk::SurfaceHost &host, ltk::wayland::SurfaceBase &surf);
  void createAttached();
  void createDetached();
  void destroyActiveSurfaces();
  void computeBarMargins(int32_t &outTop, int32_t &outBottom,
                         int32_t &outExclusiveZone) const;
  void updateLayerGeometry();
  void updateInputRect(bool allowCommit = true);
  void switchTab(int nextTab);
  void setLangDialogOpen(bool show, bool isTarget = false);
  void render(ltk::Painter &p, int w, int h);
  void handleMotion(double x, double y);
  void handleLeave();
  void handleButton(uint32_t btn, bool pressed, double x, double y);
  void handleAxis(double dx, double dy);
  void handleKey(uint32_t keysym, uint32_t mods, const std::string &utf8);

  ltk::wayland::AppLoop &wl_;
  BarServices &svc_;
  ltk::wayland::OutputInfo *output_ = nullptr;
  ltk::wayland::LayerSurface layerSurface_;
  ltk::SurfaceHost layerHost_;
  ltk::wayland::ToplevelSurface xdgWindow_;
  ltk::SurfaceHost xdgHost_;
  ltk::wayland::CursorKind desiredCursor_ = ltk::wayland::CursorKind::Default;
  bool pointerInside_ = false;
  SidebarLeftViewState vs_{};

  SpringValue widthAnim_{460.0};
  SpringValue tabLeft1_{0.0};
  SpringValue tabLeft2_{0.0};
  SpringValue tabRight1_{0.0};
  SpringValue tabRight2_{0.0};
  SpringValue langDialogAnim_{0.0};
  SpringValue langScrollAnim_{0.0};
  SpringValue targetLangAnim_{1.0};
  SpringValue sourceLangAnim_{1.0};
  bool tabIndInit_ = false;
  int lastTabIdx_ = -1;

  bool open_ = false;
  double lastTickMs_ = 0.0;
  double pointerX_ = 0.0;
  double pointerY_ = 0.0;
  int lastHoverAnimId_ = 0;
};

} // namespace lbar::sl
