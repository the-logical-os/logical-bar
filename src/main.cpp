#include "bar/BarPopups.hpp"
#include "bar/BarState.hpp"
#include "bar/BarWindow.hpp"
#include "bar/BarWindowRender.hpp"
#include <logical-core/IpcServer.hpp>
#include <logical-toolkit/Toolkit.hpp>
#include "media/MediaControls.hpp"
#include "osd/OnScreenDisplay.hpp"
#include "services/BarDbusService.hpp"
#include "services/GameModeService.hpp"
#include "session/SessionScreen.hpp"
#include "sidebar_left/SidebarLeft.hpp"
#include "sidebar_right/SidebarRight.hpp"
#include "ui/BarPrimitives.hpp"

#include <algorithm>
#include <csignal>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <poll.h>
#include <vector>

namespace {

struct DynamicFdWatch {
  ltk::wayland::AppLoop &loop;
  std::function<int()> getFd;
  short events = POLLIN;
  ltk::wayland::AppLoop::FdCallback cb;
  int watchedFd = -1;
  int handle = 0;

  void sync() {
    int fd = getFd ? getFd() : -1;
    if (fd == watchedFd)
      return;
    stop();
    if (fd >= 0) {
      watchedFd = fd;
      handle = loop.watchFd(fd, events, cb);
    }
  }
  void stop() {
    if (handle != 0) {
      loop.unwatchFd(handle);
      handle = 0;
      watchedFd = -1;
    }
  }
  ~DynamicFdWatch() { stop(); }
};

} // namespace

int main(int argc, char **argv) {
  bool daemonMode = false;
  std::string ipcCmd;

  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--daemon") == 0 ||
        std::strcmp(argv[i], "-d") == 0) {
      daemonMode = true;
    } else if (std::strcmp(argv[i], "--ipc") == 0 && i + 1 < argc) {
      ipcCmd = argv[++i];
    } else if (std::strcmp(argv[i], "--quit") == 0) {
      ipcCmd = "quit";
    } else if (std::strcmp(argv[i], "--help") == 0 ||
               std::strcmp(argv[i], "-h") == 0) {
      std::cout << "Usage: logical-bar [OPTIONS]\n"
                << "  (no args) / --daemon   Start top bar and sidebars\n"
                << "  --ipc <cmd>            Send IPC command (bar toggle|open|close,\n"
                << "                         sidebarLeft toggle|open|close|detach,\n"
                << "                         sidebarRight toggle|open|close,\n"
                << "                         mediaControls toggle|open|close,\n"
                << "                         osd brightness|volume|gamma|hide,\n"
                << "                         session toggle|open|close, reload, quit)\n"
                << "  --quit                 Stop running logical-bar instance\n";
      return 0;
    }
  }

  if (!ipcCmd.empty() && !daemonMode) {
    if (lcore::IpcServer::sendCommand("logical-bar", ipcCmd))
      return 0;
    return 1;
  }

  std::signal(SIGPIPE, SIG_IGN);

  ltk::TextFieldState::setDefaultClipboard(
      [](const std::string &s) { ltk::wayland::AppLoop::setClipboardText(s); },
      []() { return ltk::wayland::AppLoop::getClipboardText(); });

  ltk::wayland::AppLoop wl;
  if (!wl.init(/*requireLayerShell=*/true)) {
    std::cerr << "logical-bar: failed to connect to Wayland compositor\n";
    return 1;
  }
  wl.enableSignalShutdown();

  int exitCode = 0;
  {
    lbar::BarServices svc;
    svc.initAll();

    lcore::IpcServer ipc("logical-bar", {.allowSubscribe = true});
    ipc.start();

    lbar::bar::BarPopups popups(wl, svc);
    lbar::osd::OnScreenDisplay osd(wl, svc);
    lbar::session::SessionScreen sessionScreen(wl, svc);
    lbar::media::MediaControls mediaControls(wl, svc);
    lbar::sl::SidebarLeft sidebarLeft(wl, svc);
    lbar::sr::SidebarRight sidebarRight(wl, svc);

    // Game Mode: state is pushed to IPC subscribers as "gamemode 0|1".
    lbar::GameModeService gameMode;
    auto gmLine = [&]() {
      return std::string("gamemode ") + (gameMode.active() ? "1" : "0");
    };
    ipc.onSubscribe = gmLine;

    std::vector<DynamicFdWatch> watches;
    auto syncAllWatches = [&]() {
      for (auto &w : watches)
        w.sync();
    };

    gameMode.onChanged = [&](bool a) {
      if (a) {
        // Drop overlays/popups so nothing sits above fullscreen (direct_scanout).
        popups.hideImmediate();
        osd.hideImmediate();
        sessionScreen.close();
        mediaControls.close();
        sidebarLeft.close();
        sidebarRight.close();
      }
      ltk::setSnapAnimations(a); // all transitions snap while active
      svc.quickToggles.setGameMode(a);
      ipc.broadcast(gmLine());
      syncAllWatches();
      if (!a)
        svc.onAnyChanged(); // single clean redraw with fresh state
    };
    svc.quickToggles.onToggleGameMode = [&]() {
      gameMode.setManual(!gameMode.active());
    };
    gameMode.init(&svc.hyprland);

    std::vector<std::unique_ptr<lbar::bar::BarWindow>> bars;

    lbar::BarDbusService dbusService;
    dbusService.onExternalHiddenChanged = [&](bool hidden) {
      svc.state.externalHidden = hidden;
      if (hidden) {
        popups.hideImmediate();
        osd.hideImmediate();
        sessionScreen.close();
        mediaControls.close();
        sidebarLeft.close();
        sidebarRight.close();
      }
      double nowF = lbar::steadyNowMsF();
      for (auto &b : bars) {
        b->onExternalHiddenChanged(hidden, nowF);
      }
      wl.flush();
    };
    dbusService.init();

    auto redrawBars = [&]() {
      for (auto &b : bars)
        b->requestRedraw();
    };
    sidebarLeft.onStateChanged = redrawBars;
    sidebarRight.onStateChanged = redrawBars;
    mediaControls.onStateChanged = redrawBars;
    popups.onTrayChanged = redrawBars;

    sidebarRight.onOpenSession = [&]() { sessionScreen.open(); };
    svc.brightness.onBrightnessAdjusted = [&]() {
      osd.show(lbar::osd::OsdKind::Brightness);
    };
    svc.brightness.onGammaAdjusted = [&]() {
      osd.show(lbar::osd::OsdKind::Gamma);
    };
    svc.audio.onVolumeAdjusted = [&]() {
      osd.show(lbar::osd::OsdKind::Volume);
    };

    auto outputAllowed = [&](const std::string &name) {
      const auto &list = svc.cfg.config().screenList;
      if (list.empty())
        return true;
      return std::find(list.begin(), list.end(), name) != list.end();
    };

    auto rebuildBars = [&]() {
      bars.clear();
      ltk::wayland::OutputInfo *primaryOut = nullptr;
      for (const auto &out : wl.outputs()) {
        if (outputAllowed(out->name)) {
          if (!primaryOut)
            primaryOut = out.get();
          auto bw = std::make_unique<lbar::bar::BarWindow>(wl, svc, popups,
                                                           out.get());
          bw->onToggleSidebarLeft = [&]() { sidebarLeft.toggle(); };
          bw->onToggleSidebarRight = [&]() { sidebarRight.toggle(); };
          bw->onToggleMediaControls = [&](double anchorCenterX) {
            mediaControls.toggle(anchorCenterX);
          };
          bw->create();
          bars.push_back(std::move(bw));
        }
      }
      osd.setOutput(primaryOut);
      sessionScreen.setOutput(primaryOut);
      mediaControls.setOutput(primaryOut);
      sidebarLeft.setOutput(primaryOut);
      sidebarRight.setOutput(primaryOut);
    };

    svc.onAnyChanged = [&]() {
      redrawBars();
      osd.requestRedraw();
      mediaControls.requestRedraw();
      sidebarLeft.requestRedraw();
      sidebarRight.requestRedraw();
    };
    svc.spectrum.onUpdated = [&]() { mediaControls.requestRedraw(); };
    svc.timers.onChanged = [&]() { sidebarRight.requestRedraw(); };
    svc.cfg.onConfigChanged = [&]() {
      svc.resources.setUpdateInterval(svc.cfg.config().resourcesUpdateInterval);
      svc.mpris.setFilterDuplicates(
          svc.cfg.config().mediaFilterDuplicatePlayers);
      svc.weather.configure(svc.cfg.config().weatherEnable,
                            svc.cfg.config().weatherEnableGps,
                            svc.cfg.config().weatherCity,
                            svc.cfg.config().weatherUseUscs,
                            svc.cfg.config().weatherFetchInterval);
      svc.timers.configure(svc.cfg.config().pomodoroFocus,
                           svc.cfg.config().pomodoroBreak,
                           svc.cfg.config().pomodoroLongBreak,
                           svc.cfg.config().pomodoroCyclesBeforeLongBreak);
      svc.translator.configure(svc.cfg.config().translatorSourceLang,
                               svc.cfg.config().translatorTargetLang,
                               svc.cfg.config().translatorDelay);
      for (auto &b : bars)
        b->applyConfig();
      osd.applyConfig();
      mediaControls.applyConfig();
      sidebarLeft.applyConfig();
      sidebarRight.applyConfig();
      osd.requestRedraw();
      mediaControls.requestRedraw();
      sidebarLeft.requestRedraw();
      sidebarRight.requestRedraw();
    };
    svc.cfg.onThemeChanged = [&]() {
      svc.icons.clearCaches();
      const auto &theme = svc.cfg.theme();
      for (auto &b : bars)
        b->setTheme(theme);
      popups.setTheme(theme);
      osd.setTheme(theme);
      mediaControls.setTheme(theme);
      sidebarLeft.setTheme(theme);
      sidebarRight.setTheme(theme);
      sessionScreen.setTheme(theme);
      redrawBars();
      osd.requestRedraw();
      mediaControls.requestRedraw();
      sidebarLeft.requestRedraw();
      sidebarRight.requestRedraw();
      sessionScreen.requestRedraw();
    };
    wl.onOutputAdded = [&](ltk::wayland::OutputInfo *) { rebuildBars(); };
    wl.onOutputRemoved = [&](const std::string &) { rebuildBars(); };
    wl.onModifiersChanged = [&](uint32_t mods) {
      svc.state.superDown = (mods & ltk::wayland::kModSuper) != 0;
    };

    auto applyBarVisibility = [&]() {
      for (auto &b : bars)
        b->applyConfig();
      osd.applyConfig();
      mediaControls.applyConfig();
      sidebarLeft.applyConfig();
      sidebarRight.applyConfig();
    };

    ipc.onCommand = [&](const std::string &cmd) {
      if (cmd == "quit") {
        wl.quit(0);
      } else if (cmd == "bar toggle") {
        svc.state.barOpen = !svc.state.barOpen;
        applyBarVisibility();
      } else if (cmd == "bar open") {
        svc.state.barOpen = true;
        applyBarVisibility();
      } else if (cmd == "bar close") {
        svc.state.barOpen = false;
        applyBarVisibility();
      } else if (cmd == "gamemode on" || cmd == "gamemode off" ||
                 cmd == "gamemode toggle") {
        gameMode.setManual(cmd == "gamemode toggle" ? !gameMode.active()
                                                    : cmd == "gamemode on");
      } else if (cmd == "gamemode auto on" || cmd == "gamemode auto off") {
        gameMode.setAuto(cmd == "gamemode auto on"); // for gamemode.ini hooks
      } else if (cmd == "reload") {
        svc.cfg.reloadAll();
        svc.quickToggles.reloadManifests();
        if (svc.cfg.onConfigChanged)
          svc.cfg.onConfigChanged();
        if (svc.cfg.onThemeChanged)
          svc.cfg.onThemeChanged();
      } else if (cmd == "sidebarLeft toggle") {
        sidebarLeft.toggle();
      } else if (cmd == "sidebarLeft open") {
        sidebarLeft.open();
      } else if (cmd == "sidebarLeft close") {
        sidebarLeft.close();
      } else if (cmd == "sidebarLeft detach") {
        sidebarLeft.toggleDetach();
      } else if (cmd == "sidebarRight toggle") {
        sidebarRight.toggle();
      } else if (cmd == "sidebarRight open") {
        sidebarRight.open();
      } else if (cmd == "sidebarRight close") {
        sidebarRight.close();
      } else if (cmd == "mediaControls toggle") {
        mediaControls.toggle();
      } else if (cmd == "mediaControls open") {
        mediaControls.open();
      } else if (cmd == "mediaControls close") {
        mediaControls.close();
      } else if (cmd == "osd brightness") {
        osd.show(lbar::osd::OsdKind::Brightness);
      } else if (cmd == "osd volume") {
        osd.show(lbar::osd::OsdKind::Volume);
      } else if (cmd == "osd gamma") {
        osd.show(lbar::osd::OsdKind::Gamma);
      } else if (cmd == "osd hide") {
        osd.hide();
      } else if (cmd == "session toggle") {
        sessionScreen.toggle();
      } else if (cmd == "session open") {
        sessionScreen.open();
      } else if (cmd == "session close") {
        sessionScreen.close();
      }
    };

    watches.reserve(14);
    auto addDynamicWatch = [&](std::function<int()> getFd, short events,
                               std::function<void(short)> fn) {
      watches.push_back(DynamicFdWatch{
          wl, std::move(getFd), events,
          [fn = std::move(fn), &syncAllWatches](int, short revents) {
            fn(revents);
            syncAllWatches();
          }});
    };

    short kInErrHup = POLLIN | POLLERR | POLLHUP;
    addDynamicWatch([&]() { return svc.tray.busFd(); }, kInErrHup,
                    [&](short) { svc.tray.processBusEvents(); });
    addDynamicWatch([&]() { return svc.mpris.busFd(); }, kInErrHup,
                    [&](short) { svc.mpris.processBusEvents(); });
    addDynamicWatch([&]() { return svc.notifications.busFd(); }, kInErrHup,
                    [&](short) { svc.notifications.processBusEvents(); });
    addDynamicWatch([&]() { return gameMode.active() ? -1 : svc.spectrum.fd(); },
                    kInErrHup, [&](short) { svc.spectrum.processEvents(); });
    addDynamicWatch([&]() { return svc.hyprland.eventFd(); }, kInErrHup,
                    [&](short) { svc.hyprland.processEvents(); });
    addDynamicWatch([&]() { return gameMode.busFd(); }, kInErrHup,
                    [&](short) { gameMode.processBusEvents(); });
    addDynamicWatch([&]() { return dbusService.busFd(); }, kInErrHup,
                    [&](short) { dbusService.processBusEvents(); });
    addDynamicWatch([&]() { return svc.cfg.inotifyFd(); }, POLLIN,
                    [&](short r) {
                      if (r & POLLIN)
                        svc.cfg.processInotifyEvents();
                    });
    addDynamicWatch([&]() { return svc.todo.inotifyFd(); }, POLLIN,
                    [&](short r) {
                      if (r & POLLIN)
                        svc.todo.processInotifyEvents();
                    });
    addDynamicWatch([&]() { return svc.recording.inotifyFd(); }, POLLIN,
                    [&](short r) {
                      if (r & POLLIN)
                        svc.recording.processInotifyEvents();
                    });
    addDynamicWatch([&]() { return svc.notifications.inotifyFd(); }, POLLIN,
                    [&](short r) {
                      if (r & POLLIN)
                        svc.notifications.processInotifyEvents();
                    });
    addDynamicWatch([&]() { return svc.quickToggles.inotifyFd(); }, POLLIN,
                    [&](short r) {
                      if (r & POLLIN)
                        svc.quickToggles.processInotifyEvents();
                    });
    addDynamicWatch([&]() { return svc.runner.wakeupFd(); }, POLLIN,
                    [&](short r) {
                      if (r & POLLIN)
                        svc.runner.processCompleted();
                    });
    addDynamicWatch([&]() { return svc.packages.wakeupFd(); }, POLLIN,
                    [&](short r) {
                      if (r & POLLIN)
                        svc.packages.processEvents();
                    });

    int ipcHandle = wl.addPollProvider(
        [&](std::vector<pollfd> &fds) { ipc.appendPollFds(fds); },
        [&](const std::vector<pollfd> &fds, size_t start, size_t end) {
          for (size_t i = start; i < end; ++i) {
            if (fds[i].revents & (POLLIN | POLLERR | POLLHUP)) {
              ipc.processEvents();
              break;
            }
          }
        });

    int tickHandle = wl.addTickHook(
        [&](uint64_t now) {
          double nowF = static_cast<double>(now);
          if (!gameMode.active()) // Game Mode: no polling/timers, IPC stays alive
            svc.tickAll(now);
          popups.tick(now);
          osd.tick(now);
          sessionScreen.tick(now);
          mediaControls.tick(now);
          sidebarLeft.tick(nowF);
          sidebarRight.tick(nowF);
          for (auto &b : bars) {
            if (!gameMode.active() || b->isSlideAnimating())
              b->tick(nowF);
          }
          syncAllWatches();
        },
        [&](uint64_t now) -> uint64_t {
          uint64_t nextMs = gameMode.active()
                                ? std::numeric_limits<uint64_t>::max()
                                : svc.nextWakeupMs(now);
          nextMs = std::min(nextMs, popups.nextWakeupMs(now));
          nextMs = std::min(nextMs, osd.nextWakeupMs(now));
          nextMs = std::min(nextMs, sessionScreen.nextWakeupMs(now));
          nextMs = std::min(nextMs, mediaControls.nextWakeupMs(now));
          nextMs = std::min(nextMs, sidebarLeft.nextWakeupMs(now));
          nextMs = std::min(nextMs, sidebarRight.nextWakeupMs(now));
          for (auto &b : bars) {
            if (!gameMode.active() || b->isSlideAnimating())
              nextMs = std::min(nextMs, b->nextWakeupMs(now));
          }
          return nextMs;
        });

    syncAllWatches();
    rebuildBars();

    exitCode = wl.run();

    wl.removeTickHook(tickHandle);
    wl.removePollProvider(ipcHandle);
    for (auto &w : watches)
      w.stop();
    osd.hide();
    sessionScreen.close();
    mediaControls.close();
    sidebarLeft.close();
    sidebarRight.close();
    bars.clear();
    popups.hideImmediate();
    dbusService.shutdown();
    gameMode.shutdown(); // restore Hyprland options
    ipc.stop();
    svc.icons.clearCaches();
    lbar::ui::clearPrimitiveCaches();
  }

  ltk::Painter::clearCaches();
  wl.shutdown();
  return exitCode;
}
