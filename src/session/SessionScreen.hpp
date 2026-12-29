#pragma once

#include "bar/BarState.hpp"
#include "core/Types.hpp"
#include "ui/BarPrimitives.hpp"

#include <logical-toolkit/SurfaceHost.hpp>

#include <cstdint>

namespace lbar::session {

inline constexpr int kActionCount = 8;

struct SessionActionSpec {
  const char *id;
  const char *icon;
  const char *label;
};

struct SessionViewState {
  int focusedIdx = 0;       // 0..7, starts at 0 ("Lock")
  int hoveredIdx = -1;      // -1 or 0..7
  int pressedIdx = -1;      // mouse down button index
  int keyboardDownIdx = -1; // keyboard Enter pressed index
  double radii[kActionCount]{60, 30, 30, 30, 30, 30, 30, 30};
  double hovers[kActionCount]{};
  double subtitlePillW = 0.0; // <= 0 means auto-fit target text width
  bool downloadRunning = false;
  bool packageManagerRunning = false;
};

struct SessionLayout {
  Rect buttonRects[kActionCount]{};
  Rect subtitleRect{};
};

const SessionActionSpec *sessionActions();

SessionLayout renderSessionScreen(ltk::Painter &p, const BarServices &svc,
                                  int winW, int winH,
                                  const SessionViewState &vs);

class SessionScreen {
public:
  SessionScreen(ltk::wayland::AppLoop &wl, BarServices &svc);
  ~SessionScreen();

  void setOutput(ltk::wayland::OutputInfo *out) {
    if (output_ == out)
      return;
    output_ = out;
    if (open_ && surface_.isCreated())
      close();
  }
  void setTheme(const ltk::Theme &theme) { host_.setTheme(theme); }
  void open();
  void close();
  void toggle();
  bool isOpen() const { return open_; }

  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void requestRedraw();

private:
  void setFocused(int nextIdx);
  void closeAllWindows();
  void triggerAction(int idx);
  int hitAction(double x, double y) const;
  ltk::wayland::OutputInfo *resolveFocusedOutput() const;
  double measureSubtitleTargetW(int idx) const;

  ltk::wayland::AppLoop &wl_;
  BarServices &svc_;
  ltk::wayland::OutputInfo *output_ = nullptr;
  ltk::wayland::LayerSurface surface_;
  ltk::SurfaceHost host_;
  ltk::wayland::CursorKind desiredCursor_ = ltk::wayland::CursorKind::Default;
  bool pointerInside_ = false;

  bool open_ = false;
  uint64_t openGen_ = 0;
  int focusedIdx_ = 0;
  int hoveredIdx_ = -1;
  int pressedIdx_ = -1;
  int keyboardDownIdx_ = -1;
  bool downloadRunning_ = false;
  bool packageManagerRunning_ = false;

  SessionViewState vs_{};
  SessionLayout lastLayout_{};
};

} // namespace lbar::session
