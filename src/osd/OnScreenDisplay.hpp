#pragma once

#include "bar/BarState.hpp"
#include "core/Types.hpp"

#include <logical-toolkit/SurfaceHost.hpp>

#include <cstdint>
#include <string>

namespace lbar::osd {

enum class OsdKind { Volume, Brightness, Gamma };

struct OsdViewState {
  OsdKind kind = OsdKind::Volume;
  double value = 0.0;
  double displayValue = 0.0;
  double from = 0.0;
  bool muted = false;
  bool tempActive = false;
  double openFrac = 1.0;
  std::string protectionMessage;
  double openSpatial = 1.0;
};

void renderOsd(ltk::Painter &p, const BarServices &svc, int winW, int winH,
               const OsdViewState &vs);

class OnScreenDisplay {
public:
  OnScreenDisplay(ltk::wayland::AppLoop &wl, BarServices &svc);
  ~OnScreenDisplay();

  void setOutput(ltk::wayland::OutputInfo *out) {
    if (output_ == out)
      return;
    output_ = out;
    if (surface_.isCreated())
      hideImmediate();
  }
  void setTheme(const ltk::Theme &theme) { host_.setTheme(theme); }
  void show(OsdKind kind, const std::string &protectionMsg = "");
  void hide();
  void hideImmediate();
  void applyConfig();
  bool isVisible() const { return surface_.isCreated(); }

  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void requestRedraw();

private:
  void syncTargetFromServices();

  ltk::wayland::AppLoop &wl_;
  BarServices &svc_;
  ltk::wayland::OutputInfo *output_ = nullptr;
  ltk::wayland::LayerSurface surface_;
  ltk::SurfaceHost host_;

  OsdViewState vs_{};
  uint64_t openGen_ = 0;
  uint64_t valGen_ = 0;
  bool showing_ = false;
  bool lastBottom_ = false;
  int lastCornerStyle_ = -1;
  bool lastBarOpen_ = true;
  uint64_t hideAtMs_ = 0;
};

} // namespace lbar::osd
