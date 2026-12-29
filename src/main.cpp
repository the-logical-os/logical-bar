#include "bar/BarPopups.hpp"
#include "bar/BarState.hpp"
#include "bar/BarWindow.hpp"
#include "bar/BarWindowRender.hpp"
#include <logical-core/Clipboard.hpp>
#include <logical-core/IpcServer.hpp>
#include <logical-ui/LogicalUI.hpp>
#include "media/MediaControls.hpp"
#include "services/GameModeService.hpp"
#include "osd/OnScreenDisplay.hpp"
#include "session/SessionScreen.hpp"
#include "sidebar_left/SidebarLeft.hpp"
#include "sidebar_right/SidebarRight.hpp"
#include "ui/BarPrimitives.hpp"
#include "wayland/WaylandApp.hpp"

#include <algorithm>
#include <csignal>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <poll.h>
#include <vector>

namespace {
volatile sig_atomic_t gRunning = 1;
void handleSignal(int) { gRunning = 0; }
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

  struct sigaction sa {};
  sa.sa_handler = handleSignal;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0; // Interrupt poll() cleanly without SA_RESTART
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  std::signal(SIGPIPE, SIG_IGN);

  lui::TextFieldController::setDefaultClipboard(
      [](const std::string &s) { lcore::setClipboardText(s); },
      []() { return lcore::getClipboardText(); });

  lbar::WaylandApp wl;
  if (!wl.init()) {
    std::cerr << "logical-bar: failed to connect to Wayland compositor\n";
    return 1;
  }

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
    lui::setSnapAnimations(a); // all transitions snap while active
    svc.quickToggles.setGameMode(a);
    ipc.broadcast(gmLine());
    if (!a)
      svc.onAnyChanged(); // single clean redraw with fresh state
  };
  svc.quickToggles.onToggleGameMode = [&]() {
    gameMode.setManual(!gameMode.active());
  };
  gameMode.init(&svc.hyprland);
  std::vector<std::unique_ptr<lbar::bar::BarWindow>> bars;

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
    lbar::OutputInfo *primaryOut = nullptr;
    for (const auto &out : wl.outputs()) {
      if (outputAllowed(out->name)) {
        if (!primaryOut)
          primaryOut = out.get();
        auto bw = std::make_unique<lbar::bar::BarWindow>(wl, svc, popups,
                                                         out.get());
        bw->onToggleSidebarLeft = [&]() {
          sidebarLeft.toggle();
        };
        bw->onToggleSidebarRight = [&]() {
          sidebarRight.toggle();
        };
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
    svc.mpris.setFilterDuplicates(svc.cfg.config().mediaFilterDuplicatePlayers);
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
    redrawBars();
    osd.requestRedraw();
    mediaControls.requestRedraw();
    sidebarLeft.requestRedraw();
    sidebarRight.requestRedraw();
    sessionScreen.requestRedraw();
  };
  wl.onOutputAdded = [&](lbar::OutputInfo *) { rebuildBars(); };
  wl.onOutputRemoved = [&](const std::string &) { rebuildBars(); };
  wl.onModifiersChanged = [&](uint32_t mods) {
    svc.state.superDown = (mods & lbar::kModSuper) != 0;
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
      gRunning = 0;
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

  rebuildBars();

  std::vector<pollfd> fds;
  fds.reserve(16);
  while (gRunning) {
    double nowF = lbar::steadyNowMsF();
    uint64_t now = static_cast<uint64_t>(nowF);
    wl.tick(now);
    if (!gameMode.active()) // Game Mode: no polling/timers, IPC stays alive
      svc.tickAll(now);
    popups.tick(now);
    osd.tick(now);
    sessionScreen.tick(now);
    mediaControls.tick(now);
    sidebarLeft.tick(nowF);
    sidebarRight.tick(nowF);
    for (auto &b : bars)
      b->tick(nowF);

    if (!gRunning)
      break;

    wl.flushDirtySurfaces();

    wl.prepareDispatch();
    uint64_t nextMs = std::min(wl.nextWakeupMs(now),
                               gameMode.active()
                                   ? std::numeric_limits<uint64_t>::max()
                                   : svc.nextWakeupMs(now));
    nextMs = std::min(nextMs, popups.nextWakeupMs(now));
    nextMs = std::min(nextMs, osd.nextWakeupMs(now));
    nextMs = std::min(nextMs, sessionScreen.nextWakeupMs(now));
    nextMs = std::min(nextMs, mediaControls.nextWakeupMs(now));
    nextMs = std::min(nextMs, sidebarLeft.nextWakeupMs(now));
    nextMs = std::min(nextMs, sidebarRight.nextWakeupMs(now));
    for (auto &b : bars)
      nextMs = std::min(nextMs, b->nextWakeupMs(now));
    if (wl.hasReadyDirtySurface())
      nextMs = 0;
    int timeoutMs = (nextMs == std::numeric_limits<uint64_t>::max())
                        ? -1
                        : static_cast<int>(std::min<uint64_t>(nextMs, 60000));

    fds.clear();
    int wlFd = wl.displayFd();
    int cfgFd = svc.cfg.inotifyFd();
    int hyprFd = svc.hyprland.eventFd();
    int todoFd = svc.todo.inotifyFd();
    int recFd = svc.recording.inotifyFd();
    int notifFd = svc.notifications.inotifyFd();
    int notifBusFd = svc.notifications.busFd();
    int runnerFd = svc.runner.wakeupFd();
    int pkgFd = svc.packages.wakeupFd();
    int trayFd = svc.tray.busFd();
    int mprisFd = svc.mpris.busFd();
    int specFd = gameMode.active() ? -1 : svc.spectrum.fd();
    int gmFd = gameMode.busFd();
    int qtFd = svc.quickToggles.inotifyFd();

    auto addFd = [&](int fd) {
      if (fd >= 0)
        fds.push_back({fd, POLLIN, 0});
    };
    addFd(wlFd);
    size_t ipcPollStart = fds.size();
    ipc.appendPollFds(fds);
    size_t ipcPollEnd = fds.size();
    addFd(cfgFd);
    addFd(hyprFd);
    addFd(todoFd);
    addFd(recFd);
    addFd(notifFd);
    addFd(notifBusFd);
    addFd(runnerFd);
    addFd(pkgFd);
    addFd(trayFd);
    addFd(mprisFd);
    addFd(specFd);
    addFd(qtFd);
    addFd(gmFd);

    int ret = poll(fds.data(), fds.size(), timeoutMs);
    if (ret < 0) {
      wl_display_cancel_read(wl.display());
      continue;
    }
    bool wlReady = false;
    bool ipcReady = false;
    for (size_t i = 0; i < fds.size(); ++i) {
      const auto &p = fds[i];
      if (i >= ipcPollStart && i < ipcPollEnd) {
        if (p.revents & (POLLIN | POLLERR | POLLHUP))
          ipcReady = true;
        continue;
      }
      if (p.fd == wlFd) {
        if (p.revents & POLLIN)
          wlReady = true;
        if (p.revents & (POLLERR | POLLHUP))
          gRunning = 0;
      } else if (p.revents & (POLLIN | POLLERR | POLLHUP)) {
        if (p.fd == trayFd)
          svc.tray.processBusEvents();
        else if (p.fd == mprisFd)
          svc.mpris.processBusEvents();
        else if (p.fd == notifBusFd)
          svc.notifications.processBusEvents();
        else if (p.fd == specFd)
          svc.spectrum.processEvents();
        else if (p.fd == hyprFd)
          svc.hyprland.processEvents();
        else if (p.fd == gmFd)
          gameMode.processBusEvents();
        else if (p.revents & POLLIN) {
          if (p.fd == cfgFd)
            svc.cfg.processInotifyEvents();
          else if (p.fd == todoFd)
            svc.todo.processInotifyEvents();
          else if (p.fd == recFd)
            svc.recording.processInotifyEvents();
          else if (p.fd == notifFd)
            svc.notifications.processInotifyEvents();
          else if (p.fd == qtFd)
            svc.quickToggles.processInotifyEvents();
          else if (p.fd == runnerFd)
            svc.runner.processCompleted();
          else if (p.fd == pkgFd)
            svc.packages.processEvents();
        }
      }
    }
    if (ipcReady)
      ipc.processEvents();
    if (wlReady)
      wl.dispatchEvents();
    else
      wl_display_cancel_read(wl.display());
    wl.flush();
  }

  osd.hide();
  sessionScreen.close();
  mediaControls.close();
  sidebarLeft.close();
  sidebarRight.close();
  bars.clear();
  popups.hideImmediate();
  gameMode.shutdown(); // restore Hyprland options
  ipc.stop();
  svc.icons.clearCaches();
  lbar::ui::clearPrimitiveCaches();
  wl.shutdown();
  return 0;
}
