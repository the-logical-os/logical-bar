#include "ui/PackageManagerView.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace lbar::ui {

namespace {

constexpr int kAnimInstall = 1;
constexpr int kAnimRemove = 2;
constexpr int kAnimLaunch = 3;
constexpr int kAnimRefresh = 4;
constexpr int kAnimPasswordEye = 5;
constexpr int kAnimConfirm = 6;
constexpr int kAnimCancel = 7;
constexpr int kAnimToggleLog = 8;
constexpr int kAnimDismissFeedback = 9;

constexpr size_t kMaxVisibleLogLines = 6;
constexpr double kLogLineH = 16.0;
constexpr double kLogCardPad = 10.0;

size_t utf8CodepointCount(const std::string &s, size_t maxBytes) {
  size_t lim = std::min(s.size(), maxBytes);
  size_t count = 0;
  for (size_t i = 0; i < lim; ++i) {
    if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80)
      ++count;
  }
  return count;
}

std::string makeBulletMask(size_t n) {
  std::string out;
  out.reserve(n * 3);
  for (size_t i = 0; i < n; ++i)
    out += "\xE2\x80\xA2"; // •
  return out;
}

std::string stageIcon(lpkg::DnfStage stage) {
  switch (stage) {
  case lpkg::DnfStage::Checking:
    return "search";
  case lpkg::DnfStage::Authenticating:
    return "lock";
  case lpkg::DnfStage::LoadingMetadata:
    return "sync";
  case lpkg::DnfStage::Resolving:
    return "account_tree";
  case lpkg::DnfStage::Downloading:
    return "downloading";
  case lpkg::DnfStage::Verifying:
    return "verified_user";
  case lpkg::DnfStage::Preparing:
    return "build";
  case lpkg::DnfStage::Installing:
    return "install_desktop";
  case lpkg::DnfStage::Removing:
    return "delete";
  case lpkg::DnfStage::RunningScriptlets:
    return "terminal";
  case lpkg::DnfStage::Cleanup:
    return "cleaning_services";
  case lpkg::DnfStage::Completed:
    return "check_circle";
  case lpkg::DnfStage::Failed:
    return "error";
  case lpkg::DnfStage::Cancelled:
    return "cancel";
  case lpkg::DnfStage::Idle:
    return "inventory_2";
  }
  return "hourglass_top";
}

void drawProgressBar(ltk::Painter &p, const AppearancePalette &ap, double x,
                     double y, double w, double h, double value,
                     bool indeterminate, const Color &fillColor,
                     uint64_t nowMs) {
  double r = h * 0.5;
  CornerRadii rad = CornerRadii::all(r);
  p.fillRoundedRect({x, y, w, h}, rad, ap.m3.m3outlineVariant.withAlpha(0.55));
  p.save();
  p.clipRoundedRect({x, y, w, h}, rad);
  if (indeterminate) {
    double phase = (nowMs == 0)
                       ? 0.35
                       : std::fmod(static_cast<double>(nowMs) / 1500.0, 1.0);
    double s1 = phase * 1.35 - 0.35;
    double l1 = 0.28;
    double s2 = std::fmod(phase + 0.55, 1.0) * 1.25 - 0.25;
    double l2 = 0.18;
    p.fillRoundedRect({x + s1 * w, y, l1 * w, h}, rad, fillColor);
    p.fillRoundedRect({x + s2 * w, y, l2 * w, h}, rad, fillColor);
  } else {
    double clamped = std::clamp(value, 0.0, 1.0);
    if (clamped > 0.005) {
      double fw = std::max(h, w * clamped);
      p.fillRoundedRect({x, y, fw, h}, rad, fillColor);
    }
  }
  p.restore();
}

int pipelineStepForStage(lpkg::DnfStage stage, lpkg::PackageAction action) {
  if (action == lpkg::PackageAction::Remove) {
    switch (stage) {
    case lpkg::DnfStage::Authenticating:
      return 0;
    case lpkg::DnfStage::LoadingMetadata:
    case lpkg::DnfStage::Resolving:
      return 1;
    case lpkg::DnfStage::Downloading:
    case lpkg::DnfStage::Verifying:
    case lpkg::DnfStage::Preparing:
    case lpkg::DnfStage::Removing:
    case lpkg::DnfStage::RunningScriptlets:
      return 2;
    case lpkg::DnfStage::Cleanup:
    case lpkg::DnfStage::Completed:
      return 3;
    default:
      return 0;
    }
  }
  switch (stage) {
  case lpkg::DnfStage::Authenticating:
    return 0;
  case lpkg::DnfStage::LoadingMetadata:
  case lpkg::DnfStage::Resolving:
    return 1;
  case lpkg::DnfStage::Downloading:
  case lpkg::DnfStage::Verifying:
    return 2;
  case lpkg::DnfStage::Preparing:
  case lpkg::DnfStage::Installing:
  case lpkg::DnfStage::RunningScriptlets:
    return 3;
  case lpkg::DnfStage::Cleanup:
  case lpkg::DnfStage::Completed:
    return 4;
  default:
    return 0;
  }
}

void drawLogCard(ltk::Painter &p, const AppearancePalette &ap, double x, double y,
                 double w, const std::vector<std::string> &logLines) {
  size_t count = std::min(logLines.size(), kMaxVisibleLogLines);
  if (count == 0)
    return;
  double h = kLogCardPad * 2.0 + static_cast<double>(count) * kLogLineH;
  p.fillRoundedRect({x, y, w, h}, CornerRadii::all(12.0),
                    ap.m3.m3surfaceContainerLowest);
  p.strokeRoundedRect({x, y, w, h}, CornerRadii::all(12.0),
                      ap.colors.colOutlineVariant.withAlpha(0.45), 1.0);
  UiTextOptions lo;
  lo.family = ap.fontFamily.monospace;
  lo.sizePx = 11.0;
  lo.weight = 400;
  lo.elideRight = true;
  size_t startIdx = logLines.size() - count;
  double ly = y + kLogCardPad;
  for (size_t i = 0; i < count; ++i) {
    drawUiText(p, logLines[startIdx + i], ap.colors.colSubtext,
               Rect{x + 10.0, ly, w - 20.0, kLogLineH}, lo);
    ly += kLogLineH;
  }
}

double logCardHeight(const std::vector<std::string> &logLines) {
  size_t count = std::min(logLines.size(), kMaxVisibleLogLines);
  if (count == 0)
    return 0.0;
  return kLogCardPad * 2.0 + static_cast<double>(count) * kLogLineH;
}

double measurePillButtonWidth(const ltk::Painter *p,
                              const AppearancePalette &ap,
                              const std::string &label, bool hasIcon) {
  double tw =
      measureUiText(p, label, ap.fontFamily.main, ap.fontSize.small, 500).x;
  return std::max(88.0, tw + (hasIcon ? 50.0 : 32.0));
}

void drawIconLabelPill(ltk::Painter &p, const AppearancePalette &ap,
                       const Rect &r, const std::string &icon,
                       const std::string &label, const Color &bg,
                       const Color &hoverBg, const Color &activeBg,
                       const Color &fg, double hover, double press) {
  drawRippleButton(p, r, r.h * 0.5, bg, hoverBg, activeBg, hover, press);
  double tw =
      measureUiText(&p, label, ap.fontFamily.main, ap.fontSize.small, 500).x;
  double iconPart = icon.empty() ? 0.0 : 22.0;
  double totalW = iconPart + tw;
  double sx = r.x + (r.w - totalW) * 0.5;
  if (!icon.empty()) {
    drawSymbol(p, icon, 18.0, fg, sx + 8.0, r.y + r.h * 0.5, 0.0);
    sx += iconPart;
  }
  UiTextOptions opts;
  opts.family = ap.fontFamily.main;
  opts.sizePx = ap.fontSize.small;
  opts.weight = 500;
  opts.elideRight = false;
  drawUiText(p, label, fg, Rect{sx, r.y, tw + 4.0, r.h}, opts);
}

} // namespace

PackageManagerView::PackageManagerView(PackageCardSpec spec)
    : spec_(std::move(spec)) {}

void PackageManagerView::setSpec(PackageCardSpec spec) {
  if (spec_.packageName != spec.packageName) {
    resetPrompt();
    progressInit_ = false;
    progressAnim_.setImmediate(0.0);
    showDetailsLog_ = false;
    awaitingAuthResultFor_ = lpkg::PackageAction::None;
  }
  spec_ = std::move(spec);
}

void PackageManagerView::pushHit(HitKind kind, const Rect &r, int animId) {
  hits_.push_back({kind, r, animId});
}

PackageManagerView::HitZone PackageManagerView::hitTest(double x,
                                                        double y) const {
  for (int i = static_cast<int>(hits_.size()) - 1; i >= 0; --i) {
    if (hits_[i].rect.contains(x, y))
      return hits_[i];
  }
  return {};
}

void PackageManagerView::wipePasswordField() {
  std::string copy = passwordInput_.text();
  lpkg::secureWipe(copy);
  passwordInput_.clear();
  passwordScrollX_ = 0.0;
  passwordVisible_ = false;
}

void PackageManagerView::resetPrompt() {
  wipePasswordField();
  passwordFocused_ = false;
  pendingAction_ = lpkg::PackageAction::None;
  localHintError_.clear();
}

void PackageManagerView::requestRedraw() {
  if (onRequestRedraw)
    onRequestRedraw();
}

void PackageManagerView::openPromptForSnapshot(lpkg::PackageAction action,
                                               const std::string &demoPwd,
                                               bool showError) {
  pendingAction_ = action;
  passwordVisible_ = false;
  passwordFocused_ = (action != lpkg::PackageAction::None);
  passwordInput_.setText(demoPwd, true);
  localHintError_ =
      showError ? "Incorrect sudo password. Please try again." : "";
}

bool PackageManagerView::tick(uint64_t nowMs,
                              const lpkg::PackageState &pkgState) {
  bool dirty = false;

  if (hoverAnims_.tick(nowMs, true))
    dirty = true;

  // Automatically re-open password prompt on sudo authentication failure.
  if (awaitingAuthResultFor_ != lpkg::PackageAction::None &&
      !pkgState.isBusy()) {
    lpkg::PackageAction prevAction = awaitingAuthResultFor_;
    awaitingAuthResultFor_ = lpkg::PackageAction::None;
    if (pkgState.lastAuthFailed) {
      pendingAction_ = prevAction;
      wipePasswordField();
      passwordFocused_ = !pkgState.passwordlessSudo;
      localHintError_ = pkgState.lastError.empty()
                            ? "Incorrect sudo password. Please try again."
                            : pkgState.lastError;
      dirty = true;
    }
  }

  if (pkgState.isBusy()) {
    if (pkgState.progress.overallProgress >= 0.0) {
      double target = std::clamp(pkgState.progress.overallProgress, 0.0, 1.0);
      if (!progressInit_) {
        progressInit_ = true;
        progressAnim_.setImmediate(target);
        dirty = true;
      } else {
        dirty |=
            motion::driveSpring(progressAnim_, target, motion::effectsDefault(),
                                nowMs);
      }
    } else {
      progressInit_ = false;
    }
    // Continuous loading indicator / indeterminate bar animation.
    dirty = true;
  } else {
    progressInit_ = false;
    if (pkgState.status == lpkg::PackageStatus::Unknown ||
        pkgState.status == lpkg::PackageStatus::Checking) {
      dirty = true;
    }
  }

  if (isPromptOpen() && passwordFocused_ && !pkgState.passwordlessSudo) {
    bool caretVis = ((nowMs / 530) % 2) == 0;
    if (caretVis != lastCaretVisible_) {
      lastCaretVisible_ = caretVis;
      dirty = true;
    }
  }

  return dirty;
}

uint64_t PackageManagerView::nextWakeupMs(uint64_t nowMs,
                                          const lpkg::PackageState &pkgState,
                                          bool framePending) const {
  if (pkgState.isBusy() || pkgState.status == lpkg::PackageStatus::Unknown ||
      pkgState.status == lpkg::PackageStatus::Checking ||
      hoverAnims_.running() || progressAnim_.running()) {
    return framePending ? std::numeric_limits<uint64_t>::max() : 0;
  }
  if (isPromptOpen() && passwordFocused_ && !pkgState.passwordlessSudo) {
    uint64_t rem = 530 - (nowMs % 530);
    return std::max<uint64_t>(1, rem);
  }
  return std::numeric_limits<uint64_t>::max();
}

ltk::wayland::CursorKind PackageManagerView::handleMotion(double x, double y,
                                                          uint64_t nowMs,
                                                          bool &outHoverChanged) {
  auto hit = hitTest(x, y);
  hoverAnims_.setHovered(hit.animId, nowMs);
  outHoverChanged = (hit.animId != lastHoveredAnimId_);
  lastHoveredAnimId_ = hit.animId;
  if (hit.kind == HitKind::PasswordInput)
    return ltk::wayland::CursorKind::Text;
  if (hit.kind != HitKind::None)
    return ltk::wayland::CursorKind::Pointer;
  return ltk::wayland::CursorKind::Default;
}

void PackageManagerView::handleLeave(uint64_t nowMs) {
  lastHoveredAnimId_ = 0;
  hoverAnims_.onPointerLeave(nowMs);
}

void PackageManagerView::submitPrompt(lpkg::PackageManager &pm,
                                      const lpkg::PackageState &pkgState,
                                      uint64_t nowMs) {
  (void)nowMs;
  if (pendingAction_ == lpkg::PackageAction::None)
    return;
  std::string pwd = passwordInput_.text();
  if (!pkgState.passwordlessSudo && pwd.empty()) {
    lpkg::secureWipe(pwd);
    localHintError_ = "Please enter your sudo password.";
    passwordFocused_ = true;
    requestRedraw();
    return;
  }
  lpkg::PackageAction act = pendingAction_;
  awaitingAuthResultFor_ = act;
  showDetailsLog_ = false;
  resetPrompt();
  bool started = pm.startAction(act, spec_.packageName, std::move(pwd));
  lpkg::secureWipe(pwd);
  if (!started) {
    awaitingAuthResultFor_ = lpkg::PackageAction::None;
  }
  requestRedraw();
}

bool PackageManagerView::handleButton(uint32_t btn, bool pressed, double x,
                                      double y, lpkg::PackageManager &pm,
                                      const lpkg::PackageState &pkgState,
                                      uint64_t nowMs) {
  if (btn != BTN_LEFT)
    return false;
  if (!pressed) {
    hoverAnims_.setPressed(0, false, nowMs);
    requestRedraw();
    return false;
  }

  auto hit = hitTest(x, y);
  hoverAnims_.setPressed(hit.animId, true, nowMs);
  if (hit.kind == HitKind::None) {
    if (passwordFocused_) {
      passwordFocused_ = false;
      requestRedraw();
    }
    return false;
  }

  switch (hit.kind) {
  case HitKind::InstallBtn:
    pendingAction_ = lpkg::PackageAction::Install;
    localHintError_.clear();
    wipePasswordField();
    passwordFocused_ = !pkgState.passwordlessSudo;
    pm.clearFeedback(spec_.packageName);
    break;
  case HitKind::RemoveBtn:
    pendingAction_ = lpkg::PackageAction::Remove;
    localHintError_.clear();
    wipePasswordField();
    passwordFocused_ = !pkgState.passwordlessSudo;
    pm.clearFeedback(spec_.packageName);
    break;
  case HitKind::LaunchBtn:
    if (onLaunch)
      onLaunch();
    break;
  case HitKind::RefreshBtn:
    pm.checkInstalled(spec_.packageName, true);
    break;
  case HitKind::PasswordInput: {
    passwordFocused_ = true;
    size_t endPos = passwordInput_.text().size();
    passwordInput_.setSelection(endPos, endPos);
    break;
  }
  case HitKind::PasswordEye:
    passwordVisible_ = !passwordVisible_;
    passwordFocused_ = true;
    break;
  case HitKind::ConfirmBtn:
    submitPrompt(pm, pkgState, nowMs);
    return true;
  case HitKind::CancelBtn:
    resetPrompt();
    break;
  case HitKind::ToggleLogBtn:
    showDetailsLog_ = !showDetailsLog_;
    break;
  case HitKind::DismissFeedbackBtn:
    pm.clearFeedback(spec_.packageName);
    showDetailsLog_ = false;
    break;
  default:
    return false;
  }
  requestRedraw();
  return true;
}

bool PackageManagerView::handleKey(uint32_t keysym, uint32_t mods,
                                   const std::string &utf8,
                                   lpkg::PackageManager &pm,
                                   const lpkg::PackageState &pkgState,
                                   uint64_t nowMs) {
  if (!isPromptOpen())
    return false;

  if (keysym == XKB_KEY_Escape) {
    resetPrompt();
    requestRedraw();
    return true;
  }

  if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
    submitPrompt(pm, pkgState, nowMs);
    return true;
  }

  if (pkgState.passwordlessSudo)
    return false;

  bool ctrl = (mods & ltk::wayland::kModCtrl) != 0;
  // Never allow copying/cutting a masked password to clipboard.
  if (ctrl && !passwordVisible_ &&
      (keysym == XKB_KEY_c || keysym == XKB_KEY_C || keysym == XKB_KEY_x ||
       keysym == XKB_KEY_X)) {
    return true;
  }

  if (!passwordFocused_)
    passwordFocused_ = true;

  if (passwordInput_.handleKey(keysym, mods, utf8, false, nowMs)) {
    if (!localHintError_.empty())
      localHintError_.clear();
    requestRedraw();
    return true;
  }
  return false;
}

void PackageManagerView::render(ltk::Painter &p, const AppearancePalette &ap,
                                const Rect &area,
                                const lpkg::PackageState &pkgState,
                                uint64_t nowMs) {
  hits_.clear();
  const double cardW = std::clamp(area.w - 32.0, 220.0, 380.0);
  const double cx = area.x + area.w * 0.5;
  const double colX = cx - cardW * 0.5;

  // --- CHECKING STATE ---
  if (!pkgState.isBusy() &&
      (pkgState.status == lpkg::PackageStatus::Unknown ||
       pkgState.status == lpkg::PackageStatus::Checking)) {
    double totalH = 74.0 + 18.0 + 28.0 + 24.0 + 14.0 + 4.0;
    double y = std::max(area.y + 16.0, area.y + (area.h - totalH) * 0.5);
    drawExpressiveLoadingIndicator(p, cx, y + 36.0, 34.0, nowMs,
                                   ap.colors.colSecondaryContainer,
                                   ap.colors.colOnSecondaryContainer);
    y += 92.0;

    UiTextOptions tOpts;
    tOpts.family = ap.fontFamily.title;
    tOpts.sizePx = 19.0;
    tOpts.weight = 500;
    tOpts.align = Align::Center;
    drawUiText(p, spec_.displayName, ap.m3.m3onSurface,
               Rect{colX, y, cardW, 26.0}, tOpts);
    y += 30.0;

    UiTextOptions dOpts;
    dOpts.family = ap.fontFamily.main;
    dOpts.sizePx = ap.fontSize.small;
    dOpts.weight = 400;
    dOpts.align = Align::Center;
    drawUiText(p, "Checking package status\xE2\x80\xA6", ap.colors.colSubtext,
               Rect{colX, y, cardW, 22.0}, dOpts);
    y += 32.0;

    double barW = std::min(200.0, cardW - 40.0);
    drawProgressBar(p, ap, cx - barW * 0.5, y, barW, 4.0, 0.0, true,
                    ap.colors.colPrimary, nowMs);
    return;
  }

  // --- BUSY (INSTALLING / REMOVING) STATE ---
  if (pkgState.isBusy()) {
    const bool isInstall = (pkgState.activeAction == lpkg::PackageAction::Install);
    const Color indBg = isInstall ? ap.colors.colPrimaryContainer
                                  : ap.colors.colErrorContainer;
    const Color indFg = isInstall ? ap.colors.colOnPrimaryContainer
                                  : ap.colors.colOnErrorContainer;
    const Color accent = isInstall ? ap.colors.colPrimary : ap.colors.colError;
    const Color activePillBg = isInstall ? ap.colors.colPrimaryContainer
                                         : ap.colors.colErrorContainer;
    const Color activePillFg = isInstall ? ap.colors.colOnPrimaryContainer
                                         : ap.colors.colOnErrorContainer;

    const auto &prog = pkgState.progress;
    const std::string detailStr =
        !prog.currentItem.empty() ? prog.currentItem : prog.detailLine;
    double detailH =
        detailStr.empty()
            ? 0.0
            : std::min(38.0, measureUiTextWrapped(detailStr, ap.fontFamily.main,
                                                  ap.fontSize.smaller,
                                                  cardW - 32.0, 400)
                                 .y +
                                 6.0);
    bool hasLog = !prog.recentLog.empty();
    double logH = (showDetailsLog_ && hasLog) ? (8.0 + logCardHeight(prog.recentLog)) : 0.0;
    double stageCardH = 16.0 + 24.0 + 12.0 + 6.0 + 14.0 + 24.0 +
                        (detailH > 0.0 ? (10.0 + detailH) : 0.0) +
                        (hasLog ? (8.0 + 28.0 + logH) : 0.0) + 16.0;

    double totalH = 76.0 + 18.0 + 28.0 + 6.0 + 20.0 + 18.0 + stageCardH;
    double y = std::max(area.y + 16.0, area.y + (area.h - totalH) * 0.5);

    drawExpressiveLoadingIndicator(p, cx, y + 38.0, 36.0, nowMs, indBg, indFg);
    y += 94.0;

    UiTextOptions titleOpts;
    titleOpts.family = ap.fontFamily.title;
    titleOpts.sizePx = 19.0;
    titleOpts.weight = 500;
    titleOpts.align = Align::Center;
    std::string heading = (isInstall ? "Installing " : "Removing ") +
                          spec_.packageName;
    drawUiText(p, heading, ap.m3.m3onSurface, Rect{colX, y, cardW, 26.0},
               titleOpts);
    y += 30.0;

    UiTextOptions subOpts;
    subOpts.family = ap.fontFamily.main;
    subOpts.sizePx = ap.fontSize.smallie;
    subOpts.weight = 400;
    subOpts.align = Align::Center;
    drawUiText(p, spec_.displayName, ap.colors.colSubtext,
               Rect{colX, y, cardW, 20.0}, subOpts);
    y += 32.0;

    // Stage card
    Rect sc{colX, y, cardW, stageCardH};
    p.fillRoundedRect(sc, CornerRadii::all(16.0), ap.m3.m3surfaceContainerHigh);
    p.strokeRoundedRect(sc, CornerRadii::all(16.0),
                        ap.colors.colOutlineVariant.withAlpha(0.35), 1.0);

    double px = sc.x + 16.0;
    double pw = sc.w - 32.0;
    double py = sc.y + 16.0;

    std::string badge;
    if (prog.totalItems > 0 && prog.completedItems > 0) {
      badge = std::to_string(prog.completedItems) + " / " +
              std::to_string(prog.totalItems);
    } else if (prog.overallProgress >= 0.0) {
      int pct = static_cast<int>(std::round(
          std::clamp(prog.overallProgress, 0.0, 1.0) * 100.0));
      badge = std::to_string(pct) + "%";
    }
    double badgeW = 0.0;
    if (!badge.empty()) {
      badgeW =
          measureUiText(&p, badge, ap.fontFamily.numbers, 12.0, 600).x + 16.0;
      Rect br{px + pw - badgeW, py + 1.0, badgeW, 22.0};
      p.fillRoundedRect(br, CornerRadii::all(11.0), activePillBg);
      UiTextOptions bo;
      bo.family = ap.fontFamily.numbers;
      bo.sizePx = 12.0;
      bo.weight = 600;
      bo.align = Align::Center;
      bo.elideRight = false;
      drawUiText(p, badge, activePillFg, br, bo);
    }

    drawSymbol(p, stageIcon(prog.stage), 19.0, accent, px + 10.0, py + 12.0,
               0.0);
    UiTextOptions stOpts;
    stOpts.family = ap.fontFamily.main;
    stOpts.sizePx = ap.fontSize.small;
    stOpts.weight = 500;
    double stLabelW = pw - 28.0 - (badgeW > 0.0 ? badgeW + 8.0 : 0.0);
    std::string stLabel = prog.stageText.empty() ? lpkg::stageLabel(prog.stage)
                                                 : prog.stageText;
    drawUiText(p, stLabel, ap.m3.m3onSurface,
               Rect{px + 28.0, py, std::max(40.0, stLabelW), 24.0}, stOpts);
    py += 36.0;

    bool indet = (prog.overallProgress < 0.0);
    double dispProgress = progressInit_ ? progressAnim_.value()
                                        : std::max(0.0, prog.overallProgress);
    drawProgressBar(p, ap, px, py, pw, 6.0, dispProgress, indet, accent,
                    nowMs);
    py += 20.0;

    static constexpr const char *kInstallSteps[] = {
        "Auth", "Sync", "Download", "Install", "Finish"};
    static constexpr const char *kRemoveSteps[] = {
        "Auth", "Resolve", "Remove", "Finish"};
    const char *const *steps = isInstall ? kInstallSteps : kRemoveSteps;
    int stepCount = isInstall ? 5 : 4;
    int activeStep = pipelineStepForStage(prog.stage, pkgState.activeAction);
    double gap = 4.0;
    double pillW = (pw - gap * (stepCount - 1)) / static_cast<double>(stepCount);
    for (int i = 0; i < stepCount; ++i) {
      bool done = (i < activeStep);
      bool current = (i == activeStep);
      Color pBg = current ? activePillBg
                          : (done ? accent.withAlpha(0.16)
                                  : ap.m3.m3surfaceContainer);
      Color pFg = current ? activePillFg
                          : (done ? accent : ap.colors.colSubtext);
      Rect pr{px + i * (pillW + gap), py, pillW, 24.0};
      p.fillRoundedRect(pr, CornerRadii::all(12.0), pBg);
      UiTextOptions po;
      po.family = ap.fontFamily.main;
      po.sizePx = 11.0;
      po.weight = current ? 600 : 450;
      po.align = Align::Center;
      drawUiText(p, steps[i], pFg, pr, po);
    }
    py += 24.0;

    if (detailH > 0.0) {
      py += 10.0;
      UiTextOptions detOpts;
      detOpts.family = ap.fontFamily.main;
      detOpts.sizePx = ap.fontSize.smaller;
      detOpts.weight = 400;
      detOpts.wrap = true;
      detOpts.maxLines = 2;
      drawUiText(p, detailStr, ap.colors.colSubtext,
                 Rect{px, py, pw, detailH}, detOpts);
      py += detailH;
    }

    if (hasLog) {
      py += 8.0;
      std::string togLabel = showDetailsLog_ ? "Hide details" : "Details";
      double tw =
          measureUiText(&p, togLabel, ap.fontFamily.main, 12.0, 500).x + 36.0;
      Rect tr{px, py, std::min(pw, tw), 26.0};
      drawRippleButton(p, tr, 13.0, Color{0, 0, 0, 0},
                       ap.colors.colOnSurface.withAlpha(0.08),
                       ap.colors.colOnSurface.withAlpha(0.14),
                       hoverAnims_.hover(kAnimToggleLog),
                       hoverAnims_.press(kAnimToggleLog));
      drawSymbol(p, showDetailsLog_ ? "expand_less" : "expand_more", 16.0,
                 ap.colors.colSubtext, tr.x + 12.0, tr.y + tr.h * 0.5, 0.0);
      UiTextOptions to;
      to.family = ap.fontFamily.main;
      to.sizePx = 12.0;
      to.weight = 500;
      to.elideRight = false;
      drawUiText(p, togLabel, ap.colors.colSubtext,
                 Rect{tr.x + 24.0, tr.y, tr.w - 28.0, tr.h}, to);
      pushHit(HitKind::ToggleLogBtn, tr, kAnimToggleLog);
      py += 28.0;

      if (showDetailsLog_) {
        py += 8.0;
        drawLogCard(p, ap, px, py, pw, prog.recentLog);
      }
    }
    return;
  }

  // --- IDLE (INSTALLED / NOT INSTALLED) STATE ---
  const bool installed = (pkgState.status == lpkg::PackageStatus::Installed);
  const std::string subtitle =
      installed ? spec_.installedSubtitle : spec_.notInstalledSubtitle;
  const double subH =
      subtitle.empty()
          ? 0.0
          : std::max(22.0, measureUiTextWrapped(subtitle, ap.fontFamily.main,
                                                ap.fontSize.small, cardW - 12.0,
                                                400)
                               .y +
                               4.0);

  const bool hasErrorBanner = !pkgState.lastError.empty() && !isPromptOpen();
  const bool hasSuccessBanner =
      !hasErrorBanner && !pkgState.lastSuccessMessage.empty() && !isPromptOpen();
  const bool hasLogForErr = hasErrorBanner && !pkgState.progress.recentLog.empty();
  double bannerTextH = 0.0;
  double bannerH = 0.0;
  double errLogH = 0.0;
  if (hasErrorBanner) {
    bannerTextH = std::max(
        20.0, measureUiTextWrapped(pkgState.lastError, ap.fontFamily.main,
                                   ap.fontSize.smaller, cardW - 76.0, 450)
                  .y +
                  2.0);
    bannerH = bannerTextH + 20.0 + (hasLogForErr ? 24.0 : 0.0);
    if (showDetailsLog_ && hasLogForErr)
      errLogH = 8.0 + logCardHeight(pkgState.progress.recentLog);
  } else if (hasSuccessBanner) {
    bannerTextH = std::max(
        20.0, measureUiTextWrapped(pkgState.lastSuccessMessage,
                                   ap.fontFamily.main, ap.fontSize.smaller,
                                   cardW - 68.0, 450)
                  .y +
                  2.0);
    bannerH = bannerTextH + 20.0;
  }

  double promptErrH = 0.0;
  std::string promptErrMsg = localHintError_;
  if (promptErrMsg.empty() && isPromptOpen() && pkgState.lastAuthFailed) {
    promptErrMsg = pkgState.lastError.empty()
                       ? "Incorrect sudo password. Please try again."
                       : pkgState.lastError;
  }
  if (isPromptOpen() && !promptErrMsg.empty()) {
    promptErrH = std::max(
        18.0, measureUiTextWrapped(promptErrMsg, ap.fontFamily.main, 12.0,
                                   cardW - 32.0, 450)
                  .y +
                  4.0);
  }
  double promptH = 0.0;
  if (isPromptOpen()) {
    promptH = 16.0 + 24.0 + 10.0 + 30.0 + 12.0 +
              (pkgState.passwordlessSudo ? 24.0 : 42.0) +
              (promptErrH > 0.0 ? (8.0 + promptErrH) : 0.0) + 14.0 + 38.0 + 16.0;
  }

  double lowerH = isPromptOpen() ? promptH : 40.0;
  double totalH = 80.0 + 14.0 + 26.0 + 10.0 + 26.0 +
                  (subH > 0.0 ? (6.0 + subH) : 0.0) +
                  (bannerH > 0.0 ? (14.0 + bannerH + errLogH) : 0.0) + 20.0 +
                  lowerH;
  double y = std::max(area.y + 16.0, area.y + (area.h - totalH) * 0.5);

  // Hero icon badge
  drawMaterialShape(p, MaterialShapeKind::PixelCircle, cx, y + 40.0, 80.0,
                    installed ? ap.colors.colPrimaryContainer
                              : ap.colors.colSecondaryContainer);
  drawSymbol(p, spec_.iconSymbol, 52.0,
             installed ? ap.colors.colOnPrimaryContainer
                       : ap.colors.colOnSecondaryContainer,
             cx, y + 40.0, 1.0);
  y += 94.0;

  // Status pill
  std::string statusText;
  if (installed) {
    statusText = "Installed";
    if (!pkgState.installedVersion.empty())
      statusText += " \xC2\xB7 " + pkgState.installedVersion;
  } else {
    statusText = "Not installed \xC2\xB7 " + spec_.packageName;
  }
  double stW =
      measureUiText(&p, statusText, ap.fontFamily.main, 12.0, 500).x + 36.0;
  stW = std::clamp(stW, 100.0, cardW);
  Rect pillR{cx - stW * 0.5, y, stW, 26.0};
  Color pillBg =
      installed ? ap.extra.m3successContainer : ap.m3.m3surfaceContainerHigh;
  Color pillFg =
      installed ? ap.extra.m3onSuccessContainer : ap.colors.colSubtext;
  p.fillRoundedRect(pillR, CornerRadii::all(13.0), pillBg);
  drawSymbol(p, installed ? "check_circle" : "inventory_2", 15.0, pillFg,
             pillR.x + 15.0, pillR.y + pillR.h * 0.5, installed ? 1.0 : 0.0);
  UiTextOptions spOpts;
  spOpts.family = ap.fontFamily.main;
  spOpts.sizePx = 12.0;
  spOpts.weight = 500;
  drawUiText(p, statusText, pillFg,
             Rect{pillR.x + 26.0, pillR.y, pillR.w - 34.0, pillR.h}, spOpts);
  y += 36.0;

  // Title + Subtitle
  UiTextOptions titleOpts;
  titleOpts.family = ap.fontFamily.title;
  titleOpts.sizePx = 19.0;
  titleOpts.weight = 500;
  titleOpts.align = Align::Center;
  drawUiText(p, spec_.displayName,
             installed ? ap.m3.m3onSurface : ap.m3.m3outline,
             Rect{colX, y, cardW, 26.0}, titleOpts);
  y += 26.0;

  if (subH > 0.0) {
    y += 6.0;
    UiTextOptions dOpts;
    dOpts.family = ap.fontFamily.main;
    dOpts.sizePx = ap.fontSize.small;
    dOpts.weight = 400;
    dOpts.align = Align::Center;
    dOpts.wrap = true;
    dOpts.maxLines = 4;
    drawUiText(p, subtitle, ap.m3.m3outline,
               Rect{colX + 6.0, y, cardW - 12.0, subH}, dOpts);
    y += subH;
  }

  // Feedback banner
  if (hasErrorBanner || hasSuccessBanner) {
    y += 14.0;
    Color bBg = hasErrorBanner ? ap.colors.colErrorContainer
                               : ap.extra.m3successContainer;
    Color bFg = hasErrorBanner ? ap.colors.colOnErrorContainer
                               : ap.extra.m3onSuccessContainer;
    Rect bR{colX, y, cardW, bannerH};
    p.fillRoundedRect(bR, CornerRadii::all(14.0), bBg);
    drawSymbol(p, hasErrorBanner ? "error" : "check_circle", 18.0, bFg,
               bR.x + 18.0, bR.y + 10.0 + bannerTextH * 0.5, 0.0);
    UiTextOptions bOpts;
    bOpts.family = ap.fontFamily.main;
    bOpts.sizePx = ap.fontSize.smaller;
    bOpts.weight = 450;
    bOpts.wrap = true;
    bOpts.maxLines = 4;
    drawUiText(p,
               hasErrorBanner ? pkgState.lastError : pkgState.lastSuccessMessage,
               bFg, Rect{bR.x + 34.0, bR.y + 10.0, bR.w - 68.0, bannerTextH},
               bOpts);
    Rect xR{bR.x + bR.w - 30.0, bR.y + 6.0, 24.0, 24.0};
    drawRippleButton(p, xR, 12.0, Color{0, 0, 0, 0}, bFg.withAlpha(0.12),
                     bFg.withAlpha(0.20),
                     hoverAnims_.hover(kAnimDismissFeedback),
                     hoverAnims_.press(kAnimDismissFeedback));
    drawSymbol(p, "close", 15.0, bFg, xR.x + 12.0, xR.y + 12.0, 0.0);
    pushHit(HitKind::DismissFeedbackBtn, xR, kAnimDismissFeedback);

    if (hasLogForErr) {
      std::string logLbl = showDetailsLog_ ? "Hide log" : "Show log";
      double lw =
          measureUiText(&p, logLbl, ap.fontFamily.main, 11.5, 500).x + 28.0;
      Rect lr{bR.x + 30.0, bR.y + bannerTextH + 11.0, lw, 22.0};
      drawRippleButton(p, lr, 11.0, Color{0, 0, 0, 0}, bFg.withAlpha(0.12),
                       bFg.withAlpha(0.20), hoverAnims_.hover(kAnimToggleLog),
                       hoverAnims_.press(kAnimToggleLog));
      drawSymbol(p, showDetailsLog_ ? "expand_less" : "expand_more", 14.0, bFg,
                 lr.x + 10.0, lr.y + 11.0, 0.0);
      UiTextOptions lto;
      lto.family = ap.fontFamily.main;
      lto.sizePx = 11.5;
      lto.weight = 500;
      lto.elideRight = false;
      drawUiText(p, logLbl, bFg, Rect{lr.x + 20.0, lr.y, lr.w - 24.0, lr.h},
                 lto);
      pushHit(HitKind::ToggleLogBtn, lr, kAnimToggleLog);
    }

    y += bannerH;
    if (errLogH > 0.0) {
      y += 8.0;
      drawLogCard(p, ap, colX, y, cardW, pkgState.progress.recentLog);
      y += logCardHeight(pkgState.progress.recentLog);
    }
  }

  y += 20.0;

  if (!isPromptOpen()) {
    constexpr double kBtnH = 40.0;
    constexpr double kGap = 8.0;
    constexpr double kRefreshW = 40.0;

    if (!installed) {
      std::string lbl = "Install " + spec_.packageName;
      double instW = std::min(cardW - kRefreshW - kGap,
                              measurePillButtonWidth(&p, ap, lbl, true));
      double rowW = instW + kGap + kRefreshW;
      double rx = cx - rowW * 0.5;
      Rect instR{rx, y, instW, kBtnH};
      drawIconLabelPill(p, ap, instR, "download", lbl, ap.colors.colPrimary,
                        ap.colors.colPrimaryHover, ap.colors.colPrimaryActive,
                        ap.colors.colOnPrimary, hoverAnims_.hover(kAnimInstall),
                        hoverAnims_.press(kAnimInstall));
      pushHit(HitKind::InstallBtn, instR, kAnimInstall);

      Rect refR{instR.x + instR.w + kGap, y, kRefreshW, kBtnH};
      drawRippleButton(p, refR, 20.0, ap.colors.colLayer2,
                       ap.colors.colLayer2Hover, ap.colors.colLayer2Active,
                       hoverAnims_.hover(kAnimRefresh),
                       hoverAnims_.press(kAnimRefresh));
      drawSymbol(p, "refresh", 19.0, ap.colors.colOnLayer2, refR.x + 20.0,
                 refR.y + 20.0, 0.0);
      pushHit(HitKind::RefreshBtn, refR, kAnimRefresh);
    } else {
      bool hasLaunch = !spec_.launchLabel.empty();
      double launchW = hasLaunch
                           ? measurePillButtonWidth(&p, ap, spec_.launchLabel,
                                                    true)
                           : 0.0;
      double remW = measurePillButtonWidth(&p, ap, "Remove", true);
      double rowW =
          (hasLaunch ? (launchW + kGap) : 0.0) + remW + kGap + kRefreshW;
      if (rowW > cardW) {
        double scale = cardW / rowW;
        launchW *= scale;
        remW *= scale;
        rowW = cardW;
      }
      double rx = cx - rowW * 0.5;
      if (hasLaunch) {
        Rect lr{rx, y, launchW, kBtnH};
        drawIconLabelPill(
            p, ap, lr, "open_in_new", spec_.launchLabel, ap.colors.colPrimary,
            ap.colors.colPrimaryHover, ap.colors.colPrimaryActive,
            ap.colors.colOnPrimary, hoverAnims_.hover(kAnimLaunch),
            hoverAnims_.press(kAnimLaunch));
        pushHit(HitKind::LaunchBtn, lr, kAnimLaunch);
        rx += launchW + kGap;
      }
      Rect remR{rx, y, remW, kBtnH};
      drawIconLabelPill(
          p, ap, remR, "delete", "Remove", ap.colors.colErrorContainer,
          ap.colors.colErrorContainerHover, ap.colors.colErrorContainerActive,
          ap.colors.colOnErrorContainer, hoverAnims_.hover(kAnimRemove),
          hoverAnims_.press(kAnimRemove));
      pushHit(HitKind::RemoveBtn, remR, kAnimRemove);
      rx += remW + kGap;

      Rect refR{rx, y, kRefreshW, kBtnH};
      drawRippleButton(p, refR, 20.0, ap.colors.colLayer2,
                       ap.colors.colLayer2Hover, ap.colors.colLayer2Active,
                       hoverAnims_.hover(kAnimRefresh),
                       hoverAnims_.press(kAnimRefresh));
      drawSymbol(p, "refresh", 19.0, ap.colors.colOnLayer2, refR.x + 20.0,
                 refR.y + 20.0, 0.0);
      pushHit(HitKind::RefreshBtn, refR, kAnimRefresh);
    }
    return;
  }

  // --- INLINE SUDO PASSWORD / CONFIRMATION CARD ---
  const bool isInstall = (pendingAction_ == lpkg::PackageAction::Install);
  Rect pc{colX, y, cardW, promptH};
  p.fillRoundedRect(pc, CornerRadii::all(18.0), ap.m3.m3surfaceContainerHigh);
  p.strokeRoundedRect(pc, CornerRadii::all(18.0),
                      ap.colors.colOutlineVariant.withAlpha(0.65), 1.0);
  double px = pc.x + 16.0;
  double pw = pc.w - 32.0;
  double py = pc.y + 16.0;

  drawSymbol(p, "lock", 18.0,
             isInstall ? ap.colors.colPrimary : ap.colors.colError, px + 9.0,
             py + 12.0, 0.0);
  UiTextOptions ho;
  ho.family = ap.fontFamily.title;
  ho.sizePx = ap.fontSize.normal;
  ho.weight = 500;
  drawUiText(p, (isInstall ? "Install " : "Remove ") + spec_.packageName,
             ap.m3.m3onSurface, Rect{px + 26.0, py, pw - 26.0, 24.0}, ho);
  py += 34.0;

  std::string cmdPreview =
      (isInstall ? "sudo dnf install " : "sudo dnf remove ") +
      spec_.packageName;
  Rect chipR{px, py, pw, 30.0};
  p.fillRoundedRect(chipR, CornerRadii::all(10.0),
                    ap.m3.m3surfaceContainerLowest);
  UiTextOptions co;
  co.family = ap.fontFamily.monospace;
  co.sizePx = 12.0;
  co.weight = 450;
  drawUiText(p, cmdPreview, ap.colors.colSubtext,
             Rect{chipR.x + 12.0, chipR.y, chipR.w - 24.0, chipR.h}, co);
  py += 42.0;

  if (!pkgState.passwordlessSudo) {
    Rect inpR{px, py, pw, 42.0};
    Color borderC = passwordFocused_
                        ? ap.colors.colPrimary
                        : ap.colors.colOutlineVariant.withAlpha(0.8);
    p.fillRoundedRect(inpR, CornerRadii::all(12.0),
                      ap.m3.m3surfaceContainerLowest);
    p.strokeRoundedRect(inpR, CornerRadii::all(12.0), borderC,
                        passwordFocused_ ? 1.5 : 1.0);
    drawSymbol(p, "key", 18.0, ap.colors.colSubtext, inpR.x + 19.0,
               inpR.y + inpR.h * 0.5, 0.0);

    std::string rawPwd = passwordInput_.text();
    bool masked = !passwordVisible_;
    std::string dispPwd =
        masked ? makeBulletMask(utf8CodepointCount(rawPwd, rawPwd.size()))
               : rawPwd;
    Rect textR{inpR.x + 36.0, inpR.y, inpR.w - 76.0, inpR.h};
    passwordTextRect_ = textR;

    size_t curByte = std::min(passwordInput_.cursor(), rawPwd.size());
    std::string prefix = masked
                             ? makeBulletMask(utf8CodepointCount(rawPwd, curByte))
                             : rawPwd.substr(0, curByte);
    double caretX =
        measureUiText(&p, prefix, ap.fontFamily.main, ap.fontSize.small, 400).x;
    if (caretX - passwordScrollX_ > textR.w - 4.0)
      passwordScrollX_ = caretX - textR.w + 8.0;
    if (caretX - passwordScrollX_ < 0.0)
      passwordScrollX_ = std::max(0.0, caretX - 4.0);
    if (rawPwd.empty())
      passwordScrollX_ = 0.0;

    p.save();
    p.clipRect({textR.x, textR.y + 2.0, textR.w, textR.h - 4.0});

    if (passwordInput_.hasSelection() && !rawPwd.empty()) {
      size_t s0 = std::min(passwordInput_.selStart(), rawPwd.size());
      size_t s1 = std::min(passwordInput_.selEnd(), rawPwd.size());
      std::string p0 = masked ? makeBulletMask(utf8CodepointCount(rawPwd, s0))
                              : rawPwd.substr(0, s0);
      std::string p1 = masked ? makeBulletMask(utf8CodepointCount(rawPwd, s1))
                              : rawPwd.substr(0, s1);
      double x0 =
          measureUiText(&p, p0, ap.fontFamily.main, ap.fontSize.small, 400).x;
      double x1 =
          measureUiText(&p, p1, ap.fontFamily.main, ap.fontSize.small, 400).x;
      p.fillRoundedRect({textR.x + x0 - passwordScrollX_, inpR.y + 9.0,
                         std::max(2.0, x1 - x0), 24.0},
                        CornerRadii::all(4.0),
                        ap.colors.colPrimary.withAlpha(0.28));
    }

    UiTextOptions popts;
    popts.family = ap.fontFamily.main;
    popts.sizePx = ap.fontSize.small;
    popts.weight = 400;
    popts.elideRight = false;
    double drawW = std::max(
        textR.w + passwordScrollX_,
        measureUiText(&p, dispPwd, ap.fontFamily.main, ap.fontSize.small, 400)
                .x +
            12.0);
    drawUiText(p, dispPwd.empty() ? "sudo password" : dispPwd,
               dispPwd.empty() ? ap.colors.colSubtext : ap.m3.m3onSurface,
               Rect{textR.x - passwordScrollX_, textR.y, drawW, textR.h}, popts);

    if (passwordFocused_ && (nowMs == 0 || (nowMs / 530) % 2 == 0)) {
      double cxPos = std::clamp(textR.x + caretX - passwordScrollX_, textR.x,
                                textR.x + textR.w - 1.5);
      p.fillRoundedRect({cxPos, inpR.y + 11.0, 1.5, 20.0},
                        CornerRadii::all(0.75), ap.colors.colPrimary);
    }
    p.restore();

    Rect eyeR{inpR.x + inpR.w - 36.0, inpR.y + 5.0, 32.0, 32.0};
    drawRippleButton(p, eyeR, 16.0, Color{0, 0, 0, 0},
                     ap.colors.colLayer3Hover, ap.colors.colLayer3Active,
                     hoverAnims_.hover(kAnimPasswordEye),
                     hoverAnims_.press(kAnimPasswordEye));
    drawSymbol(p, passwordVisible_ ? "visibility_off" : "visibility", 18.0,
               ap.colors.colSubtext, eyeR.x + 16.0, eyeR.y + 16.0, 0.0);

    pushHit(HitKind::PasswordInput,
            Rect{inpR.x, inpR.y, inpR.w - 38.0, inpR.h}, 0);
    pushHit(HitKind::PasswordEye, eyeR, kAnimPasswordEye);
    py += 42.0;
  } else {
    UiTextOptions npOpts;
    npOpts.family = ap.fontFamily.main;
    npOpts.sizePx = ap.fontSize.smaller;
    npOpts.weight = 400;
    drawUiText(p, "Passwordless sudo detected \xE2\x80\x94 confirm to continue.",
               ap.colors.colSubtext, Rect{px, py, pw, 24.0}, npOpts);
    py += 24.0;
  }

  if (promptErrH > 0.0) {
    py += 8.0;
    UiTextOptions eo;
    eo.family = ap.fontFamily.main;
    eo.sizePx = 12.0;
    eo.weight = 450;
    eo.wrap = true;
    eo.maxLines = 3;
    drawUiText(p, promptErrMsg, ap.colors.colError,
               Rect{px + 2.0, py, pw - 4.0, promptErrH}, eo);
    py += promptErrH;
  }

  py += 14.0;
  double btnH = 38.0;
  std::string confirmLbl = isInstall ? "Install" : "Remove";
  double confirmW = measurePillButtonWidth(&p, ap, confirmLbl, false);
  double cancelW = measurePillButtonWidth(&p, ap, "Cancel", false);
  Rect confirmR{px + pw - confirmW, py, confirmW, btnH};
  Rect cancelR{confirmR.x - 8.0 - cancelW, py, cancelW, btnH};

  drawIconLabelPill(p, ap, cancelR, "", "Cancel", ap.colors.colLayer3,
                    ap.colors.colLayer3Hover, ap.colors.colLayer3Active,
                    ap.colors.colOnLayer3, hoverAnims_.hover(kAnimCancel),
                    hoverAnims_.press(kAnimCancel));
  pushHit(HitKind::CancelBtn, cancelR, kAnimCancel);

  Color cfBg = isInstall ? ap.colors.colPrimary : ap.colors.colError;
  Color cfHov = isInstall ? ap.colors.colPrimaryHover : ap.colors.colErrorHover;
  Color cfAct =
      isInstall ? ap.colors.colPrimaryActive : ap.colors.colErrorActive;
  Color cfFg = isInstall ? ap.colors.colOnPrimary : ap.colors.colOnError;
  drawIconLabelPill(p, ap, confirmR, "", confirmLbl, cfBg, cfHov, cfAct, cfFg,
                    hoverAnims_.hover(kAnimConfirm),
                    hoverAnims_.press(kAnimConfirm));
  pushHit(HitKind::ConfirmBtn, confirmR, kAnimConfirm);
}

} // namespace lbar::ui
