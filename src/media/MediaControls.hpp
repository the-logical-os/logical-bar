#pragma once

#include "bar/BarState.hpp"
#include "core/Types.hpp"
#include "ui/BarPrimitives.hpp"

#include <logical-toolkit/SurfaceHost.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lbar::media {

enum class MediaHitKind { None, Card, PlayPause, Prev, Next, SeekSlider };

struct MediaHitZone {
  MediaHitKind kind = MediaHitKind::None;
  Rect rect{};
  std::string dbusName;
  double durationSec = 0.0;
  int animId = 0;
};

struct CoverArtCacheEntry {
  ltk::Image art;
  ltk::Image blurred;
  Color dominant{0.26, 0.27, 0.35, 1.0};
  bool loaded = false;
};

struct PlayerAnimState {
  SpringValue playMorph{0.0}; // 0=paused(circle), 1=playing(squircle)
  std::vector<double> displayBands;
  std::string lastTitle;
  std::string prevTitle;
  SpringValue titleAnim{1.0};
  std::string lastArtist;
  std::string prevArtist;
  SpringValue artistAnim{1.0};
  bool initialized = false;
  double lastPosSec = 0.0;
  uint64_t lastPosSyncMs = 0;
  uint64_t seekHoldUntilMs = 0;
};

struct MediaControlsViewState {
  double openFrac = 1.0;
  double openSpatial = 1.0;
  double wavePhase = 0.0;
  bool draggingSeek = false;
  std::string dragPlayer;
  double dragSeekFrac = 0.0;

  ui::HoverAnimSet hoverAnims;
  std::unordered_map<std::string, PlayerAnimState> playerAnims;
  std::unordered_map<std::string, CoverArtCacheEntry> artCache;
  std::vector<MediaHitZone> hits;

  ~MediaControlsViewState();
  void clearArtCache();
};

void renderMediaControls(ltk::Painter &p, const BarServices &svc, int winW,
                         int winH, MediaControlsViewState &vs,
                         uint64_t nowMs = 0);

MediaHitZone hitTestMediaControls(const MediaControlsViewState &vs, double x,
                                  double y);

class MediaControls {
public:
  MediaControls(ltk::wayland::AppLoop &wl, BarServices &svc);
  ~MediaControls();

  void setOutput(ltk::wayland::OutputInfo *out) {
    if (output_ == out)
      return;
    output_ = out;
    if (open_ && surface_.isCreated())
      close();
  }
  void setTheme(const ltk::Theme &theme) { host_.setTheme(theme); }
  void open(double anchorCenterX = -1.0);
  void close();
  void toggle(double anchorCenterX = -1.0);
  void applyConfig();
  bool isOpen() const { return open_; }

  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void requestRedraw();
  void preloadArtForPlayers();

  MediaControlsViewState &viewState() { return vs_; }
  std::function<void()> onStateChanged;

private:
  void ensureArtLoaded(const MprisState &p);
  void updateSurfaceGeometry();
  void render(ltk::Painter &p, int w, int h);
  void handleMotion(double x, double y);
  void handleLeave();
  void handleButton(uint32_t btn, bool pressed, double x, double y);
  void handleKey(uint32_t keysym, uint32_t mods, const std::string &utf8);

  ltk::wayland::AppLoop &wl_;
  BarServices &svc_;
  ltk::wayland::OutputInfo *output_ = nullptr;
  ltk::wayland::LayerSurface surface_;
  ltk::SurfaceHost host_;
  ltk::wayland::CursorKind desiredCursor_ = ltk::wayland::CursorKind::Default;
  bool pointerInside_ = false;
  MediaControlsViewState vs_{};

  SpringValue openAnim_{1.0};
  std::unordered_set<std::string> downloadingUrls_;
  std::unordered_map<std::string, uint64_t> failedUrls_;
  std::unordered_map<std::string, int> failedFileRetries_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  bool open_ = false;
  double anchorCenterX_ = -1.0;
  int lastHeight_ = 0;
  uint64_t lastFrameMs_ = 0;
};

} // namespace lbar::media
