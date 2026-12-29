#include "session/SessionScreen.hpp"

#include "ui/BarPrimitives.hpp"

#include <algorithm>
#include <cmath>
#include <csignal>
#include <limits>
#include <linux/input-event-codes.h>
#include <string>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace lbar::session {

namespace {

constexpr SessionActionSpec kActions[kActionCount] = {
    {"lock", "lock", "Lock"},
    {"suspend", "dark_mode", "Sleep"},
    {"logout", "logout", "Logout"},
    {"taskManager", "browse_activity", "Task Manager"},
    {"hibernate", "downloading", "Hibernate"},
    {"shutdown", "power_settings_new", "Shutdown"},
    {"reboot", "restart_alt", "Reboot"},
    {"firmware", "settings_applications", "Reboot to firmware settings"},
};

constexpr const char *kDownloadWarning =
    "There might be a download in progress. Check your Downloads folder.";
constexpr const char *kPkgMgrWarning = "Your package manager is running";

constexpr double kBtnSizeDefault = 120.0;
constexpr double kGridGap = 15.0;
constexpr double kColSpacing = 15.0;
constexpr double kWarnSpacing = 10.0;
constexpr double kPillPadH = 15.0;
constexpr double kPillPadV = 10.0;

void drawDescriptionPill(ltk::Painter &p, const AppearancePalette &ap,
                         const std::string &text, double centerX, double y,
                         double forcedWidth, const Color &bg, const Color &fg,
                         Rect *outRect = nullptr) {
  Vec2 tm = ui::measureUiText(&p, text, ap.fontFamily.main, ap.fontSize.small,
                              450);
  double pillH = tm.y + kPillPadV * 2.0;
  double targetW = tm.x + kPillPadH * 2.0;
  double pillW = (forcedWidth > 1.0) ? forcedWidth : targetW;
  Rect r{centerX - pillW * 0.5, y, pillW, pillH};
  if (outRect)
    *outRect = r;

  ltk::CornerRadii rad(ap.rounding.normal);
  p.fillRoundedRect(r, rad, bg);

  p.save();
  p.clipRoundedRect(r, rad);
  ui::UiTextOptions opts;
  opts.family = ap.fontFamily.main;
  opts.sizePx = ap.fontSize.small;
  opts.weight = 450;
  opts.align = ui::Align::Center;
  opts.elideRight = false;
  ui::drawUiText(p, text, fg, r, opts);
  p.restore();
}

} // namespace

const SessionActionSpec *sessionActions() { return kActions; }

SessionLayout renderSessionScreen(ltk::Painter &p, const BarServices &svc,
                                  int winW, int winH,
                                  const SessionViewState &vs) {
  SessionLayout layout{};
  const auto &ap = svc.cfg.appearance();
  const double dw = static_cast<double>(winW);
  const double dh = static_cast<double>(winH);

  // Exact SessionScreen.qml translucent background
  Color bg =
      Color::transparentize(ap.m3.m3background, ap.m3.darkmode ? 0.05 : 0.12);
  p.clear();
  p.fillRect(Rect{0.0, 0.0, dw, dh}, bg);

  // Measure header block
  const std::string titleText = "Session";
  const std::string instLine1 = "Arrow keys to navigate, Enter to select";
  const std::string instLine2 = "Esc or click anywhere to cancel";
  Vec2 titleM = ui::measureUiText(&p, titleText, ap.fontFamily.title,
                                  ap.fontSize.title, 550);
  Vec2 inst1M = ui::measureUiText(&p, instLine1, ap.fontFamily.main,
                                  ap.fontSize.normal, 450);
  Vec2 inst2M = ui::measureUiText(&p, instLine2, ap.fontFamily.main,
                                  ap.fontSize.normal, 450);
  double titleH = std::ceil(titleM.y);
  double instLineH = std::ceil(std::max(inst1M.y, inst2M.y));
  double headerH = titleH + instLineH * 2.0;

  // Compute 4x2 grid dimensions
  double btnSize = kBtnSizeDefault;
  double gap = kGridGap;
  double maxGridW = std::max(120.0, dw - 48.0);
  if (4.0 * btnSize + 3.0 * gap > maxGridW) {
    btnSize = std::max(64.0, (maxGridW - 3.0 * gap) / 4.0);
  }
  double gridW = 4.0 * btnSize + 3.0 * gap;
  double gridH = 2.0 * btnSize + gap;

  // Measure subtitle DescriptionLabel height
  int safeFocused = std::clamp(vs.focusedIdx, 0, kActionCount - 1);
  const std::string subLabel = kActions[safeFocused].label;
  Vec2 subM = ui::measureUiText(&p, subLabel, ap.fontFamily.main,
                                ap.fontSize.small, 450);
  double subPillH = subM.y + kPillPadV * 2.0;

  // Vertically center the entire contentColumn
  double totalContentH =
      headerH + kColSpacing + gridH + kColSpacing + subPillH;
  double colY = (dh - totalContentH) * 0.5;
  double centerX = dw * 0.5;

  // Draw header text
  ui::UiTextOptions titleOpts;
  titleOpts.family = ap.fontFamily.title;
  titleOpts.sizePx = ap.fontSize.title;
  titleOpts.weight = 550;
  titleOpts.align = ui::Align::Center;
  ui::drawUiText(p, titleText, ap.colors.colOnLayer0,
                 {0.0, colY, dw, titleH}, titleOpts);

  ui::UiTextOptions instOpts;
  instOpts.family = ap.fontFamily.main;
  instOpts.sizePx = ap.fontSize.normal;
  instOpts.weight = 450;
  instOpts.align = ui::Align::Center;
  ui::drawUiText(p, instLine1, ap.colors.colOnLayer0,
                 {0.0, colY + titleH, dw, instLineH}, instOpts);
  ui::drawUiText(p, instLine2, ap.colors.colOnLayer0,
                 {0.0, colY + titleH + instLineH, dw, instLineH}, instOpts);

  // Draw 4x2 grid of icon-only SessionActionButtons
  double gridX = centerX - gridW * 0.5;
  double gridY = colY + headerH + kColSpacing;
  for (int i = 0; i < kActionCount; ++i) {
    int row = i / 4;
    int col = i % 4;
    Rect rect{gridX + col * (btnSize + gap), gridY + row * (btnSize + gap),
              btnSize, btnSize};
    layout.buttonRects[i] = rect;

    double r = std::clamp(vs.radii[i], 0.0, btnSize * 0.5);
    double hov = std::clamp(vs.hovers[i], 0.0, 1.0);
    double hi = (i == vs.focusedIdx) ? 1.0 : hov;
    // Color::mix(a, b, pct) weights a by pct
    Color btnBg = Color::mix(ap.colors.colPrimary,
                             ap.colors.colSecondaryContainer, hi);
    if (i == vs.keyboardDownIdx)
      btnBg = ap.colors.colSecondaryContainerActive;
    else if (i == vs.pressedIdx)
      btnBg = ap.colors.colPrimaryActive;

    double fgHi = (i == vs.focusedIdx || i == vs.pressedIdx ||
                   i == vs.keyboardDownIdx)
                      ? 1.0
                      : hov;
    Color iconCol = Color::mix(ap.m3.m3onPrimary, ap.colors.colOnLayer0, fgHi);

    p.fillRoundedRect(rect, ltk::CornerRadii(r), btnBg);
    ui::drawSymbol(p, kActions[i].icon, 45.0, iconCol,
                   rect.x + rect.w * 0.5, rect.y + rect.h * 0.5);
  }

  // Draw subtitle DescriptionLabel pill
  double subY = gridY + gridH + kColSpacing;
  drawDescriptionPill(p, ap, subLabel, centerX, subY, vs.subtitlePillW,
                      ap.colors.colTooltip, ap.colors.colOnTooltip,
                      &layout.subtitleRect);

  // Draw warning pills below contentColumn
  double warnY = colY + totalContentH + kWarnSpacing;
  if (vs.downloadRunning) {
    Rect wr{};
    drawDescriptionPill(p, ap, kDownloadWarning, centerX, warnY, 0.0,
                        ap.m3.m3errorContainer, ap.m3.m3onErrorContainer, &wr);
    warnY += wr.h + kWarnSpacing;
  }
  if (vs.packageManagerRunning) {
    drawDescriptionPill(p, ap, kPkgMgrWarning, centerX, warnY, 0.0,
                        ap.m3.m3errorContainer, ap.m3.m3onErrorContainer);
  }

  // Hover tooltip (matching StyledToolTip in SessionActionButton.qml)
  if (vs.hoveredIdx >= 0 && vs.hoveredIdx < kActionCount) {
    const Rect &hr = layout.buttonRects[vs.hoveredIdx];
    ui::drawStyledTooltip(p, ap, kActions[vs.hoveredIdx].label,
                          hr.x + hr.w * 0.5, hr.y + hr.h + 6.0, true, 320.0);
  }

  return layout;
}

SessionScreen::SessionScreen(ltk::wayland::AppLoop &wl, BarServices &svc)
    : wl_(wl), svc_(svc), surface_(wl), host_(wl, surface_, svc.cfg.theme()) {
  host_.setBuild([this](ltk::UiContext &ui) {
    if (!open_)
      return;
    const double baseR = svc_.cfg.appearance().rounding.verylarge;
    vs_.focusedIdx = focusedIdx_;
    vs_.hoveredIdx = hoveredIdx_;
    vs_.pressedIdx = pressedIdx_;
    vs_.keyboardDownIdx = keyboardDownIdx_;
    vs_.downloadRunning = downloadRunning_;
    vs_.packageManagerRunning = packageManagerRunning_;
    std::string gen = std::to_string(openGen_);
    for (int i = 0; i < kActionCount; ++i) {
      double initR = (i == 0) ? 60.0 : baseR;
      double tgtR = (i == focusedIdx_ || i == pressedIdx_) ? 60.0 : baseR;
      vs_.radii[i] = ui.animateFrom("r_" + gen + "_" + std::to_string(i), initR,
                                    tgtR, motion::spatialFast());
      vs_.hovers[i] =
          ui.animateFrom("h_" + gen + "_" + std::to_string(i), 0.0,
                         (i == hoveredIdx_) ? 1.0 : 0.0,
                         motion::effectsDefault());
    }
    double tgtPillW = measureSubtitleTargetW(focusedIdx_);
    vs_.subtitlePillW = ui.animateFrom("pillW_" + gen, tgtPillW, tgtPillW,
                                       motion::spatialDefault());

    ui.canvas(
        ltk::SizeSpec::Fill(), ltk::SizeSpec::Fill(),
        [this](ltk::Painter &p, ltk::Rect r) {
          lastLayout_ = renderSessionScreen(p, svc_,
                                            static_cast<int>(std::round(r.w)),
                                            static_cast<int>(std::round(r.h)),
                                            vs_);
        },
        "session_canvas");
  });

  auto hostPaint = surface_.onPaint;
  surface_.onPaint = [this, hostPaint = std::move(hostPaint)](
                         const ltk::wayland::PixelBufferView &buf) {
    if (hostPaint)
      hostPaint(buf);
    if (pointerInside_)
      wl_.setCursor(desiredCursor_);
  };

  surface_.onPointerEnter = [this](double x, double y) {
    pointerInside_ = true;
    int idx = hitAction(x, y);
    if (idx != hoveredIdx_) {
      hoveredIdx_ = idx;
      desiredCursor_ = idx >= 0 ? ltk::wayland::CursorKind::Pointer
                                : ltk::wayland::CursorKind::Default;
      wl_.setCursor(desiredCursor_);
      requestRedraw();
    }
  };

  host_.onBeforePointerMotion = [this](double x, double y) {
    pointerInside_ = true;
    int idx = hitAction(x, y);
    if (idx != hoveredIdx_) {
      hoveredIdx_ = idx;
      desiredCursor_ = idx >= 0 ? ltk::wayland::CursorKind::Pointer
                                : ltk::wayland::CursorKind::Default;
      wl_.setCursor(desiredCursor_);
      requestRedraw();
    }
    return true;
  };

  host_.onBeforePointerLeave = [this]() {
    pointerInside_ = false;
    if (hoveredIdx_ != -1) {
      hoveredIdx_ = -1;
      desiredCursor_ = ltk::wayland::CursorKind::Default;
      wl_.setCursor(desiredCursor_);
      requestRedraw();
    }
  };

  host_.onBeforePointerButton =
      [this](const ltk::wayland::PointerButtonEvent &ev) {
        if (ev.button != BTN_LEFT)
          return true;
        if (ev.pressed) {
          int idx = hitAction(ev.x, ev.y);
          if (idx >= 0) {
            pressedIdx_ = idx;
            requestRedraw();
          } else {
            close();
          }
        } else if (pressedIdx_ >= 0) {
          int idx = pressedIdx_;
          pressedIdx_ = -1;
          int releaseIdx = hitAction(ev.x, ev.y);
          if (releaseIdx == idx) {
            close();
            triggerAction(idx);
          } else {
            requestRedraw();
          }
        }
        return true;
      };

  host_.onBeforeKey = [this](const ltk::wayland::KeyEvent &ev) {
    if (!ev.pressed)
      return true;
    uint32_t keysym = ev.keysym;
    if (keysym == XKB_KEY_Escape) {
      close();
    } else if (keysym == XKB_KEY_Left) {
      if ((focusedIdx_ % 4) > 0)
        setFocused(focusedIdx_ - 1);
    } else if (keysym == XKB_KEY_Right) {
      if ((focusedIdx_ % 4) < 3)
        setFocused(focusedIdx_ + 1);
    } else if (keysym == XKB_KEY_Up) {
      if ((focusedIdx_ / 4) > 0)
        setFocused(focusedIdx_ - 4);
    } else if (keysym == XKB_KEY_Down) {
      if ((focusedIdx_ / 4) < 1)
        setFocused(focusedIdx_ + 4);
    } else if (keysym == XKB_KEY_Tab) {
      setFocused((focusedIdx_ + 1) % kActionCount);
    } else if (keysym == XKB_KEY_ISO_Left_Tab) {
      setFocused((focusedIdx_ + kActionCount - 1) % kActionCount);
    } else if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
      int idx = focusedIdx_;
      close();
      triggerAction(idx);
    }
    return true;
  };
}

SessionScreen::~SessionScreen() { surface_.destroy(); }

ltk::wayland::OutputInfo *SessionScreen::resolveFocusedOutput() const {
  std::string monName = svc_.hyprland.activeWorkspaceMonitor();
  if (!monName.empty()) {
    for (const auto &out : wl_.outputs()) {
      if (out->name == monName)
        return out.get();
    }
  }
  return output_;
}

double SessionScreen::measureSubtitleTargetW(int idx) const {
  const auto &ap = svc_.cfg.appearance();
  int safeIdx = std::clamp(idx, 0, kActionCount - 1);
  Vec2 m = ui::measureUiText(nullptr, kActions[safeIdx].label,
                             ap.fontFamily.main, ap.fontSize.small, 450);
  return m.x + kPillPadH * 2.0;
}

void SessionScreen::setFocused(int nextIdx) {
  int clamped = std::clamp(nextIdx, 0, kActionCount - 1);
  if (clamped == focusedIdx_)
    return;
  focusedIdx_ = clamped;
  requestRedraw();
}

void SessionScreen::open() {
  if (open_)
    return;
  open_ = true;
  uint64_t gen = ++openGen_;
  focusedIdx_ = 0;
  hoveredIdx_ = -1;
  pressedIdx_ = -1;
  keyboardDownIdx_ = -1;
  pointerInside_ = false;
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  downloadRunning_ = false;
  packageManagerRunning_ = false;

  ltk::wayland::OutputInfo *targetOut = resolveFocusedOutput();
  ltk::wayland::LayerSurfaceConfig lcfg;
  lcfg.output = targetOut ? targetOut->output : nullptr;
  lcfg.layer = ltk::wayland::Layer::Overlay;
  lcfg.anchor = ltk::wayland::Anchor::Top | ltk::wayland::Anchor::Bottom |
                ltk::wayland::Anchor::Left | ltk::wayland::Anchor::Right;
  lcfg.width = 0;
  lcfg.height = 0;
  lcfg.ns = "quickshell:session";
  lcfg.keyboard = ltk::wayland::KeyboardInteractivity::Exclusive;
  lcfg.exclusiveZone = -1;
  surface_.create(lcfg);
  host_.requestRedraw();

  svc_.runner.runAsync(
      {"bash", "-c",
       "pidof curl wget aria2c yt-dlp || ls ~/Downloads 2>/dev/null | grep -E "
       "'\\.crdownload$|\\.part$'"},
      [this, gen](int exitCode, std::string) {
        if (gen == openGen_ && open_ && exitCode == 0) {
          downloadRunning_ = true;
          requestRedraw();
        }
      });
  svc_.runner.runAsync(
      {"bash", "-c",
       "pidof yay paru dnf zypper apt apx xbps snap apk yum epsi pikman || ls "
       "/var/lib/pacman/db.lck"},
      [this, gen](int exitCode, std::string) {
        if (gen == openGen_ && open_ && exitCode == 0) {
          packageManagerRunning_ = true;
          requestRedraw();
        }
      });
}

void SessionScreen::close() {
  if (!open_)
    return;
  open_ = false;
  ++openGen_;
  hoveredIdx_ = -1;
  pressedIdx_ = -1;
  keyboardDownIdx_ = -1;
  pointerInside_ = false;
  desiredCursor_ = ltk::wayland::CursorKind::Default;
  wl_.setCursor(ltk::wayland::CursorKind::Default);
  surface_.destroy();
}

void SessionScreen::toggle() {
  if (open_)
    close();
  else
    open();
}

void SessionScreen::tick(uint64_t) {}

uint64_t SessionScreen::nextWakeupMs(uint64_t) const {
  return std::numeric_limits<uint64_t>::max();
}

void SessionScreen::requestRedraw() {
  if (open_ && surface_.isCreated())
    host_.requestRedraw();
}

void SessionScreen::closeAllWindows() {
  pid_t self = getpid();
  for (const auto &c : svc_.hyprland.clients()) {
    if (c.pid > 1 && c.pid != static_cast<int>(self))
      kill(c.pid, SIGTERM);
  }
}

void SessionScreen::triggerAction(int idx) {
  if (idx < 0 || idx >= kActionCount)
    return;
  const std::string id(kActions[idx].id);
  if (id == "lock") {
    svc_.runner.spawnDetached({"loginctl", "lock-session"});
  } else if (id == "suspend") {
    svc_.runner.spawnDetached(
        {"bash", "-c", "systemctl suspend || loginctl suspend"});
  } else if (id == "logout") {
    closeAllWindows();
    svc_.runner.spawnDetached(
        {"bash", "-c", "pkill -i Hyprland || hyprctl dispatch exit"});
  } else if (id == "taskManager") {
    std::string cmd = svc_.cfg.config().appTaskManager;
    if (cmd.empty())
      cmd = "plasma-systemmonitor --page-name Processes";
    svc_.runner.spawnDetached({"bash", "-c", cmd});
  } else if (id == "hibernate") {
    svc_.runner.spawnDetached(
        {"bash", "-c", "systemctl hibernate || loginctl hibernate"});
  } else if (id == "shutdown") {
    closeAllWindows();
    svc_.runner.spawnDetached(
        {"bash", "-c", "systemctl poweroff || loginctl poweroff"});
  } else if (id == "reboot") {
    closeAllWindows();
    svc_.runner.spawnDetached(
        {"bash", "-c", "reboot || loginctl reboot"});
  } else if (id == "firmware") {
    closeAllWindows();
    svc_.runner.spawnDetached(
        {"bash", "-c",
         "systemctl reboot --firmware-setup || loginctl reboot "
         "--firmware-setup"});
  }
}

int SessionScreen::hitAction(double x, double y) const {
  for (int i = 0; i < kActionCount; ++i) {
    const auto &r = lastLayout_.buttonRects[i];
    if (r.w > 0.0 && r.h > 0.0 && x >= r.x && x <= r.x + r.w && y >= r.y &&
        y <= r.y + r.h) {
      return i;
    }
  }
  return -1;
}

} // namespace lbar::session
