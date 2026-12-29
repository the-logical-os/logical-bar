#pragma once

#include "bar/BarState.hpp"
#include "ui/BarPrimitives.hpp"

#include <logical-toolkit/SurfaceHost.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lbar::bar {

enum class PopupKind {
  None,
  Resources,
  Clock,
  Battery,
  Weather,
  Recording,
  TrayOverflow,
  TrayMenu,
  Tooltip,
};

struct TrayMenuFrame {
  std::string title;
  std::vector<TrayMenuEntry> entries;
};

struct BarPopupAnchor {
  zwlr_layer_surface_v1 *parentLayer = nullptr;
  Rect anchorRect{};
  bool barAtBottom = false;
};

class BarPopups {
public:
  BarPopups(ltk::wayland::AppLoop &wl, BarServices &svc);
  ~BarPopups();

  void showHoverPopup(PopupKind kind, const BarPopupAnchor &anchor,
                      const std::string &tooltipText = "");
  void showRecordingPopup(const BarPopupAnchor &anchor);
  void showTrayOverflow(const BarPopupAnchor &anchor);
  void showTrayMenu(const TrayItemInfo &item, const BarPopupAnchor &anchor);
  void hide(PopupKind onlyKind = PopupKind::None);
  void hideAll() { hide(PopupKind::None); }
  void hideImmediate();
  void hideImmediateForParent(zwlr_layer_surface_v1 *parent);
  void setTheme(const ltk::Theme &theme) { host_.setTheme(theme); }

  bool isOpen() const {
    return !host_.isPopupClosing() && kind_ != PopupKind::None;
  }
  bool isInteractiveMenuOpen() const {
    return !host_.isPopupClosing() &&
           (kind_ == PopupKind::Recording || kind_ == PopupKind::TrayOverflow ||
            kind_ == PopupKind::TrayMenu);
  }
  PopupKind kind() const { return kind_; }
  wl_surface *wlSurface() const { return surface_.wlSurface(); }

  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  // Headless snapshot rendering helpers for screenshot tests
  static Vec2
  measurePopupSnapshot(const ltk::Painter *p, BarServices &svc, PopupKind kind,
                       const std::string &tooltipText = "",
                       const TrayItemInfo *trayItem = nullptr,
                       const std::vector<TrayMenuEntry> *menu = nullptr,
                       bool showPinBanner = false);
  static void
  renderPopupSnapshot(ltk::Painter &p, BarServices &svc, PopupKind kind,
                      const Rect &cardRect,
                      const std::string &tooltipText = "",
                      const TrayItemInfo *trayItem = nullptr,
                      const std::vector<TrayMenuEntry> *menu = nullptr,
                      bool isSubMenu = false, int hoveredIdx = -1,
                      bool menuLoading = false,
                      const std::vector<std::string> *orderOverride = nullptr,
                      const std::string &dragItemId = "",
                      bool dragOutsideToPin = false, double dragX = 0.0,
                      double dragY = 0.0, const std::string &dragService = "");

  std::function<void()> onClosed;
  std::function<void()> onTrayChanged;

private:
  void render(ltk::Painter &p, int w, int h);
  void handleMotion(double x, double y);
  void handleButton(uint32_t button, bool pressed, double x, double y);
  void handleLeave();
  void presentSurface(const BarPopupAnchor &anchor, bool dismissable);
  void finishHide(bool fireCallback);
  void toggleItemPinned(const std::string &itemId);
  void commitOverflowReorder();
  void cancelOverflowDrag();
  void openMenuEntry(const TrayMenuEntry &entry);

  ltk::wayland::AppLoop &wl_;
  BarServices &svc_;
  ltk::wayland::PopupSurface surface_;
  ltk::SurfaceHost host_;
  ltk::wayland::CursorKind desiredCursor_ = ltk::wayland::CursorKind::Default;
  bool pointerInside_ = false;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

  PopupKind kind_ = PopupKind::None;
  PopupKind prevKind_ = PopupKind::None;
  BarPopupAnchor anchor_{};
  bool dismissable_ = false;
  std::string tooltipText_;

  TrayItemInfo activeTrayItem_{};
  std::vector<TrayMenuFrame> menuStack_;
  bool menuLoading_ = false;
  uint64_t menuRequestGen_ = 0;

  // TrayOverflow drag-and-drop state
  bool overflowDragCandidate_ = false;
  bool overflowDragging_ = false;
  std::string overflowDragItemId_;
  std::string overflowDragService_;
  double overflowDragStartX_ = 0.0;
  double overflowDragStartY_ = 0.0;
  double overflowDragX_ = 0.0;
  double overflowDragY_ = 0.0;
  bool overflowDragOutsideToPin_ = false;
  std::vector<std::string> overflowPreviewOrder_;

  std::vector<Rect> hitRects_;
  int hoveredIdx_ = -1;
  Rect recPauseRect_{};
  Rect recStopRect_{};
  Rect cardRect_{};
};

} // namespace lbar::bar
