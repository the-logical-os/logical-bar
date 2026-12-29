#include "wayland/WaylandApp.hpp"

#include <logical-core/Clipboard.hpp>
#include <logical-core/ProcessRunner.hpp>

#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "hyprland-focus-grab-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "wayland/WlrLayerShellProtocol.hpp"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <sys/mman.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace lbar {

namespace {

int createAnonFile(size_t size) {
  int fd = memfd_create("logical-bar-shm", MFD_CLOEXEC);
  if (fd < 0)
    return -1;
  if (ftruncate(fd, static_cast<off_t>(size)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

void handleBufferRelease(void *data, wl_buffer *) {
  static_cast<ShmSlot *>(data)->busy = false;
}

const wl_buffer_listener kBufferListener = {
    .release = handleBufferRelease,
};

} // namespace

struct WaylandTrampolines {
  static void layerConfigure(void *data, zwlr_layer_surface_v1 *ls,
                             uint32_t serial, uint32_t w, uint32_t h) {
    zwlr_layer_surface_v1_ack_configure(ls, serial);
    static_cast<LayerSurface *>(data)->handleConfigure(serial, w, h);
  }
  static void layerClosed(void *data, zwlr_layer_surface_v1 *) {
    auto *s = static_cast<LayerSurface *>(data);
    auto cb = s->onClosed;
    s->destroy();
    if (cb)
      cb();
  }

  static void xdgWmBasePing(void *, xdg_wm_base *base, uint32_t serial) {
    xdg_wm_base_pong(base, serial);
  }
  static void xdgSurfaceConfigure(void *data, xdg_surface *xs,
                                  uint32_t serial) {
    xdg_surface_ack_configure(xs, serial);
    static_cast<XdgWindow *>(data)->handleSurfaceConfigure(serial);
  }
  static void xdgToplevelConfigure(void *data, xdg_toplevel *, int32_t w,
                                   int32_t h, wl_array *) {
    static_cast<XdgWindow *>(data)->handleToplevelConfigure(w, h);
  }
  static void xdgToplevelClose(void *data, xdg_toplevel *) {
    auto *win = static_cast<XdgWindow *>(data);
    auto cb = win->onClosed;
    win->destroy();
    if (cb)
      cb();
  }
  static void xdgToplevelConfigureBounds(void *, xdg_toplevel *, int32_t,
                                         int32_t) {}
  static void xdgToplevelWmCaps(void *, xdg_toplevel *, wl_array *) {}
  static void popupXdgSurfaceConfigure(void *data, xdg_surface *xs,
                                       uint32_t serial) {
    xdg_surface_ack_configure(xs, serial);
    static_cast<PopupSurface *>(data)->handleSurfaceConfigure(serial);
  }
  static void xdgPopupConfigure(void *data, xdg_popup *, int32_t x, int32_t y,
                                int32_t w, int32_t h) {
    static_cast<PopupSurface *>(data)->handlePopupConfigure(x, y, w, h);
  }
  static void xdgPopupDone(void *data, xdg_popup *) {
    static_cast<PopupSurface *>(data)->handlePopupDone();
  }
  static void xdgPopupRepositioned(void *, xdg_popup *, uint32_t) {}

  static void frameDone(void *data, wl_callback *cb, uint32_t) {
    wl_callback_destroy(cb);
    auto *self = static_cast<WaylandSurfaceBase *>(data);
    self->frameCb_ = nullptr;
    self->framePending_ = false;
  }
  static void fracPreferredScale(void *data, wp_fractional_scale_v1 *,
                                 uint32_t scale) {
    auto *self = static_cast<WaylandSurfaceBase *>(data);
    if (scale >= 60 && scale != self->scale120_) {
      self->scale120_ = scale;
      self->requestFrame();
    }
  }

  static void registryGlobal(void *data, wl_registry *, uint32_t name,
                             const char *iface, uint32_t ver) {
    static_cast<WaylandApp *>(data)->onRegistryGlobal(name, iface, ver);
  }
  static void registryRemove(void *data, wl_registry *, uint32_t name) {
    static_cast<WaylandApp *>(data)->onRegistryRemove(name);
  }

  static void outputGeometry(void *data, wl_output *, int32_t x, int32_t y,
                             int32_t, int32_t, int32_t, const char *,
                             const char *, int32_t) {
    auto *o = static_cast<OutputInfo *>(data);
    o->x = x;
    o->y = y;
  }
  static void outputMode(void *data, wl_output *, uint32_t flags, int32_t w,
                         int32_t h, int32_t) {
    if (flags & WL_OUTPUT_MODE_CURRENT) {
      auto *o = static_cast<OutputInfo *>(data);
      o->width = w;
      o->height = h;
    }
  }
  static void outputDone(void *data, wl_output *) {
    static_cast<OutputInfo *>(data)->done = true;
  }
  static void outputScale(void *data, wl_output *, int32_t factor) {
    static_cast<OutputInfo *>(data)->scale = std::max(1, factor);
  }
  static void outputName(void *data, wl_output *, const char *name) {
    if (name)
      static_cast<OutputInfo *>(data)->name = name;
  }
  static void outputDescription(void *, wl_output *, const char *) {}

  static void xdgOutLogicalPos(void *data, zxdg_output_v1 *, int32_t x,
                               int32_t y) {
    auto *o = static_cast<OutputInfo *>(data);
    o->x = x;
    o->y = y;
  }
  static void xdgOutLogicalSize(void *data, zxdg_output_v1 *, int32_t w,
                                int32_t h) {
    auto *o = static_cast<OutputInfo *>(data);
    if (w > 0 && h > 0) {
      o->width = w;
      o->height = h;
    }
  }
  static void xdgOutDone(void *, zxdg_output_v1 *) {}
  static void xdgOutName(void *data, zxdg_output_v1 *, const char *name) {
    if (name)
      static_cast<OutputInfo *>(data)->name = name;
  }
  static void xdgOutDesc(void *, zxdg_output_v1 *, const char *) {}

  static void seatCaps(void *data, wl_seat *, uint32_t caps) {
    static_cast<WaylandApp *>(data)->onSeatCapabilities(caps);
  }
  static void seatName(void *, wl_seat *, const char *) {}

  static void ptrEnter(void *data, wl_pointer *, uint32_t serial,
                       wl_surface *surf, wl_fixed_t sx, wl_fixed_t sy) {
    static_cast<WaylandApp *>(data)->onPointerEnter(
        surf, wl_fixed_to_double(sx), wl_fixed_to_double(sy), serial);
  }
  static void ptrLeave(void *data, wl_pointer *, uint32_t, wl_surface *surf) {
    static_cast<WaylandApp *>(data)->onPointerLeave(surf);
  }
  static void ptrMotion(void *data, wl_pointer *, uint32_t, wl_fixed_t sx,
                        wl_fixed_t sy) {
    static_cast<WaylandApp *>(data)->onPointerMotion(wl_fixed_to_double(sx),
                                                     wl_fixed_to_double(sy));
  }
  static void ptrButton(void *data, wl_pointer *, uint32_t serial, uint32_t,
                        uint32_t button, uint32_t state) {
    static_cast<WaylandApp *>(data)->onPointerButton(serial, button, state);
  }
  static void ptrAxis(void *data, wl_pointer *, uint32_t, uint32_t axis,
                      wl_fixed_t value) {
    static_cast<WaylandApp *>(data)->onPointerAxis(axis,
                                                   wl_fixed_to_double(value));
  }
  static void ptrFrame(void *, wl_pointer *) {}
  static void ptrAxisSource(void *, wl_pointer *, uint32_t) {}
  static void ptrAxisStop(void *, wl_pointer *, uint32_t, uint32_t) {}
  static void ptrAxisDiscrete(void *, wl_pointer *, uint32_t, int32_t) {}
  static void ptrAxisValue120(void *, wl_pointer *, uint32_t, int32_t) {}
  static void ptrAxisRelativeDir(void *, wl_pointer *, uint32_t, uint32_t) {}
#ifdef WL_POINTER_WARP_SINCE_VERSION
  static void ptrWarp(void *, wl_pointer *, wl_fixed_t, wl_fixed_t) {}
#endif

  static void kbdKeymap(void *data, wl_keyboard *, uint32_t fmt, int32_t fd,
                        uint32_t size) {
    static_cast<WaylandApp *>(data)->onKeyboardKeymap(fmt, fd, size);
  }
  static void kbdEnter(void *data, wl_keyboard *, uint32_t, wl_surface *surf,
                       wl_array *) {
    static_cast<WaylandApp *>(data)->onKeyboardEnter(surf);
  }
  static void kbdLeave(void *data, wl_keyboard *, uint32_t, wl_surface *surf) {
    static_cast<WaylandApp *>(data)->onKeyboardLeave(surf);
  }
  static void kbdKey(void *data, wl_keyboard *, uint32_t, uint32_t,
                     uint32_t key, uint32_t state) {
    static_cast<WaylandApp *>(data)->onKeyboardKey(key, state);
  }
  static void kbdModifiers(void *data, wl_keyboard *, uint32_t, uint32_t dep,
                           uint32_t lat, uint32_t lock, uint32_t grp) {
    static_cast<WaylandApp *>(data)->onKeyboardModifiers(dep, lat, lock, grp);
  }
  static void kbdRepeatInfo(void *data, wl_keyboard *, int32_t rate,
                            int32_t delay) {
    static_cast<WaylandApp *>(data)->onKeyboardRepeatInfo(rate, delay);
  }

  static void focusGrabCleared(void *data, hyprland_focus_grab_v1 *) {
    static_cast<WaylandApp *>(data)->onFocusGrabCleared();
  }
};

static const zwlr_layer_surface_v1_listener kLayerSurfaceListener = {
    .configure = WaylandTrampolines::layerConfigure,
    .closed = WaylandTrampolines::layerClosed,
};
static const xdg_wm_base_listener kXdgWmBaseListener = {
    .ping = WaylandTrampolines::xdgWmBasePing,
};
static const xdg_surface_listener kXdgSurfaceListener = {
    .configure = WaylandTrampolines::xdgSurfaceConfigure,
};
static const xdg_surface_listener kPopupXdgSurfaceListener = {
    .configure = WaylandTrampolines::popupXdgSurfaceConfigure,
};
static const xdg_popup_listener kXdgPopupListener = {
    .configure = WaylandTrampolines::xdgPopupConfigure,
    .popup_done = WaylandTrampolines::xdgPopupDone,
    .repositioned = WaylandTrampolines::xdgPopupRepositioned,
};
static const xdg_toplevel_listener kXdgToplevelListener = {
    .configure = WaylandTrampolines::xdgToplevelConfigure,
    .close = WaylandTrampolines::xdgToplevelClose,
    .configure_bounds = WaylandTrampolines::xdgToplevelConfigureBounds,
    .wm_capabilities = WaylandTrampolines::xdgToplevelWmCaps,
};
static const wl_callback_listener kFrameListener = {
    .done = WaylandTrampolines::frameDone,
};
static const wp_fractional_scale_v1_listener kFracScaleListener = {
    .preferred_scale = WaylandTrampolines::fracPreferredScale,
};
static const wl_registry_listener kRegistryListener = {
    .global = WaylandTrampolines::registryGlobal,
    .global_remove = WaylandTrampolines::registryRemove,
};
static const wl_output_listener kOutputListener = {
    .geometry = WaylandTrampolines::outputGeometry,
    .mode = WaylandTrampolines::outputMode,
    .done = WaylandTrampolines::outputDone,
    .scale = WaylandTrampolines::outputScale,
    .name = WaylandTrampolines::outputName,
    .description = WaylandTrampolines::outputDescription,
};
static const zxdg_output_v1_listener kXdgOutputListener = {
    .logical_position = WaylandTrampolines::xdgOutLogicalPos,
    .logical_size = WaylandTrampolines::xdgOutLogicalSize,
    .done = WaylandTrampolines::xdgOutDone,
    .name = WaylandTrampolines::xdgOutName,
    .description = WaylandTrampolines::xdgOutDesc,
};
static const wl_seat_listener kSeatListener = {
    .capabilities = WaylandTrampolines::seatCaps,
    .name = WaylandTrampolines::seatName,
};
static const wl_pointer_listener kPointerListener = {
    .enter = WaylandTrampolines::ptrEnter,
    .leave = WaylandTrampolines::ptrLeave,
    .motion = WaylandTrampolines::ptrMotion,
    .button = WaylandTrampolines::ptrButton,
    .axis = WaylandTrampolines::ptrAxis,
    .frame = WaylandTrampolines::ptrFrame,
    .axis_source = WaylandTrampolines::ptrAxisSource,
    .axis_stop = WaylandTrampolines::ptrAxisStop,
    .axis_discrete = WaylandTrampolines::ptrAxisDiscrete,
    .axis_value120 = WaylandTrampolines::ptrAxisValue120,
    .axis_relative_direction = WaylandTrampolines::ptrAxisRelativeDir,
#ifdef WL_POINTER_WARP_SINCE_VERSION
    .warp = WaylandTrampolines::ptrWarp,
#endif
};
static const wl_keyboard_listener kKeyboardListener = {
    .keymap = WaylandTrampolines::kbdKeymap,
    .enter = WaylandTrampolines::kbdEnter,
    .leave = WaylandTrampolines::kbdLeave,
    .key = WaylandTrampolines::kbdKey,
    .modifiers = WaylandTrampolines::kbdModifiers,
    .repeat_info = WaylandTrampolines::kbdRepeatInfo,
};
static const hyprland_focus_grab_v1_listener kFocusGrabListener = {
    .cleared = WaylandTrampolines::focusGrabCleared,
};

// =========================================================================
// WaylandSurfaceBase
// =========================================================================

void WaylandSurfaceBase::initSurfaceScaling() {
  if (app_.viewporter() && app_.fractionalScaleMgr() && surface_) {
    viewport_ = wp_viewporter_get_viewport(app_.viewporter(), surface_);
    fracScale_ = wp_fractional_scale_manager_v1_get_fractional_scale(
        app_.fractionalScaleMgr(), surface_);
    if (fracScale_) {
      wp_fractional_scale_v1_add_listener(fracScale_, &kFracScaleListener,
                                          this);
    }
  }
}

void WaylandSurfaceBase::cleanupCommon() {
  if (surface_) {
    app_.removePersistentSurface(surface_);
    app_.removeDismissableSurface(surface_);
  }
  app_.unregisterSurface(this);
  if (frameCb_) {
    wl_callback_destroy(frameCb_);
    frameCb_ = nullptr;
  }
  framePending_ = false;
  dirty_ = false;
  configured_ = false;
  clearPaintBounds();
  destroySlots();
  if (fracScale_) {
    wp_fractional_scale_v1_destroy(fracScale_);
    fracScale_ = nullptr;
  }
  if (viewport_) {
    wp_viewport_destroy(viewport_);
    viewport_ = nullptr;
  }
}

void WaylandSurfaceBase::destroySlots() {
  for (auto &s : slots_)
    WaylandApp::destroyShmSlot(s);
}

void WaylandSurfaceBase::setPaintBounds(int x, int y, int w, int h) {
  hasPaintBounds_ = true;
  paintX_ = x;
  paintY_ = y;
  paintW_ = std::max(0, w);
  paintH_ = std::max(0, h);
}

void WaylandSurfaceBase::clearPaintBounds() {
  hasPaintBounds_ = false;
  paintX_ = paintY_ = paintW_ = paintH_ = 0;
}

void WaylandSurfaceBase::requestFrame() {
  dirty_ = true;
}

ShmSlot *WaylandSurfaceBase::acquireSlot(int w, int h) {
  for (auto &s : slots_) {
    if (!s.busy && s.data != nullptr && (s.width != w || s.height != h)) {
      WaylandApp::destroyShmSlot(s);
    }
  }
  for (auto &s : slots_) {
    if (!s.busy) {
      if (s.width != w || s.height != h || !s.buffer || !s.cairoSurf) {
        WaylandApp::destroyShmSlot(s);
        if (!WaylandApp::allocateShmSlot(app_.shm(), s, w, h))
          return nullptr;
      }
      return &s;
    }
  }
  return nullptr;
}

void WaylandSurfaceBase::drawFrame() {
  if (!configured_ || !surface_ || width_ <= 0 || height_ <= 0)
    return;
  dirty_ = false;

  double scale = static_cast<double>(scale120_) / 120.0;
  int bufW = std::max(1, static_cast<int>(std::round(width_ * scale)));
  int bufH = std::max(1, static_cast<int>(std::round(height_ * scale)));

  ShmSlot *slot = acquireSlot(bufW, bufH);
  if (!slot || !slot->cairoSurf) {
    dirty_ = true;
    return;
  }

  cairo_t *cr = cairo_create(slot->cairoSurf);
  cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
  cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  cairo_scale(cr, scale, scale);
  if (hasPaintBounds_ && paintW_ > 0 && paintH_ > 0) {
    cairo_rectangle(cr, paintX_, paintY_, paintW_, paintH_);
    cairo_clip(cr);
  }
  if (onRender)
    onRender(cr, width_, height_);
  cairo_destroy(cr);
  cairo_surface_flush(slot->cairoSurf);

  slot->busy = true;
  wl_surface_attach(surface_, slot->buffer, 0, 0);
  if (viewport_) {
    wp_viewport_set_destination(viewport_, width_, height_);
  }
  wl_surface_damage_buffer(surface_, 0, 0, bufW, bufH);

  if (frameCb_) {
    wl_callback_destroy(frameCb_);
    frameCb_ = nullptr;
  }
  frameCb_ = wl_surface_frame(surface_);
  wl_callback_add_listener(frameCb_, &kFrameListener, this);
  framePending_ = true;

  wl_surface_commit(surface_);
}

// =========================================================================
// LayerSurface
// =========================================================================

LayerSurface::LayerSurface(WaylandApp &app) : WaylandSurfaceBase(app) {}
LayerSurface::~LayerSurface() { destroy(); }

bool LayerSurface::create(wl_output *output, uint32_t layer, uint32_t anchor,
                          int32_t width, int32_t height, const std::string &ns,
                          uint32_t keyboardInteractivity, int32_t exclusiveZone,
                          int32_t marginTop, int32_t marginRight,
                          int32_t marginBottom, int32_t marginLeft) {
  destroy();
  if (!app_.compositor() || !app_.layerShell())
    return false;

  output_ = output;
  reqWidth_ = width;
  reqHeight_ = height;

  surface_ = wl_compositor_create_surface(app_.compositor());
  if (!surface_)
    return false;
  initSurfaceScaling();

  layerSurface_ = zwlr_layer_shell_v1_get_layer_surface(
      app_.layerShell(), surface_, output, layer, ns.c_str());
  if (!layerSurface_) {
    destroy();
    return false;
  }

  zwlr_layer_surface_v1_add_listener(layerSurface_, &kLayerSurfaceListener,
                                     this);
  zwlr_layer_surface_v1_set_anchor(layerSurface_, anchor);
  zwlr_layer_surface_v1_set_size(layerSurface_, static_cast<uint32_t>(width),
                                 static_cast<uint32_t>(height));
  zwlr_layer_surface_v1_set_exclusive_zone(layerSurface_, exclusiveZone);
  zwlr_layer_surface_v1_set_margin(layerSurface_, marginTop, marginRight,
                                   marginBottom, marginLeft);
  zwlr_layer_surface_v1_set_keyboard_interactivity(layerSurface_,
                                                   keyboardInteractivity);
  wl_surface_commit(surface_);

  app_.registerSurface(this);
  return true;
}

void LayerSurface::destroy() {
  cleanupCommon();
  hasInputRect_ = false;
  if (layerSurface_) {
    zwlr_layer_surface_v1_destroy(layerSurface_);
    layerSurface_ = nullptr;
  }
  if (surface_) {
    wl_surface_destroy(surface_);
    surface_ = nullptr;
  }
  width_ = 0;
  height_ = 0;
  reqWidth_ = 0;
  reqHeight_ = 0;
}

void LayerSurface::setSize(int32_t width, int32_t height) {
  if (!layerSurface_)
    return;
  if (reqWidth_ == width && reqHeight_ == height)
    return;
  reqWidth_ = width;
  reqHeight_ = height;
  zwlr_layer_surface_v1_set_size(layerSurface_, static_cast<uint32_t>(width),
                                 static_cast<uint32_t>(height));
}

void LayerSurface::setAnchor(uint32_t anchor) {
  if (layerSurface_)
    zwlr_layer_surface_v1_set_anchor(layerSurface_, anchor);
}

void LayerSurface::setLayer(uint32_t layer) {
  if (layerSurface_)
    zwlr_layer_surface_v1_set_layer(layerSurface_, layer);
}

void LayerSurface::setMargins(int32_t top, int32_t right, int32_t bottom,
                              int32_t left) {
  if (layerSurface_)
    zwlr_layer_surface_v1_set_margin(layerSurface_, top, right, bottom, left);
}

void LayerSurface::setExclusiveZone(int32_t zone) {
  if (layerSurface_)
    zwlr_layer_surface_v1_set_exclusive_zone(layerSurface_, zone);
}

void LayerSurface::setKeyboardInteractivity(uint32_t mode) {
  if (layerSurface_)
    zwlr_layer_surface_v1_set_keyboard_interactivity(layerSurface_, mode);
}

bool LayerSurface::setInputRect(int32_t x, int32_t y, int32_t w, int32_t h) {
  if (!surface_ || !app_.compositor())
    return false;
  if (hasInputRect_ && lastInputX_ == x && lastInputY_ == y &&
      lastInputW_ == w && lastInputH_ == h) {
    return false;
  }
  wl_region *reg = wl_compositor_create_region(app_.compositor());
  if (!reg)
    return false;
  if (w > 0 && h > 0)
    wl_region_add(reg, x, y, w, h);
  wl_surface_set_input_region(surface_, reg);
  wl_region_destroy(reg);
  hasInputRect_ = true;
  lastInputX_ = x;
  lastInputY_ = y;
  lastInputW_ = w;
  lastInputH_ = h;
  return true;
}

void LayerSurface::commitState() {
  if (surface_)
    wl_surface_commit(surface_);
}

void LayerSurface::handleConfigure(uint32_t, uint32_t w, uint32_t h) {
  width_ = (w > 0) ? static_cast<int>(w) : reqWidth_;
  height_ = (h > 0) ? static_cast<int>(h) : reqHeight_;
  configured_ = true;
  auto cb = onConfigured;
  dirty_ = true;
  drawFrame();
  if (cb)
    cb(width_, height_);
}

// =========================================================================
// XdgWindow
// =========================================================================

XdgWindow::XdgWindow(WaylandApp &app) : WaylandSurfaceBase(app) {}
XdgWindow::~XdgWindow() { destroy(); }

bool XdgWindow::create(int32_t width, int32_t height, const std::string &title,
                       const std::string &appId, int32_t minW, int32_t minH) {
  destroy();
  if (!app_.compositor() || !app_.xdgWmBase())
    return false;

  reqWidth_ = width;
  reqHeight_ = height;
  pendingW_ = width;
  pendingH_ = height;

  surface_ = wl_compositor_create_surface(app_.compositor());
  if (!surface_)
    return false;
  initSurfaceScaling();

  xdgSurface_ = xdg_wm_base_get_xdg_surface(app_.xdgWmBase(), surface_);
  if (!xdgSurface_) {
    destroy();
    return false;
  }
  xdg_surface_add_listener(xdgSurface_, &kXdgSurfaceListener, this);

  toplevel_ = xdg_surface_get_toplevel(xdgSurface_);
  if (!toplevel_) {
    destroy();
    return false;
  }
  xdg_toplevel_add_listener(toplevel_, &kXdgToplevelListener, this);
  xdg_toplevel_set_title(toplevel_, title.c_str());
  xdg_toplevel_set_app_id(toplevel_, appId.c_str());
  xdg_toplevel_set_min_size(toplevel_, minW, minH);

  wl_surface_commit(surface_);
  app_.registerSurface(this);
  return true;
}

void XdgWindow::destroy() {
  cleanupCommon();
  if (toplevel_) {
    xdg_toplevel_destroy(toplevel_);
    toplevel_ = nullptr;
  }
  if (xdgSurface_) {
    xdg_surface_destroy(xdgSurface_);
    xdgSurface_ = nullptr;
  }
  if (surface_) {
    wl_surface_destroy(surface_);
    surface_ = nullptr;
  }
  width_ = 0;
  height_ = 0;
}

void XdgWindow::startMove(uint32_t serial) {
  if (toplevel_ && app_.seat()) {
    xdg_toplevel_move(toplevel_, app_.seat(), serial);
  }
}

void XdgWindow::handleToplevelConfigure(int32_t w, int32_t h) {
  pendingW_ = (w > 0) ? w : reqWidth_;
  pendingH_ = (h > 0) ? h : reqHeight_;
}

void XdgWindow::handleSurfaceConfigure(uint32_t) {
  width_ = (pendingW_ > 0) ? pendingW_ : reqWidth_;
  height_ = (pendingH_ > 0) ? pendingH_ : reqHeight_;
  configured_ = true;
  auto cb = onConfigured;
  dirty_ = true;
  drawFrame();
  if (cb)
    cb(width_, height_);
}

// =========================================================================
// PopupSurface (xdg_popup parented to zwlr_layer_surface_v1)
// =========================================================================

PopupSurface::PopupSurface(WaylandApp &app) : WaylandSurfaceBase(app) {}
PopupSurface::~PopupSurface() { destroy(); }

xdg_positioner *PopupSurface::buildPositioner(int32_t width, int32_t height,
                                              int32_t anchorX, int32_t anchorY,
                                              int32_t anchorW, int32_t anchorH,
                                              bool barAtBottom,
                                              int32_t offsetY) const {
  if (!app_.xdgWmBase())
    return nullptr;
  xdg_positioner *pos = xdg_wm_base_create_positioner(app_.xdgWmBase());
  if (!pos)
    return nullptr;
  xdg_positioner_set_size(pos, std::max(1, width), std::max(1, height));
  xdg_positioner_set_anchor_rect(pos, anchorX, anchorY, std::max(1, anchorW),
                                 std::max(1, anchorH));
  xdg_positioner_set_anchor(pos, barAtBottom ? XDG_POSITIONER_ANCHOR_TOP
                                             : XDG_POSITIONER_ANCHOR_BOTTOM);
  xdg_positioner_set_gravity(pos, barAtBottom ? XDG_POSITIONER_GRAVITY_TOP
                                              : XDG_POSITIONER_GRAVITY_BOTTOM);
  xdg_positioner_set_offset(pos, 0, offsetY);
  xdg_positioner_set_constraint_adjustment(
      pos, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
               XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y |
               XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
  if (xdg_positioner_get_version(pos) >=
      XDG_POSITIONER_SET_REACTIVE_SINCE_VERSION) {
    xdg_positioner_set_reactive(pos);
  }
  return pos;
}

bool PopupSurface::create(zwlr_layer_surface_v1 *parentLayer, int32_t width,
                          int32_t height, int32_t anchorX, int32_t anchorY,
                          int32_t anchorW, int32_t anchorH, bool barAtBottom,
                          int32_t offsetY, bool interactive, int32_t inputX,
                          int32_t inputY, int32_t inputW, int32_t inputH) {
  destroy();
  if (!parentLayer || !app_.compositor() || !app_.xdgWmBase())
    return false;

  parentLayer_ = parentLayer;
  reqWidth_ = std::max(1, width);
  reqHeight_ = std::max(1, height);
  pendingW_ = reqWidth_;
  pendingH_ = reqHeight_;

  surface_ = wl_compositor_create_surface(app_.compositor());
  if (!surface_) {
    parentLayer_ = nullptr;
    return false;
  }
  initSurfaceScaling();

  xdgSurface_ = xdg_wm_base_get_xdg_surface(app_.xdgWmBase(), surface_);
  if (!xdgSurface_) {
    destroy();
    return false;
  }
  xdg_surface_add_listener(xdgSurface_, &kPopupXdgSurfaceListener, this);

  xdg_positioner *pos = buildPositioner(reqWidth_, reqHeight_, anchorX, anchorY,
                                        anchorW, anchorH, barAtBottom, offsetY);
  if (!pos) {
    destroy();
    return false;
  }
  xdgPopup_ = xdg_surface_get_popup(xdgSurface_, nullptr, pos);
  xdg_positioner_destroy(pos);
  if (!xdgPopup_) {
    destroy();
    return false;
  }
  xdg_popup_add_listener(xdgPopup_, &kXdgPopupListener, this);
  zwlr_layer_surface_v1_get_popup(parentLayer_, xdgPopup_);
  if (interactive)
    setInputRect(inputX, inputY, inputW, inputH);
  else
    setInputRect(0, 0, 0, 0);

  wl_surface_commit(surface_);
  app_.registerSurface(this);
  return true;
}

bool PopupSurface::reposition(int32_t width, int32_t height, int32_t anchorX,
                              int32_t anchorY, int32_t anchorW,
                              int32_t anchorH, bool barAtBottom,
                              int32_t offsetY, bool interactive,
                              int32_t inputX, int32_t inputY, int32_t inputW,
                              int32_t inputH) {
  if (!xdgPopup_ || !surface_ ||
      xdg_popup_get_version(xdgPopup_) < XDG_POPUP_REPOSITION_SINCE_VERSION) {
    return false;
  }
  reqWidth_ = std::max(1, width);
  reqHeight_ = std::max(1, height);
  pendingW_ = reqWidth_;
  pendingH_ = reqHeight_;

  xdg_positioner *pos = buildPositioner(reqWidth_, reqHeight_, anchorX, anchorY,
                                        anchorW, anchorH, barAtBottom, offsetY);
  if (!pos)
    return false;
  xdg_popup_reposition(xdgPopup_, pos, ++repositionToken_);
  xdg_positioner_destroy(pos);

  if (interactive)
    setInputRect(inputX, inputY, inputW, inputH);
  else
    setInputRect(0, 0, 0, 0);
  wl_surface_commit(surface_);
  return true;
}

bool PopupSurface::setInputRect(int32_t x, int32_t y, int32_t w, int32_t h) {
  if (!surface_ || !app_.compositor())
    return false;
  if (hasInputRect_ && lastInputX_ == x && lastInputY_ == y &&
      lastInputW_ == w && lastInputH_ == h) {
    return false;
  }
  wl_region *reg = wl_compositor_create_region(app_.compositor());
  if (!reg)
    return false;
  if (w > 0 && h > 0)
    wl_region_add(reg, x, y, w, h);
  wl_surface_set_input_region(surface_, reg);
  wl_region_destroy(reg);
  hasInputRect_ = true;
  lastInputX_ = x;
  lastInputY_ = y;
  lastInputW_ = w;
  lastInputH_ = h;
  return true;
}

void PopupSurface::commitState() {
  if (surface_)
    wl_surface_commit(surface_);
}

void PopupSurface::destroy() {
  cleanupCommon();
  hasInputRect_ = false;
  if (xdgPopup_) {
    xdg_popup_destroy(xdgPopup_);
    xdgPopup_ = nullptr;
  }
  if (xdgSurface_) {
    xdg_surface_destroy(xdgSurface_);
    xdgSurface_ = nullptr;
  }
  if (surface_) {
    wl_surface_destroy(surface_);
    surface_ = nullptr;
  }
  parentLayer_ = nullptr;
  width_ = 0;
  height_ = 0;
  reqWidth_ = 0;
  reqHeight_ = 0;
  pendingW_ = 0;
  pendingH_ = 0;
}

void PopupSurface::handlePopupConfigure(int32_t, int32_t, int32_t w,
                                        int32_t h) {
  pendingW_ = (w > 0) ? w : reqWidth_;
  pendingH_ = (h > 0) ? h : reqHeight_;
}

void PopupSurface::handlePopupDone() {
  auto cb = onClosed;
  destroy();
  if (cb)
    cb();
}

void PopupSurface::handleSurfaceConfigure(uint32_t) {
  width_ = (pendingW_ > 0) ? pendingW_ : reqWidth_;
  height_ = (pendingH_ > 0) ? pendingH_ : reqHeight_;
  configured_ = true;
  auto cb = onConfigured;
  dirty_ = true;
  drawFrame();
  if (cb)
    cb(width_, height_);
}

// =========================================================================
// WaylandApp
// =========================================================================

WaylandApp::WaylandApp() = default;
WaylandApp::~WaylandApp() { shutdown(); }

bool WaylandApp::allocateShmSlot(wl_shm *shm, ShmSlot &slot, int w, int h) {
  if (!shm || w <= 0 || h <= 0)
    return false;
  int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, w);
  if (stride <= 0)
    return false;
  size_t uStride = static_cast<size_t>(stride);
  size_t uH = static_cast<size_t>(h);
  if (uStride > static_cast<size_t>(std::numeric_limits<int32_t>::max()) / uH)
    return false;
  size_t size = uStride * uH;
  int fd = createAnonFile(size);
  if (fd < 0)
    return false;
  void *data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (data == MAP_FAILED) {
    close(fd);
    return false;
  }
  cairo_surface_t *cs = cairo_image_surface_create_for_data(
      static_cast<unsigned char *>(data), CAIRO_FORMAT_ARGB32, w, h, stride);
  if (!cs || cairo_surface_status(cs) != CAIRO_STATUS_SUCCESS) {
    if (cs)
      cairo_surface_destroy(cs);
    munmap(data, size);
    close(fd);
    return false;
  }
  wl_shm_pool *pool = wl_shm_create_pool(shm, fd, static_cast<int32_t>(size));
  close(fd);
  if (!pool) {
    cairo_surface_destroy(cs);
    munmap(data, size);
    return false;
  }
  wl_buffer *buf =
      wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (!buf) {
    cairo_surface_destroy(cs);
    munmap(data, size);
    return false;
  }
  slot.buffer = buf;
  slot.cairoSurf = cs;
  slot.data = data;
  slot.size = size;
  slot.width = w;
  slot.height = h;
  slot.stride = stride;
  slot.busy = false;
  wl_buffer_add_listener(buf, &kBufferListener, &slot);
  return true;
}

void WaylandApp::destroyShmSlot(ShmSlot &slot) {
  if (slot.cairoSurf) {
    cairo_surface_destroy(slot.cairoSurf);
    slot.cairoSurf = nullptr;
  }
  if (slot.buffer) {
    wl_buffer_destroy(slot.buffer);
    slot.buffer = nullptr;
  }
  if (slot.data && slot.size > 0) {
    munmap(slot.data, slot.size);
    slot.data = nullptr;
  }
  slot.size = 0;
  slot.width = 0;
  slot.height = 0;
  slot.stride = 0;
  slot.busy = false;
}

bool WaylandApp::init() {
  display_ = wl_display_connect(nullptr);
  if (!display_)
    return false;

  xkbCtx_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  registry_ = wl_display_get_registry(display_);
  wl_registry_add_listener(registry_, &kRegistryListener, this);
  wl_display_roundtrip(display_);
  wl_display_roundtrip(display_);
  initialized_ = true;

  return compositor_ && shm_ && layerShell_;
}

void WaylandApp::shutdown() {
  cleanupFocusGrab();
  persistentGrabSurfaces_.clear();
  dismissableGrabSurfaces_.clear();

  if (cursorShapeDev_) {
    wp_cursor_shape_device_v1_destroy(cursorShapeDev_);
    cursorShapeDev_ = nullptr;
  }
  if (cursorShapeMgr_) {
    wp_cursor_shape_manager_v1_destroy(cursorShapeMgr_);
    cursorShapeMgr_ = nullptr;
  }
  if (focusGrabMgr_) {
    hyprland_focus_grab_manager_v1_destroy(focusGrabMgr_);
    focusGrabMgr_ = nullptr;
  }
  if (fractionalScaleMgr_) {
    wp_fractional_scale_manager_v1_destroy(fractionalScaleMgr_);
    fractionalScaleMgr_ = nullptr;
  }
  if (viewporter_) {
    wp_viewporter_destroy(viewporter_);
    viewporter_ = nullptr;
  }
  if (pointer_) {
    if (wl_pointer_get_version(pointer_) >= WL_POINTER_RELEASE_SINCE_VERSION)
      wl_pointer_release(pointer_);
    else
      wl_pointer_destroy(pointer_);
    pointer_ = nullptr;
  }
  if (keyboard_) {
    if (wl_keyboard_get_version(keyboard_) >= WL_KEYBOARD_RELEASE_SINCE_VERSION)
      wl_keyboard_release(keyboard_);
    else
      wl_keyboard_destroy(keyboard_);
    keyboard_ = nullptr;
  }
  if (seat_) {
    if (wl_seat_get_version(seat_) >= WL_SEAT_RELEASE_SINCE_VERSION)
      wl_seat_release(seat_);
    else
      wl_seat_destroy(seat_);
    seat_ = nullptr;
  }
  for (auto &o : outputs_) {
    if (o->xdgOutput)
      zxdg_output_v1_destroy(o->xdgOutput);
    if (o->output) {
      if (wl_output_get_version(o->output) >= WL_OUTPUT_RELEASE_SINCE_VERSION)
        wl_output_release(o->output);
      else
        wl_output_destroy(o->output);
    }
  }
  outputs_.clear();
  if (xdgOutputMgr_) {
    zxdg_output_manager_v1_destroy(xdgOutputMgr_);
    xdgOutputMgr_ = nullptr;
  }
  if (xdgWmBase_) {
    xdg_wm_base_destroy(xdgWmBase_);
    xdgWmBase_ = nullptr;
  }
  if (layerShell_) {
    zwlr_layer_shell_v1_destroy(layerShell_);
    layerShell_ = nullptr;
  }
  if (shm_) {
    wl_shm_destroy(shm_);
    shm_ = nullptr;
  }
  if (compositor_) {
    wl_compositor_destroy(compositor_);
    compositor_ = nullptr;
  }
  if (registry_) {
    wl_registry_destroy(registry_);
    registry_ = nullptr;
  }
  if (xkbState_) {
    xkb_state_unref(xkbState_);
    xkbState_ = nullptr;
  }
  if (xkbKeymap_) {
    xkb_keymap_unref(xkbKeymap_);
    xkbKeymap_ = nullptr;
  }
  if (xkbCtx_) {
    xkb_context_unref(xkbCtx_);
    xkbCtx_ = nullptr;
  }
  if (display_) {
    wl_display_disconnect(display_);
    display_ = nullptr;
  }
  initialized_ = false;
}

OutputInfo *WaylandApp::findOutputByName(const std::string &name) const {
  for (const auto &o : outputs_) {
    if (o->name == name)
      return o.get();
  }
  return nullptr;
}

int WaylandApp::displayFd() const {
  return display_ ? wl_display_get_fd(display_) : -1;
}

void WaylandApp::prepareDispatch() {
  if (!display_)
    return;
  while (wl_display_prepare_read(display_) != 0)
    wl_display_dispatch_pending(display_);
  wl_display_flush(display_);
}

void WaylandApp::flush() {
  if (display_)
    wl_display_flush(display_);
}

void WaylandApp::dispatchEvents() {
  if (!display_)
    return;
  wl_display_read_events(display_);
  wl_display_dispatch_pending(display_);
}

void WaylandApp::roundtrip() {
  if (display_)
    wl_display_roundtrip(display_);
}

void WaylandApp::tick(uint64_t nowMs) {
  if (repeatActive_ && repeatRate_ > 0 && nowMs >= repeatNextMs_) {
    dispatchKey(repeatKey_);
    uint64_t interval =
        static_cast<uint64_t>(std::max(15, 1000 / repeatRate_));
    repeatNextMs_ = nowMs + interval;
  }
}

uint64_t WaylandApp::nextWakeupMs(uint64_t nowMs) const {
  if (!repeatActive_ || repeatRate_ <= 0)
    return std::numeric_limits<uint64_t>::max();
  return (repeatNextMs_ <= nowMs) ? 0 : (repeatNextMs_ - nowMs);
}

void WaylandApp::flushDirtySurfaces() {
  // Snapshot vector in case rendering mutates surface registration
  auto list = surfaces_;
  for (auto *s : list) {
    if (!s || std::find(surfaces_.begin(), surfaces_.end(), s) == surfaces_.end())
      continue;
    if (s->configured_ && s->dirty_ && !s->framePending_) {
      s->drawFrame();
    }
  }
}

bool WaylandApp::hasReadyDirtySurface() const {
  for (auto *s : surfaces_) {
    if (s && s->configured_ && s->dirty_ && !s->framePending_)
      return true;
  }
  return false;
}

void WaylandApp::registerSurface(WaylandSurfaceBase *s) {
  surfaces_.push_back(s);
}

void WaylandApp::unregisterSurface(WaylandSurfaceBase *s) {
  if (pointerSurface_ == s)
    pointerSurface_ = nullptr;
  if (keyboardSurface_ == s) {
    keyboardSurface_ = nullptr;
    repeatActive_ = false;
  }
  surfaces_.erase(std::remove(surfaces_.begin(), surfaces_.end(), s),
                  surfaces_.end());
}

WaylandSurfaceBase *WaylandApp::findSurface(wl_surface *s) const {
  for (auto *ls : surfaces_) {
    if (ls->surface() == s)
      return ls;
  }
  return nullptr;
}

void WaylandApp::addPersistentSurface(wl_surface *surf) {
  if (!surf)
    return;
  if (std::find(persistentGrabSurfaces_.begin(), persistentGrabSurfaces_.end(),
                surf) == persistentGrabSurfaces_.end()) {
    persistentGrabSurfaces_.push_back(surf);
    if (!dismissableGrabSurfaces_.empty())
      rebuildFocusGrab();
  }
}

void WaylandApp::removePersistentSurface(wl_surface *surf) {
  auto it = std::find(persistentGrabSurfaces_.begin(),
                      persistentGrabSurfaces_.end(), surf);
  if (it != persistentGrabSurfaces_.end()) {
    persistentGrabSurfaces_.erase(it);
    if (!dismissableGrabSurfaces_.empty())
      rebuildFocusGrab();
  }
}

void WaylandApp::addDismissableSurface(wl_surface *surf,
                                       std::function<void()> onDismiss) {
  if (!surf)
    return;
  for (auto &d : dismissableGrabSurfaces_) {
    if (d.surf == surf) {
      d.onDismiss = std::move(onDismiss);
      return;
    }
  }
  dismissableGrabSurfaces_.push_back({surf, std::move(onDismiss)});
  rebuildFocusGrab();
}

void WaylandApp::removeDismissableSurface(wl_surface *surf) {
  auto prev = dismissableGrabSurfaces_.size();
  dismissableGrabSurfaces_.erase(
      std::remove_if(dismissableGrabSurfaces_.begin(),
                     dismissableGrabSurfaces_.end(),
                     [surf](const DismissableEntry &e) {
                       return e.surf == surf;
                     }),
      dismissableGrabSurfaces_.end());
  if (dismissableGrabSurfaces_.size() != prev)
    rebuildFocusGrab();
}

void WaylandApp::rebuildFocusGrab() {
  cleanupFocusGrab();
  if (!focusGrabMgr_ || dismissableGrabSurfaces_.empty())
    return;
  focusGrab_ = hyprland_focus_grab_manager_v1_create_grab(focusGrabMgr_);
  if (!focusGrab_)
    return;
  hyprland_focus_grab_v1_add_listener(focusGrab_, &kFocusGrabListener, this);
  for (wl_surface *s : persistentGrabSurfaces_) {
    if (s)
      hyprland_focus_grab_v1_add_surface(focusGrab_, s);
  }
  for (const auto &d : dismissableGrabSurfaces_) {
    if (d.surf)
      hyprland_focus_grab_v1_add_surface(focusGrab_, d.surf);
  }
  hyprland_focus_grab_v1_commit(focusGrab_);
  if (display_)
    wl_display_flush(display_);
}

void WaylandApp::cleanupFocusGrab() {
  if (focusGrab_) {
    hyprland_focus_grab_v1_destroy(focusGrab_);
    focusGrab_ = nullptr;
    if (display_)
      wl_display_flush(display_);
  }
}

void WaylandApp::onFocusGrabCleared() {
  cleanupFocusGrab();
  auto pending = dismissableGrabSurfaces_;
  dismissableGrabSurfaces_.clear();
  for (const auto &d : pending) {
    if (d.onDismiss)
      d.onDismiss();
  }
}

void WaylandApp::onRegistryGlobal(uint32_t name, const char *iface,
                                  uint32_t ver) {
  if (std::strcmp(iface, wl_compositor_interface.name) == 0) {
    compositor_ = static_cast<wl_compositor *>(
        wl_registry_bind(registry_, name, &wl_compositor_interface,
                         std::min(ver, 5u)));
  } else if (std::strcmp(iface, wl_shm_interface.name) == 0) {
    shm_ = static_cast<wl_shm *>(
        wl_registry_bind(registry_, name, &wl_shm_interface, 1));
  } else if (std::strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0) {
    layerShell_ = static_cast<zwlr_layer_shell_v1 *>(
        wl_registry_bind(registry_, name, &zwlr_layer_shell_v1_interface,
                         std::min(ver, 4u)));
  } else if (std::strcmp(iface, xdg_wm_base_interface.name) == 0) {
    xdgWmBase_ = static_cast<xdg_wm_base *>(
        wl_registry_bind(registry_, name, &xdg_wm_base_interface,
                         std::min(ver, 5u)));
    xdg_wm_base_add_listener(xdgWmBase_, &kXdgWmBaseListener, this);
  } else if (std::strcmp(iface, wl_seat_interface.name) == 0) {
    seat_ = static_cast<wl_seat *>(
        wl_registry_bind(registry_, name, &wl_seat_interface,
                         std::min(ver, 7u)));
    wl_seat_add_listener(seat_, &kSeatListener, this);
  } else if (std::strcmp(iface, wl_output_interface.name) == 0) {
    auto info = std::make_unique<OutputInfo>();
    info->globalName = name;
    info->output = static_cast<wl_output *>(
        wl_registry_bind(registry_, name, &wl_output_interface,
                         std::min(ver, 4u)));
    wl_output_add_listener(info->output, &kOutputListener, info.get());
    if (xdgOutputMgr_) {
      info->xdgOutput =
          zxdg_output_manager_v1_get_xdg_output(xdgOutputMgr_, info->output);
      zxdg_output_v1_add_listener(info->xdgOutput, &kXdgOutputListener,
                                  info.get());
    }
    OutputInfo *raw = info.get();
    outputs_.push_back(std::move(info));
    if (initialized_ && onOutputAdded) {
      wl_display_roundtrip(display_);
      onOutputAdded(raw);
    }
  } else if (std::strcmp(iface, zxdg_output_manager_v1_interface.name) == 0) {
    xdgOutputMgr_ = static_cast<zxdg_output_manager_v1 *>(
        wl_registry_bind(registry_, name, &zxdg_output_manager_v1_interface,
                         std::min(ver, 3u)));
    for (auto &o : outputs_) {
      if (!o->xdgOutput && o->output) {
        o->xdgOutput =
            zxdg_output_manager_v1_get_xdg_output(xdgOutputMgr_, o->output);
        zxdg_output_v1_add_listener(o->xdgOutput, &kXdgOutputListener, o.get());
      }
    }
  } else if (std::strcmp(iface, wp_cursor_shape_manager_v1_interface.name) ==
             0) {
    cursorShapeMgr_ = static_cast<wp_cursor_shape_manager_v1 *>(
        wl_registry_bind(registry_, name,
                         &wp_cursor_shape_manager_v1_interface, 1));
  } else if (std::strcmp(iface, hyprland_focus_grab_manager_v1_interface.name) ==
             0) {
    focusGrabMgr_ = static_cast<hyprland_focus_grab_manager_v1 *>(
        wl_registry_bind(registry_, name,
                         &hyprland_focus_grab_manager_v1_interface, 1));
  } else if (std::strcmp(iface, wp_viewporter_interface.name) == 0) {
    viewporter_ = static_cast<wp_viewporter *>(
        wl_registry_bind(registry_, name, &wp_viewporter_interface, 1));
  } else if (std::strcmp(iface,
                         wp_fractional_scale_manager_v1_interface.name) == 0) {
    fractionalScaleMgr_ = static_cast<wp_fractional_scale_manager_v1 *>(
        wl_registry_bind(registry_, name,
                         &wp_fractional_scale_manager_v1_interface, 1));
  }
}

void WaylandApp::onRegistryRemove(uint32_t name) {
  std::string removedName;
  bool removed = false;
  outputs_.erase(
      std::remove_if(outputs_.begin(), outputs_.end(),
                     [&](const std::unique_ptr<OutputInfo> &o) {
                       if (o->globalName == name) {
                         removed = true;
                         removedName = o->name;
                         if (o->xdgOutput)
                           zxdg_output_v1_destroy(o->xdgOutput);
                         if (o->output) {
                           if (wl_output_get_version(o->output) >=
                               WL_OUTPUT_RELEASE_SINCE_VERSION)
                             wl_output_release(o->output);
                           else
                             wl_output_destroy(o->output);
                         }
                         return true;
                       }
                       return false;
                     }),
      outputs_.end());
  if (removed && onOutputRemoved) {
    onOutputRemoved(removedName);
  }
}

void WaylandApp::onSeatCapabilities(uint32_t caps) {
  if ((caps & WL_SEAT_CAPABILITY_POINTER) && !pointer_) {
    pointer_ = wl_seat_get_pointer(seat_);
    wl_pointer_add_listener(pointer_, &kPointerListener, this);
    if (cursorShapeMgr_) {
      cursorShapeDev_ = wp_cursor_shape_manager_v1_get_pointer(cursorShapeMgr_,
                                                               pointer_);
    }
  } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && pointer_) {
    if (cursorShapeDev_) {
      wp_cursor_shape_device_v1_destroy(cursorShapeDev_);
      cursorShapeDev_ = nullptr;
    }
    if (wl_pointer_get_version(pointer_) >= WL_POINTER_RELEASE_SINCE_VERSION)
      wl_pointer_release(pointer_);
    else
      wl_pointer_destroy(pointer_);
    pointer_ = nullptr;
  }

  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !keyboard_) {
    keyboard_ = wl_seat_get_keyboard(seat_);
    wl_keyboard_add_listener(keyboard_, &kKeyboardListener, this);
  } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && keyboard_) {
    if (wl_keyboard_get_version(keyboard_) >= WL_KEYBOARD_RELEASE_SINCE_VERSION)
      wl_keyboard_release(keyboard_);
    else
      wl_keyboard_destroy(keyboard_);
    keyboard_ = nullptr;
    repeatActive_ = false;
  }
}

void WaylandApp::setCursor(CursorKind kind) {
  if (kind == currentCursor_ || !cursorShapeDev_ || pointerEnterSerial_ == 0)
    return;
  currentCursor_ = kind;
  uint32_t shape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
  if (kind == CursorKind::Pointer)
    shape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER;
  else if (kind == CursorKind::IBeam)
    shape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT;
  else if (kind == CursorKind::Grabbing)
    shape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRABBING;
  wp_cursor_shape_device_v1_set_shape(cursorShapeDev_, pointerEnterSerial_,
                                      shape);
}

void WaylandApp::onPointerEnter(wl_surface *surf, double x, double y,
                                uint32_t serial) {
  pointerEnterSerial_ = serial;
  pointerSurface_ = findSurface(surf);
  pointerX_ = x;
  pointerY_ = y;
  currentCursor_ = CursorKind::Default;
  if (cursorShapeDev_) {
    wp_cursor_shape_device_v1_set_shape(cursorShapeDev_, serial,
                                        WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
  }
  if (pointerSurface_ && pointerSurface_->onPointerEnter) {
    auto cb = pointerSurface_->onPointerEnter;
    cb(x, y);
  }
}

void WaylandApp::onPointerLeave(wl_surface *surf) {
  auto *ls = findSurface(surf);
  if (ls && ls == pointerSurface_) {
    pointerSurface_ = nullptr;
    if (ls->onPointerLeave) {
      auto cb = ls->onPointerLeave;
      cb();
    }
  }
}

void WaylandApp::onPointerMotion(double x, double y) {
  pointerX_ = x;
  pointerY_ = y;
  if (pointerSurface_ && pointerSurface_->onPointerMotion) {
    auto cb = pointerSurface_->onPointerMotion;
    cb(x, y);
  }
}

void WaylandApp::onPointerButton(uint32_t serial, uint32_t button,
                                 uint32_t state) {
  if (pointerSurface_ && pointerSurface_->onPointerButton) {
    auto cb = pointerSurface_->onPointerButton;
    cb(button, state == WL_POINTER_BUTTON_STATE_PRESSED, pointerX_, pointerY_,
       serial);
  }
}

void WaylandApp::onPointerAxis(uint32_t axis, double value) {
  if (pointerSurface_ && pointerSurface_->onPointerAxis) {
    auto cb = pointerSurface_->onPointerAxis;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL)
      cb(0.0, value);
    else
      cb(value, 0.0);
  }
}

void WaylandApp::onKeyboardKeymap(uint32_t fmt, int32_t fd, uint32_t size) {
  if (fd < 0)
    return;
  if (fmt != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || size == 0) {
    close(fd);
    return;
  }
  char *map =
      static_cast<char *>(mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0));
  close(fd);
  if (map == MAP_FAILED)
    return;
  xkb_keymap *km = xkb_keymap_new_from_string(
      xkbCtx_, map, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
  munmap(map, size);
  if (!km)
    return;
  xkb_state *st = xkb_state_new(km);
  if (!st) {
    xkb_keymap_unref(km);
    return;
  }
  if (xkbState_)
    xkb_state_unref(xkbState_);
  if (xkbKeymap_)
    xkb_keymap_unref(xkbKeymap_);
  xkbKeymap_ = km;
  xkbState_ = st;
}

void WaylandApp::onKeyboardEnter(wl_surface *surf) {
  keyboardSurface_ = findSurface(surf);
  if (keyboardSurface_ && keyboardSurface_->onKeyboardFocus) {
    auto cb = keyboardSurface_->onKeyboardFocus;
    cb(true);
  }
}

void WaylandApp::onKeyboardLeave(wl_surface *surf) {
  auto *ls = findSurface(surf);
  repeatActive_ = false;
  if (ls && ls == keyboardSurface_) {
    keyboardSurface_ = nullptr;
    if (ls->onKeyboardFocus) {
      auto cb = ls->onKeyboardFocus;
      cb(false);
    }
  }
}

void WaylandApp::dispatchKey(uint32_t key) {
  if (!keyboardSurface_ || !keyboardSurface_->onKey || !xkbState_)
    return;
  uint32_t xkbKey = key + 8;
  xkb_keysym_t sym = xkb_state_key_get_one_sym(xkbState_, xkbKey);
  char utf8Buf[64]{};
  int len = xkb_state_key_get_utf8(xkbState_, xkbKey, utf8Buf, sizeof(utf8Buf));
  std::string utf8 = (len > 0) ? std::string(utf8Buf, len) : "";

  if ((currentMods_ & (kModCtrl | kModAlt)) != 0 && sym > 0x00FF &&
      !(sym >= 0xFF00 && sym <= 0xFFFF)) {
    if (xkbKeymap_) {
      xkb_layout_index_t numLayouts = xkb_keymap_num_layouts(xkbKeymap_);
      bool mapped = false;
      for (xkb_layout_index_t layout = 0; layout < numLayouts && !mapped;
           ++layout) {
        const xkb_keysym_t *syms = nullptr;
        int nSyms = xkb_keymap_key_get_syms_by_level(xkbKeymap_, xkbKey, layout,
                                                     0, &syms);
        for (int i = 0; i < nSyms; ++i) {
          xkb_keysym_t s = syms[i];
          if ((s >= 'a' && s <= 'z') || (s >= 'A' && s <= 'Z') ||
              (s >= '0' && s <= '9')) {
            sym = s;
            mapped = true;
            break;
          }
        }
      }
    }
  }

  auto cb = keyboardSurface_->onKey;
  cb(sym, currentMods_, utf8);
}

void WaylandApp::onKeyboardKey(uint32_t key, uint32_t state) {
  if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
    dispatchKey(key);
    if (xkbKeymap_ && xkb_keymap_key_repeats(xkbKeymap_, key + 8) &&
        repeatRate_ > 0) {
      repeatActive_ = true;
      repeatKey_ = key;
      repeatNextMs_ =
          steadyNowMs() + static_cast<uint64_t>(std::max(100, repeatDelayMs_));
    }
  } else {
    if (repeatActive_ && repeatKey_ == key)
      repeatActive_ = false;
  }
}

void WaylandApp::onKeyboardModifiers(uint32_t dep, uint32_t lat, uint32_t lock,
                                     uint32_t grp) {
  if (!xkbState_)
    return;
  xkb_state_update_mask(xkbState_, dep, lat, lock, 0, 0, grp);
  uint32_t prev = currentMods_;
  currentMods_ = 0;
  if (xkb_state_mod_name_is_active(xkbState_, XKB_MOD_NAME_SHIFT,
                                   XKB_STATE_MODS_EFFECTIVE) > 0)
    currentMods_ |= kModShift;
  if (xkb_state_mod_name_is_active(xkbState_, XKB_MOD_NAME_CTRL,
                                   XKB_STATE_MODS_EFFECTIVE) > 0)
    currentMods_ |= kModCtrl;
  if (xkb_state_mod_name_is_active(xkbState_, XKB_MOD_NAME_ALT,
                                   XKB_STATE_MODS_EFFECTIVE) > 0)
    currentMods_ |= kModAlt;
  if (xkb_state_mod_name_is_active(xkbState_, XKB_MOD_NAME_LOGO,
                                   XKB_STATE_MODS_EFFECTIVE) > 0)
    currentMods_ |= kModSuper;
  if (currentMods_ != prev && onModifiersChanged)
    onModifiersChanged(currentMods_);
}

void WaylandApp::onKeyboardRepeatInfo(int32_t rate, int32_t delay) {
  repeatRate_ = rate;
  repeatDelayMs_ = delay;
}

void WaylandApp::setClipboardText(const std::string &text) {
  lcore::setClipboardText(text);
}

std::string WaylandApp::getClipboardText() {
  return lcore::getClipboardText();
}

} // namespace lbar
