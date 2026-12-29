#pragma once

#include "bar/BarState.hpp"
#include "core/Types.hpp"
#include "ui/BarPrimitives.hpp"
#include "ui/PackageManagerView.hpp"

#include <logical-ui/LogicalUI.hpp>

#include <cairo/cairo.h>
#include <string>
#include <vector>

namespace lbar::sl {

enum class SlTabKind { Intelligence, Translator, Anime };

enum class SlHitKind {
  None,
  Card,
  TopTab,
  TransTargetBtn,
  TransSourceBtn,
  TransCopy,
  TransSearch,
  TransInput,
  TransPaste,
  TransClear,
  LangDialogScrim,
  LangDialogItem,
  LangDialogCancel,
};

struct SlHitZone {
  SlHitKind kind = SlHitKind::None;
  Rect rect{};
  int index = -1;
  std::string strData;
  int animId = 0;
};

inline int slAnimId(SlHitKind kind, int index = 0) {
  int idx = (index < 0) ? 0 : (index & 0xfffff);
  return ((static_cast<int>(kind) & 0x7f) << 20) + 1 + idx;
}

inline ui::PackageCardSpec makeLogicalAiPackageSpec() {
  ui::PackageCardSpec spec;
  spec.packageName = "logical-ai";
  spec.displayName = "Logical AI";
  spec.iconSymbol = "neurology";
  spec.installedSubtitle = "Use the new Logical AI module";
  spec.notInstalledSubtitle =
      "Package logical-ai is not installed. Install it via DNF to use the "
      "Logical AI module.";
  return spec;
}

struct SidebarLeftViewState {
  int activeTabIndex = 0;
  bool extended = false;
  bool pinned = false;
  bool detached = false;
  double slideOffsetX = 0.0;
  double cardWidthPx = 0.0; // 0 = snap to extended ? 750 : 460

  bool hasTabIndicator = false;
  double tabIndicatorRelX = 0.0;
  double tabIndicatorW = 0.0;
  double langDialogFrac = 0.0;
  bool langDialogAnimating = false;
  std::string prevTargetLang;
  double targetLangSwitchFrac = 1.0;
  std::string prevSourceLang;
  double sourceLangSwitchFrac = 1.0;

  ui::TextFieldController transInput;
  ui::PackageManagerView aiPkgView{makeLogicalAiPackageSpec()};
  bool showLangDialog = false;
  bool langDialogIsTarget = false;
  double langScrollY = 0.0;
  double langMaxScroll = 0.0;

  Rect cardRect{};
  Rect lastToolbarBarRect{};
  std::vector<Rect> lastTabRects;
  Rect langListRect{};
  std::vector<SlTabKind> tabs;
  std::vector<SlHitZone> hits;
  ui::HoverAnimSet hoverAnims;
};

std::vector<SlTabKind> computeSidebarLeftTabs(const BarConfig &cfg);

void renderSidebarLeft(cairo_t *cr, const BarServices &svc, int winW, int winH,
                       SidebarLeftViewState &vs, uint64_t nowMs = 0);

SlHitZone hitTestSidebarLeft(const SidebarLeftViewState &vs, double x,
                             double y);

} // namespace lbar::sl
