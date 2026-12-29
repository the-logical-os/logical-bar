#pragma once

#include "core/Types.hpp"
#include "ui/BarPrimitives.hpp"
#include "wayland/WaylandApp.hpp"

#include <logical-ui/LogicalUI.hpp>

#include <logical-pkg/LogicalPkg.hpp>

#include <cairo/cairo.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lbar::ui {

using lui::TextFieldController;

struct PackageCardSpec {
  std::string packageName;
  std::string displayName;
  std::string iconSymbol = "inventory_2";
  std::string installedSubtitle;
  std::string notInstalledSubtitle;
  std::string launchLabel; // empty = omit Launch button
};

class PackageManagerView {
public:
  explicit PackageManagerView(PackageCardSpec spec = {});

  void setSpec(PackageCardSpec spec);
  const PackageCardSpec &spec() const { return spec_; }

  void render(cairo_t *cr, const AppearancePalette &ap, const Rect &area,
              const lpkg::PackageState &pkgState, uint64_t nowMs);
  bool tick(uint64_t nowMs, const lpkg::PackageState &pkgState);
  uint64_t nextWakeupMs(uint64_t nowMs, const lpkg::PackageState &pkgState,
                        bool framePending) const;

  CursorKind handleMotion(double x, double y, uint64_t nowMs,
                          bool &outHoverChanged);
  void handleLeave(uint64_t nowMs);
  bool handleButton(uint32_t btn, bool pressed, double x, double y,
                    lpkg::PackageManager &pm,
                    const lpkg::PackageState &pkgState, uint64_t nowMs);
  bool handleKey(uint32_t keysym, uint32_t mods, const std::string &utf8,
                 lpkg::PackageManager &pm, const lpkg::PackageState &pkgState,
                 uint64_t nowMs);

  void resetPrompt();
  bool isPromptOpen() const { return pendingAction_ != lpkg::PackageAction::None; }

  void openPromptForSnapshot(lpkg::PackageAction action,
                             const std::string &demoPwd = "",
                             bool showError = false);
  void setShowDetailsLogForSnapshot(bool show) { showDetailsLog_ = show; }
  size_t hitCount() const { return hits_.size(); }

  std::function<void()> onLaunch;
  std::function<void()> onRequestRedraw;

private:
  enum class HitKind {
    None,
    InstallBtn,
    RemoveBtn,
    LaunchBtn,
    RefreshBtn,
    PasswordInput,
    PasswordEye,
    ConfirmBtn,
    CancelBtn,
    ToggleLogBtn,
    DismissFeedbackBtn,
  };

  struct HitZone {
    HitKind kind = HitKind::None;
    Rect rect{};
    int animId = 0;
  };

  void pushHit(HitKind kind, const Rect &r, int animId);
  HitZone hitTest(double x, double y) const;
  void submitPrompt(lpkg::PackageManager &pm,
                    const lpkg::PackageState &pkgState, uint64_t nowMs);
  void wipePasswordField();
  void requestRedraw();

  PackageCardSpec spec_{};
  TextFieldController passwordInput_;
  bool passwordVisible_ = false;
  bool passwordFocused_ = false;
  lpkg::PackageAction pendingAction_ = lpkg::PackageAction::None;
  lpkg::PackageAction awaitingAuthResultFor_ = lpkg::PackageAction::None;
  std::string localHintError_;
  bool showDetailsLog_ = false;

  HoverAnimSet hoverAnims_;
  SpringValue progressAnim_{0.0};
  bool progressInit_ = false;
  bool lastCaretVisible_ = true;
  int lastHoveredAnimId_ = 0;
  Rect passwordTextRect_{};
  double passwordScrollX_ = 0.0;
  std::vector<HitZone> hits_;
};

} // namespace lbar::ui
