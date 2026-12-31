#include <fstream>
#include "bar/BarPopups.hpp"
#include "bar/BarState.hpp"
#include "bar/BarWindow.hpp"
#include "bar/BarWindowRender.hpp"
#include "core/Types.hpp"
#include "media/MediaControls.hpp"
#include "osd/OnScreenDisplay.hpp"
#include "session/SessionScreen.hpp"
#include <logical-core/ProcessRunner.hpp>
#include "sidebar_left/SidebarLeftRender.hpp"
#include "sidebar_right/SidebarRight.hpp"
#include "sidebar_right/SidebarRightRender.hpp"
#include "ui/BarPrimitives.hpp"
#include <logical-toolkit/Toolkit.hpp>

#include <logical-pkg/LogicalPkg.hpp>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#define CHECK(expr)                                                            \
  do {                                                                         \
    if (!(expr)) {                                                             \
      std::cerr << "FAIL at line " << __LINE__ << ": " #expr "\n";             \
      std::exit(1);                                                            \
    }                                                                          \
  } while (0)

namespace fs = std::filesystem;

namespace {

#ifndef LOGICAL_BAR_SNAPSHOT_DIR
#define LOGICAL_BAR_SNAPSHOT_DIR "build/snapshots"
#endif

const std::string kSnapDir = LOGICAL_BAR_SNAPSHOT_DIR;

void applyUserColorsToAppearance(lbar::AppearancePalette &ap, bool dark) {
  ap.applyBaselineScheme(dark);
  if (dark) {
    // Exact colors from ~/.local/state/quickshell/user/generated/colors.json
    ap.m3.m3background = lbar::Color::fromHex("#121318");
    ap.m3.m3onBackground = lbar::Color::fromHex("#e3e1e9");
    ap.m3.m3surface = lbar::Color::fromHex("#121318");
    ap.m3.m3surfaceBright = lbar::Color::fromHex("#38393f");
    ap.m3.m3surfaceContainerLowest = lbar::Color::fromHex("#0d0e13");
    ap.m3.m3surfaceContainerLow = lbar::Color::fromHex("#1b1b21");
    ap.m3.m3surfaceContainer = lbar::Color::fromHex("#1f1f25");
    ap.m3.m3surfaceContainerHigh = lbar::Color::fromHex("#292a2f");
    ap.m3.m3surfaceContainerHighest = lbar::Color::fromHex("#34343a");
    ap.m3.m3onSurface = lbar::Color::fromHex("#e3e1e9");
    ap.m3.m3onSurfaceVariant = lbar::Color::fromHex("#c6c5d0");
    ap.m3.m3inverseSurface = lbar::Color::fromHex("#e3e1e9");
    ap.m3.m3inverseOnSurface = lbar::Color::fromHex("#303036");
    ap.m3.m3outline = lbar::Color::fromHex("#90909a");
    ap.m3.m3outlineVariant = lbar::Color::fromHex("#45464f");
    ap.m3.m3primary = lbar::Color::fromHex("#b9c3ff");
    ap.m3.m3onPrimary = lbar::Color::fromHex("#212c61");
    ap.m3.m3primaryContainer = lbar::Color::fromHex("#384379");
    ap.m3.m3onPrimaryContainer = lbar::Color::fromHex("#dde1ff");
    ap.m3.m3secondary = lbar::Color::fromHex("#c3c5dd");
    ap.m3.m3onSecondary = lbar::Color::fromHex("#2c2f42");
    ap.m3.m3secondaryContainer = lbar::Color::fromHex("#424659");
    ap.m3.m3onSecondaryContainer = lbar::Color::fromHex("#dfe1f9");
    ap.m3.m3tertiary = lbar::Color::fromHex("#e5bad8");
    ap.m3.m3onTertiary = lbar::Color::fromHex("#44263e");
    ap.m3.m3tertiaryContainer = lbar::Color::fromHex("#5c3c55");
    ap.m3.m3onTertiaryContainer = lbar::Color::fromHex("#ffd7f3");
    ap.m3.m3error = lbar::Color::fromHex("#ffb4ab");
    ap.m3.m3onError = lbar::Color::fromHex("#690005");
    ap.m3.m3errorContainer = lbar::Color::fromHex("#93000a");
    ap.m3.m3onErrorContainer = lbar::Color::fromHex("#ffdad6");
  }
}

void setupRefBarFixture(lbar::BarServices &svc, bool dark = true) {
  auto &cfg = svc.cfg.mutableConfig();
  cfg = lbar::BarConfig{};
  cfg.topLeftIcon = "spark";
  cfg.verbose = true;
  cfg.showBackground = true;
  cfg.cornerStyle = 0;
  cfg.borderless = false;
  cfg.bottom = false;
  cfg.showScreenSnip = false;
  cfg.showColorPicker = false;
  cfg.showKeyboardToggle = true;
  cfg.showMicToggle = true;
  cfg.showDarkModeToggle = true;
  cfg.showPerformanceProfileToggle = false;
  cfg.weatherEnable = true;
  cfg.weatherCity = "syzran";
  cfg.notificationsShowUnreadCount = true;
  cfg.wsShown = 10;
  cfg.wsShowAppIcons = true;
  cfg.wsMonochromeIcons = true;
  cfg.wsAlwaysShowNumbers = false;
  cfg.trayMonochromeIcons = true;
  cfg.trayInvertPinnedItems = true;
  cfg.trayPinnedItems = {"Fcitx"};
  cfg.dateFormat = "ddd, dd/MM";
  cfg.timeFormat = "hh:mm";

  applyUserColorsToAppearance(svc.cfg.mutableAppearance(), dark);
  svc.cfg.recomputeAppearance();

  svc.icons.init();
  svc.desktop.init();

  // Fixed clock: Sun, 20 Dec 2026 01:02
  svc.state.useFixedTime = true;
  svc.state.fixedTime = {};
  svc.state.fixedTime.tm_year = 126;
  svc.state.fixedTime.tm_mon = 11;
  svc.state.fixedTime.tm_mday = 20;
  svc.state.fixedTime.tm_wday = 0; // Sun
  svc.state.fixedTime.tm_hour = 1;
  svc.state.fixedTime.tm_min = 2;

  lbar::ResourceUsageData res;
  res.memoryTotalKB = 32.0 * 1024 * 1024;
  res.memoryUsedKB = res.memoryTotalKB * 0.65;
  res.memoryFreeKB = res.memoryTotalKB - res.memoryUsedKB;
  res.memoryUsedPct = 0.65;
  res.swapTotalKB = 8.0 * 1024 * 1024;
  res.swapUsedKB = res.swapTotalKB * 0.61;
  res.swapFreeKB = res.swapTotalKB - res.swapUsedKB;
  res.swapUsedPct = 0.61;
  res.cpuUsage = 0.05;
  res.uptimeFormatted = "4h, 22m";
  svc.resources.setSnapshotData(res);

  lbar::MprisState mp;
  mp.hasPlayer = true;
  mp.isPlaying = true;
  mp.trackTitle = "Тамара Игоревна и другие | Серия 1 | Уральские пельмени";
  mp.positionSec = 105.0;
  mp.lengthSec = 300.0;
  svc.mpris.setSnapshotState(mp);

  lbar::AudioState au;
  au.ready = true;
  au.sinkVolume = 0.65;
  au.sinkMuted = false;
  au.sourceVolume = 0.8;
  au.sourceMuted = true;
  svc.audio.setSnapshotState(au);

  lbar::NetworkState net;
  net.wifi = true;
  net.wifiEnabled = true;
  net.wifiStatus = "connected";
  net.networkName = "HomeWiFi";
  net.networkStrength = 80;
  svc.network.setSnapshotState(net);

  lbar::BluetoothState bt;
  bt.available = true;
  bt.enabled = true;
  bt.connected = true;
  bt.firstActiveDeviceName = "WH-1000XM5";
  svc.bluetooth.setSnapshotState(bt);

  lbar::WeatherData wd;
  wd.temp = "-4°C";
  wd.tempFeelsLike = "-9°C";
  wd.city = "Syzran";
  wd.wCode = "227";
  wd.uv = "0";
  wd.humidity = "84%";
  wd.windDir = "SW";
  wd.wind = "14 km/h";
  wd.precip = "0.6 mm";
  wd.visib = "6 km";
  wd.press = "1014 hPa";
  wd.sunrise = "08:25";
  wd.sunset = "16:12";
  wd.lastRefresh = "01:00 • 20/12/2026";
  wd.valid = true;
  svc.weather.setSnapshotData(wd);

  svc.battery.setSnapshotState({}); // desktop by default

  std::vector<lbar::HyprMonitorInfo> mons = {
      {0, "DP-1", 2, "", 0, 0, 3440, 1440, 1.0}};
  std::vector<lbar::HyprWorkspaceInfo> wss = {
      {1, "1", "DP-1", 0, 1, false},
      {2, "2", "DP-1", 0, 2, false},
      {3, "3", "DP-1", 0, 5, false},
      {4, "4", "DP-1", 0, 1, false},
  };
  std::vector<lbar::HyprClientInfo> cls = {
      {"0x1", "v2rayN", "v2rayN", "v2rayN", 1, 0, 800, 600, 0},
      {"0x2", "google-chrome", "google-chrome",
       "Тамара Игоревна и другие | Серия 1 | Уральские пельмени - YouTube - "
       "Google Chrome",
       2, 0, 1600, 1000, 0},
      {"0x3", "kitty", "kitty", "bash", 3, 0, 1200, 800, 0},
      {"0x4", "dev.zed.Zed", "dev.zed.Zed", "logical-bar", 4, 0, 1400, 900, 0},
  };
  lbar::HyprActiveWindow aw{"0x2", "google-chrome",
                            "Тамара Игоревна и другие | Серия 1 | Уральские "
                            "пельмени - YouTube - Google Chrome",
                            true};
  lbar::HyprXkbState xkb{{"us", "ru"}, "Russian", "ru"};
  svc.hyprland.setSnapshotState(mons, wss, cls, aw, xkb);

  std::vector<lbar::TrayItemInfo> tr;
  lbar::TrayItemInfo t1;
  t1.id = "chrome";
  t1.title = "Chrome";
  t1.iconName = "google-chrome";
  t1.hasMenu = true;
  tr.push_back(t1);
  lbar::TrayItemInfo t2;
  t2.id = "telegram";
  t2.title = "Telegram";
  t2.iconName = "org.telegram.desktop-symbolic";
  t2.hasMenu = true;
  tr.push_back(t2);
  lbar::TrayItemInfo t3;
  t3.id = "v2ray";
  t3.title = "v2rayN";
  t3.useSymbolFallback = true;
  t3.fallbackSymbol = "vpn_key";
  t3.hasMenu = true;
  tr.push_back(t3);
  svc.tray.setSnapshotItems(std::move(tr));

  svc.todo.setSnapshotItems({
      {"Finish logical-bar top panel", false},
      {"Inspect screenshot tests", false},
      {"Write API_TODO.md", false},
      {"Check light theme contrast", true},
  });
}

struct OffscreenCanvas {
  int w = 0;
  int h = 0;
  std::vector<uint8_t> pixels;
  ltk::Painter painter;

  OffscreenCanvas(int width, int height, double scale = 1.0)
      : w(std::max(1, width)), h(std::max(1, height)),
        pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0u),
        painter(ltk::Painter::createForArgb32Buffer(pixels.data(), w, h, w * 4,
                                                    scale)) {}
};

void saveSurface(const OffscreenCanvas &surf, const std::string &name) {
  std::error_code ec;
  fs::create_directories(kSnapDir, ec);
  std::string path = kSnapDir + "/" + name;
  CHECK(surf.painter.savePng(path));
}

uint32_t samplePx(const OffscreenCanvas &surf, int x, int y) {
  CHECK(x >= 0 && x < surf.w && y >= 0 && y < surf.h);
  uint32_t px = 0;
  std::memcpy(&px,
              surf.pixels.data() +
                  (static_cast<size_t>(y) * surf.w + x) * 4u,
              sizeof(px));
  return px;
}

void assertMatchesColor(uint32_t px, const lbar::Color &c, int tol = 4) {
  int a = (px >> 24) & 0xFF;
  int r = (px >> 16) & 0xFF;
  int g = (px >> 8) & 0xFF;
  int b = px & 0xFF;
  int er = static_cast<int>(std::round(c.r * c.a * 255.0));
  int eg = static_cast<int>(std::round(c.g * c.a * 255.0));
  int eb = static_cast<int>(std::round(c.b * c.a * 255.0));
  int ea = static_cast<int>(std::round(c.a * 255.0));
  CHECK(std::abs(a - ea) <= tol && std::abs(r - er) <= tol &&
        std::abs(g - eg) <= tol && std::abs(b - eb) <= tol);
}

size_t countOpaquePixels(const OffscreenCanvas &surf) {
  size_t cnt = 0;
  const size_t total =
      static_cast<size_t>(surf.w) * static_cast<size_t>(surf.h);
  for (size_t i = 0; i < total; ++i) {
    uint32_t px = 0;
    std::memcpy(&px, surf.pixels.data() + i * 4u, sizeof(px));
    if ((px >> 24) > 10)
      ++cnt;
  }
  return cnt;
}

void testCoreHelpers() {
  CHECK(lbar::cleanMusicTitle("[MV] Hello World") == "Hello World");
  CHECK(lbar::cleanMusicTitle("(Official) Song") == "Song");
  CHECK(lbar::formatDurationMmSs(84) == "01:24");
  CHECK(lbar::formatDurationMmSs(3665) == "1:01:05");
  CHECK(lbar::formatUptime(3661) == "1h, 1m");
  CHECK(lbar::abbreviateLayoutCode("ru") == "ru");
  CHECK(lbar::abbreviateLayoutCode("us-intl:ru") == "us\nru");

  std::tm tm{};
  tm.tm_year = 126;
  tm.tm_mon = 11;
  tm.tm_mday = 20;
  tm.tm_wday = 0;
  tm.tm_hour = 1;
  tm.tm_min = 2;
  CHECK(lbar::formatTimeFromQtPattern(tm, "hh:mm") == "01:02");
  CHECK(lbar::formatTimeFromQtPattern(tm, "ddd, dd/MM") == "Sun, 20/12");
  CHECK(lbar::formatTimeFromQtPattern(tm, "dddd, MMMM dd, yyyy") ==
        "Sunday, December 20, 2026");
  CHECK(lbar::weatherIconForCode("227") == "cloudy_snowing");
  CHECK(lbar::weatherIconForCode("113") == "clear_day");
  lbar::AppearanceSizes sz;
  CHECK(sz.barVisualEdge(0) == 40.0);
  CHECK(sz.barVisualEdge(1) == 45.0);
  // Bar-relative 8px panel margin math (Hug=40->48, Float=45->53,
  // Closed=0->8/10)
  CHECK(sz.panelGapFromBar == 8.0);
  CHECK(sz.panelMarginFromBar(true, 0, 8.0) == 40);
  CHECK(sz.panelMarginFromBar(true, 0, 10.0) == 38);
  CHECK(sz.panelMarginFromBar(true, 1, 8.0) == 45);
  CHECK(sz.panelMarginFromBar(true, 1, 10.0) == 43);
  CHECK(sz.panelMarginFromBar(false, 0, 8.0) == 0);
  CHECK(sz.panelMarginFromBar(false, 0, 10.0) == 0);
  CHECK(sz.barActiveExclusiveZone(true, 0, false, false, false) == 40);
  CHECK(sz.barActiveExclusiveZone(true, 1, false, false, false) == 45);
  CHECK(sz.barActiveExclusiveZone(false, 0, false, false, false) == 0);
  CHECK(sz.barActiveExclusiveZone(true, 0, true, false, false) == 0);

  // Material 3 Expressive spring physics: spatial overshoots, effects never
  // overshoot
  auto checkSpring = [](lbar::SpringSpec spec, bool expectOvershoot) {
    lbar::SpringValue sp(0.0);
    sp.animateTo(1.0, spec, 0);
    double maxVal = 0.0;
    for (uint64_t t = 16; t <= 1200; t += 16) {
      sp.update(t);
      maxVal = std::max(maxVal, sp.value());
    }
    CHECK(std::abs(sp.value() - 1.0) < 0.01);
    if (expectOvershoot)
      CHECK(maxVal > 1.005);
    else
      CHECK(maxVal <= 1.0001);
  };
  checkSpring(lbar::motion::spatialFast(), true);
  checkSpring(lbar::motion::spatialDefault(), true);
  checkSpring(lbar::motion::effectsFast(), false);
  checkSpring(lbar::motion::effectsDefault(), false);

  // motion::driveSpring returns true on every frame until settled
  {
    lbar::SpringValue sp(0.0);
    double maxVal = 0.0;
    bool sawTrue = false;
    bool settled = false;
    for (uint64_t t = 0; t <= 1200; t += 16) {
      bool dirty =
          lbar::motion::driveSpring(sp, 1.0, lbar::motion::spatialDefault(), t);
      maxVal = std::max(maxVal, sp.value());
      if (dirty)
        sawTrue = true;
      else if (t > 0) {
        settled = true;
        break;
      }
    }
    CHECK(sawTrue && settled);
    CHECK(std::abs(sp.value() - 1.0) < 0.01);
    CHECK(maxVal > 1.005);
  }

  // QuickTileManifest 3-tier merge, array/object forms, override &
  // enabled:false masking
  {
    std::string base = "/tmp/lbar_test_manifests";
    std::error_code ec;
    fs::remove_all(base, ec);
    std::string vendorDir = base + "/vendor";
    std::string etcDir = base + "/etc";
    std::string userDir = base + "/user";
    fs::create_directories(vendorDir, ec);
    fs::create_directories(etcDir, ec);
    fs::create_directories(userDir, ec);
    auto writeText = [](const std::string &path, const std::string &body) {
      FILE *fp = std::fopen(path.c_str(), "w");
      CHECK(fp != nullptr);
      std::fwrite(body.data(), 1, body.size(), fp);
      std::fclose(fp);
    };
    writeText(
        vendorDir + "/kitty.json",
        R"({"name":"Kitty Vendor","icon":"terminal","kind":"action","command":"kitty"})");
    writeText(
        etcDir + "/01-overrides.json",
        R"({"tiles":[{"id":"kitty","name":"Terminal Sys","showInClassic":true},{"id":"vpn","name":"Corp VPN","icon":"vpn_lock","kind":"toggle","defaultSize":2,"command":"nmcli con up corp"}]})");
    writeText(
        userDir + "/mask.json",
        R"([{"id":"gameMode","enabled":false},{"id":"vpn","name":"My VPN","statusOn":"Up","statusOff":"Down"}])");

    lbar::BarServices svc;
    svc.quickToggles.loadManifestsFromDirs({vendorDir, etcDir, userDir});
    const auto &avail = svc.quickToggles.availableTypes();
    const auto &classic = svc.quickToggles.classicTypes();
    CHECK(std::find(avail.begin(), avail.end(), "kitty") != avail.end());
    CHECK(std::find(avail.begin(), avail.end(), "vpn") != avail.end());
    CHECK(std::find(avail.begin(), avail.end(), "gameMode") == avail.end());
    CHECK(std::find(classic.begin(), classic.end(), "kitty") != classic.end());
    CHECK(svc.quickToggles.defaultSizeFor("vpn") == 2);
    auto km = svc.quickToggles.modelFor("kitty", svc);
    CHECK(km.name == "Terminal Sys" && km.icon == "terminal");
    auto vm = svc.quickToggles.modelFor("vpn", svc);
    CHECK(vm.name == "My VPN" && vm.hasStatusText && vm.statusText == "Down");
    fs::remove_all(base, ec);
  }

  // SysTrayService::disambiguateItemIds separates Chrome & Yandex Browser
  // sharing chrome_status_icon_1
  {
    std::vector<lbar::TrayItemInfo> dup;
    lbar::TrayItemInfo ch;
    ch.service = ":1.10/StatusNotifierItem";
    ch.id = "chrome_status_icon_1";
    ch.title = "Google Chrome";
    ch.iconName = "google-chrome";
    dup.push_back(ch);

    lbar::TrayItemInfo ya;
    ya.service = ":1.11/StatusNotifierItem";
    ya.id = "chrome_status_icon_1";
    ya.title = "Yandex Browser";
    ya.iconName = "yandex-browser";
    dup.push_back(ya);

    lbar::TrayItemInfo tg;
    tg.service = ":1.12/StatusNotifierItem";
    tg.id = "telegram";
    tg.title = "Telegram";
    dup.push_back(tg);

    lbar::SysTrayService::disambiguateItemIds(
        dup, {"chrome", "yandex_browser", "telegram"});
    CHECK(dup[0].id == "chrome_status_icon_1:chrome");
    CHECK(dup[1].id == "chrome_status_icon_1:yandex_browser");
    CHECK(dup[0].id != dup[1].id);
    CHECK(dup[2].id == "telegram");

    lbar::ProcessRunner runner;
    lbar::SysTrayService tray(runner);
    std::string chId = dup[0].id;
    std::string yaId = dup[1].id;
    std::string tgId = dup[2].id;
    tray.setSnapshotItems(std::move(dup));

    // Verify independent ordering: Chrome, Telegram, Yandex
    auto ordered = tray.pinnedItems({}, true, true, {chId, tgId, yaId});
    CHECK(ordered.size() == 3);
    CHECK(ordered[0]->id == chId);
    CHECK(ordered[1]->id == tgId);
    CHECK(ordered[2]->id == yaId);

    // Verify independent pinning (invert=true hides only Yandex)
    auto filtered = tray.pinnedItems({yaId}, true, true, {chId, tgId, yaId});
    CHECK(filtered.size() == 2);
    CHECK(filtered[0]->id == chId && filtered[1]->id == tgId);
    auto ov = tray.unpinnedItems({yaId}, true, true, {chId, tgId, yaId});
    CHECK(ov.size() == 1 && ov[0]->id == yaId);
  }
  {
    std::string largePayload(110000, 'X');
    largePayload += "\nEND";
    int code = -1;
    std::string echoed =
        lbar::ProcessRunner::runSyncWithStdin({"cat"}, largePayload, &code);
    CHECK(code == 0);
    CHECK(echoed == largePayload);
  }
  {
    ltk::TextFieldState tf;
    tf.setText("hello\nworld", true);
    tf.handleKey(XKB_KEY_Home, 0, "", true, 10);
    CHECK(tf.cursor() == 6);
    tf.handleKey(XKB_KEY_End, 0, "", true, 20);
    CHECK(tf.cursor() == 11);
    tf.handleKey(XKB_KEY_Left, 0, "", true, 30);
    tf.handleKey(XKB_KEY_Left, 0, "", true, 31);
    tf.handleKey(XKB_KEY_Left, 0, "", true, 32);
    tf.handleKey(XKB_KEY_Left, 0, "", true, 33);
    tf.handleKey(XKB_KEY_Left, 0, "", true, 34);
    tf.handleKey(XKB_KEY_Left, 0, "", true, 35); // index 5 ('\n')
    tf.handleKey(XKB_KEY_Home, 0, "", true, 40);
    CHECK(tf.cursor() == 0);
    tf.handleKey(XKB_KEY_End, 0, "", true, 50);
    CHECK(tf.cursor() == 5);
  }
  std::cout << "[PASS] testCoreHelpers\n";
}

lbar::bar::BarLayoutMetrics
renderBarSnap(lbar::BarServices &svc, int w, int h,
              const lbar::bar::BarAnimSnapshot &anim,
              const std::string &filename) {
  OffscreenCanvas surf(w, h);
  lbar::bar::BarLayoutMetrics layout;
  lbar::bar::renderBar(surf.painter, svc, "DP-1", w, h, anim, &layout);
  CHECK(countOpaquePixels(surf) > static_cast<size_t>(w * 30));
  saveSurface(surf, filename);
  return layout;
}

void testBarSnapshotsAndRefCompare() {
  // 1. Exact live ref_bar.png replica (3440x63)
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = 1.0;
    anim.wsIdx2 = 1.0;
    OffscreenCanvas surf(3440, 63);
    lbar::bar::BarLayoutMetrics layout;
    lbar::bar::renderBar(surf.painter, svc, "DP-1", 3440, 63, anim, &layout);

    // Check top bar color and concave corner geometry
    assertMatchesColor(samplePx(surf, 10, 10),
                       svc.cfg.appearance().colors.colLayer0);
    // Top-left concave wedge corner pixel (0, 40) is opaque bar bg
    CHECK(((samplePx(surf, 0, 40) >> 24) & 0xFF) == 255);
    // Center below concave arc (100, 55) is completely transparent
    CHECK(((samplePx(surf, 100, 55) >> 24) & 0xFF) == 0);
    // Middle section is centered horizontally
    CHECK(std::abs((layout.middleRect.x + layout.middleRect.w * 0.5) - 1720.0) <
          1.5);

    // Sidebar click zones must stay strictly outside all non-sidebar widgets
    CHECK(layout.leftAreaRect.x == 0.0);
    CHECK(layout.leftAreaRect.x + layout.leftAreaRect.w <=
          layout.activeWindowRect.x + 0.5);
    CHECK(layout.rightAreaRect.x + layout.rightAreaRect.w == 3440.0);
    CHECK(layout.rightAreaRect.x >=
          layout.trayBoundsRect.x + layout.trayBoundsRect.w - 0.5);
    CHECK(layout.rightSidebarBtnRect.w < 300.0);
    CHECK(layout.rightSidebarBtnRect.x > 3100.0);
    CHECK(lbar::bar::hitTestBar(layout, 4.0, 20.0).kind ==
          lbar::bar::BarHitKind::LeftArea);
    CHECK(lbar::bar::hitTestBar(layout, layout.activeWindowRect.x + 20.0, 20.0)
              .kind == lbar::bar::BarHitKind::ActiveWindow);
    CHECK(lbar::bar::hitTestBar(layout, layout.clockRect.x + 20.0, 20.0).kind ==
          lbar::bar::BarHitKind::Clock);
    CHECK(
        lbar::bar::hitTestBar(layout, layout.rightSidebarBtnRect.x + 10.0, 20.0)
            .kind == lbar::bar::BarHitKind::RightSidebarBtn);
    CHECK(lbar::bar::hitTestBar(layout,
                                layout.rightSidebarBtnRect.x +
                                    layout.rightSidebarBtnRect.w + 2.0,
                                20.0)
              .kind == lbar::bar::BarHitKind::RightArea);
    CHECK(layout.showWeather);
    CHECK(lbar::bar::hitTestBar(layout, layout.weatherGroupRect.x + 10.0, 20.0)
              .kind == lbar::bar::BarHitKind::Weather);
    CHECK(layout.showTray && layout.pinnedTray.size() == 3);
    CHECK(layout.trayBoundsRect.w > 0.0);
    // Inter-icon gap inside tray returns TrayArea, not RightArea
    CHECK(lbar::bar::hitTestBar(
              layout,
              layout.trayItemRects[0].x + layout.trayItemRects[0].w + 4.0, 20.0)
              .kind == lbar::bar::BarHitKind::TrayArea);
    // Empty interior gap between weather and tray acts as RightArea
    double emptyMidX =
        0.5 * (layout.weatherGroupRect.x + layout.weatherGroupRect.w +
               layout.trayBoundsRect.x);
    CHECK(lbar::bar::hitTestBar(layout, emptyMidX, 20.0).kind ==
          lbar::bar::BarHitKind::RightArea);
    for (size_t i = 0; i < layout.trayItemRects.size(); ++i) {
      const auto &tr = layout.trayItemRects[i];
      CHECK(tr.w == 20.0 && tr.h == 20.0);
      CHECK(tr.x >= 0.0 && tr.x + tr.w <= 3440.0);
      if (i > 0)
        CHECK(tr.x >=
              layout.trayItemRects[i - 1].x + layout.trayItemRects[i - 1].w);
      auto thit =
          lbar::bar::hitTestBar(layout, tr.x + tr.w * 0.5, tr.y + tr.h * 0.5);
      CHECK(thit.kind == lbar::bar::BarHitKind::TrayItem &&
            thit.index == static_cast<int>(i));
    }

    // Issue 4: layout indicator geometry & visibility inside
    // rightSidebarBtnRect
    CHECK(layout.layoutIndicatorRect.w >= 16.0);
    CHECK(layout.layoutIndicatorRect.h > 15.0);
    CHECK(layout.layoutIndicatorRect.x >= layout.rightSidebarBtnRect.x);
    CHECK(layout.layoutIndicatorRect.x + layout.layoutIndicatorRect.w <=
          layout.rightSidebarBtnRect.x + layout.rightSidebarBtnRect.w);
    CHECK(layout.rightSidebarBtnRect.x + layout.rightSidebarBtnRect.w <=
          3440.0);

    // Ensure zero-sized BarLayoutMetrics never matches (0, 0)
    lbar::bar::BarLayoutMetrics emptyLayout;
    CHECK(lbar::bar::hitTestBar(emptyLayout, 0.0, 0.0).kind ==
          lbar::bar::BarHitKind::None);

    saveSurface(surf, "bar_hug_3440.png");
  }

  // 2. Hug 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    auto l = renderBarSnap(svc, 1920, 63, anim, "bar_hug_1920.png");
    CHECK(l.useShortenedForm == 0);
    CHECK(l.rightAreaRect.x >= l.trayBoundsRect.x + l.trayBoundsRect.w - 0.5);
    CHECK(l.rightAreaRect.x + l.rightAreaRect.w == 1920.0);
    CHECK(l.rightSidebarBtnRect.w < 300.0);
    CHECK(l.rightSidebarBtnRect.x > 1600.0);
    CHECK(l.showTray && l.pinnedTray.size() == 3);
    CHECK(l.layoutIndicatorRect.w >= 16.0);
    double emptyMid1920 = 0.5 * (l.weatherGroupRect.x + l.weatherGroupRect.w +
                                 l.trayBoundsRect.x);
    CHECK(lbar::bar::hitTestBar(l, emptyMid1920, 20.0).kind ==
          lbar::bar::BarHitKind::RightArea);
    // Verify rendered pixels actually contain visible ink in tray & layout
    // rects
    OffscreenCanvas surf1920(1920, 63);
    lbar::bar::renderBar(surf1920.painter, svc, "DP-1", 1920, 63, anim,
                         nullptr);
    auto hasBrightInk = [&](const lbar::Rect &r) {
      int x0 = std::max(0, static_cast<int>(std::floor(r.x)));
      int x1 = std::min(1919, static_cast<int>(std::ceil(r.x + r.w)));
      int y0 = std::max(0, static_cast<int>(std::floor(r.y)));
      int y1 = std::min(62, static_cast<int>(std::ceil(r.y + r.h)));
      for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
          uint32_t px = samplePx(surf1920, x, y);
          int lum = ((px >> 16) & 0xFF) + ((px >> 8) & 0xFF) + (px & 0xFF);
          if (lum > 180)
            return true;
        }
      }
      return false;
    };
    CHECK(hasBrightInk(l.layoutIndicatorRect));
    for (const auto &tr : l.trayItemRects) {
      CHECK(hasBrightInk(tr));
    }
  }

  // 3. Shortened 1200 & Hella-shortened 1000
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    auto l1 = renderBarSnap(svc, 1200, 63, anim, "bar_shortened_1200.png");
    CHECK(l1.useShortenedForm == 1);
    CHECK(!l1.showActiveWindow);
    auto l2 =
        renderBarSnap(svc, 1000, 63, anim, "bar_hella_shortened_1000.png");
    CHECK(l2.useShortenedForm == 2);
    CHECK(!l2.showMedia);
  }

  // 4. Float style 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    svc.cfg.mutableConfig().cornerStyle = 1;
    svc.cfg.recomputeAppearance();
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    renderBarSnap(svc, 1920, 73, anim, "bar_float_1920.png");
  }

  // 5. Borderless 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    svc.cfg.mutableConfig().borderless = true;
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    renderBarSnap(svc, 1920, 63, anim, "bar_borderless_1920.png");
  }

  // 6. Bottom bar 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    svc.cfg.mutableConfig().bottom = true;
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    renderBarSnap(svc, 1920, 63, anim, "bar_bottom_1920.png");
  }

  // 7. Battery + Recording + Unread + Super numbers + Left/Right scroll hints
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::BatteryState bat;
    bat.available = true;
    bat.percentage = 0.72;
    bat.chargeState = 1;
    bat.isCharging = true;
    bat.isPluggedIn = true;
    bat.energyRate = 18.4;
    bat.timeToFull = 2700;
    bat.health = 94.2;
    svc.battery.setSnapshotState(bat);

    lbar::RecordingState rec;
    rec.active = true;
    rec.paused = false;
    rec.deviceAudio = true;
    rec.mic = true;
    rec.formattedDuration = "01:24";
    svc.recording.setSnapshotState(rec);

    svc.notifications.setSnapshotState({}, 3, false);

    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    anim.superNumberFrac = 1.0;
    anim.leftAreaHover = 1.0;
    anim.rightAreaHover = 1.0;
    anim.rightBtnToggled = 1.0;
    renderBarSnap(svc, 1920, 63, anim, "bar_battery_recording_1920.png");
  }

  // 8. Light mode 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, false);
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    renderBarSnap(svc, 1920, 63, anim, "bar_light_1920.png");
  }

  // 9. Special workspace blur mid & full snapshots
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    auto mons = svc.hyprland.monitors();
    if (!mons.empty())
      mons[0].specialWorkspaceName = "magic";
    svc.hyprland.setSnapshotState(
        mons, svc.hyprland.workspaces(), svc.hyprland.clients(),
        svc.hyprland.activeWindow(), svc.hyprland.xkb());
    lbar::bar::BarAnimSnapshot animMid;
    animMid.wsIdx1 = animMid.wsIdx2 = 1.0;
    animMid.specialBlurFrac = 0.5;
    renderBarSnap(svc, 1920, 63, animMid, "bar_special_ws_mid.png");

    lbar::bar::BarAnimSnapshot animFull;
    animFull.wsIdx1 = animFull.wsIdx2 = 1.0;
    animFull.specialBlurFrac = 1.0;
    renderBarSnap(svc, 1920, 63, animFull, "bar_special_ws_full.png");

    // Expressive pill spring mid-entrance and overshoot frames
    lbar::bar::BarAnimSnapshot animSpring;
    animSpring.wsIdx1 = animSpring.wsIdx2 = 1.0;
    animSpring.specialBlurFrac = 0.5;
    animSpring.specialPillFrac = 0.65;
    animSpring.specialPillAlpha = 0.80;
    renderBarSnap(svc, 1920, 63, animSpring, "bar_special_ws_spring.png");

    lbar::bar::BarAnimSnapshot animOver;
    animOver.wsIdx1 = animOver.wsIdx2 = 1.0;
    animOver.specialBlurFrac = 0.95;
    animOver.specialPillFrac = 1.04;
    animOver.specialPillAlpha = 1.0;
    renderBarSnap(svc, 1920, 63, animOver, "bar_special_ws_overshoot.png");

    // Slight negative exit spring overshoot must not trigger unset sentinel
    lbar::bar::BarAnimSnapshot animNeg;
    animNeg.wsIdx1 = animNeg.wsIdx2 = 1.0;
    animNeg.specialBlurFrac = 0.25;
    animNeg.specialPillFrac = -0.02;
    animNeg.specialPillAlpha = 0.25;
    renderBarSnap(svc, 1920, 63, animNeg, "bar_special_ws_exit.png");
  }

  // 10. Reorderable bar widgets layout test
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::BatteryState bat;
    bat.available = true;
    bat.percentage = 0.82;
    svc.battery.setSnapshotState(bat);

    auto &lay = svc.cfg.mutableConfig().barLayout;
    lay.centerLeft = {"media", "resources"};
    lay.centerRight = {"battery", "clock", "utilButtons"};
    lay.right = {"spacer", "tray", "weather", "recording", "sidebarRight"};

    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    auto l = renderBarSnap(svc, 1920, 63, anim, "bar_reordered_1920.png");
    CHECK(l.mediaRect.x + l.mediaRect.w <= l.resourcesRect.x + 0.5);
    CHECK(l.batteryRect.x + l.batteryRect.w <= l.clockRect.x + 0.5);
    CHECK(l.showWeather);
    CHECK(l.weatherGroupRect.x + l.weatherGroupRect.w <=
          l.rightSidebarBtnRect.x + 0.5);
    CHECK(lbar::bar::hitTestBar(l, l.mediaRect.x + 12.0, 20.0).kind ==
          lbar::bar::BarHitKind::Media);
    CHECK(lbar::bar::hitTestBar(l, l.resourcesRect.x + 12.0, 20.0).kind ==
          lbar::bar::BarHitKind::Resources);
    CHECK(lbar::bar::hitTestBar(l, l.batteryRect.x + 10.0, 20.0).kind ==
          lbar::bar::BarHitKind::Battery);
    CHECK(lbar::bar::hitTestBar(l, l.weatherGroupRect.x + 10.0, 20.0).kind ==
          lbar::bar::BarHitKind::Weather);
  }

  std::cout << "[PASS] testBarSnapshotsAndRefCompare\n";
}

void testPopupSnapshots() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);
  lbar::BatteryState bat;
  bat.available = true;
  bat.percentage = 0.72;
  bat.chargeState = 1;
  bat.isCharging = true;
  bat.energyRate = 18.42;
  bat.timeToFull = 2700;
  bat.health = 94.2;
  svc.battery.setSnapshotState(bat);

  lbar::RecordingState rec;
  rec.active = true;
  rec.paused = false;
  rec.deviceAudio = true;
  rec.mic = true;
  rec.formattedDuration = "01:24";
  svc.recording.setSnapshotState(rec);

  lbar::TrayItemInfo ti;
  ti.id = "chrome";
  ti.title = "Google Chrome";
  std::vector<lbar::TrayMenuEntry> menu = {
      {1, "New window", "open_in_new", true, true, false, false, "", -1, {}},
      {2, "Incognito", "visibility_off", true, true, false, false, "", -1, {}},
      {3, "", "", true, true, true, false, "", -1, {}},
      {4,
       "Run in background",
       "",
       true,
       true,
       false,
       false,
       "checkmark",
       1,
       {}},
      {5,
       "More tools",
       "build",
       true,
       true,
       false,
       true,
       "",
       -1,
       {{6, "Task manager", "", true, true, false, false, "", -1, {}}}},
      {7, "Quit", "power_settings_new", true, true, false, false, "", -1, {}},
  };

  auto snapPopup = [&](lbar::bar::PopupKind kind, const std::string &file,
                       const lbar::TrayItemInfo *item = nullptr,
                       const std::vector<lbar::TrayMenuEntry> *m = nullptr) {
    OffscreenCanvas tmp(1, 1);
    lbar::Vec2 sz = lbar::bar::BarPopups::measurePopupSnapshot(
        &tmp.painter, svc, kind, "", item, m);

    int w = static_cast<int>(std::ceil(sz.x + 24.0));
    int h = static_cast<int>(std::ceil(sz.y + 24.0));
    OffscreenCanvas surf(w, h);
    lbar::bar::BarPopups::renderPopupSnapshot(
        surf.painter, svc, kind, {12.0, 12.0, sz.x, sz.y}, "", item, m, false,
        1);
    CHECK(countOpaquePixels(surf) > 500);
    saveSurface(surf, file);
  };

  snapPopup(lbar::bar::PopupKind::Resources, "popup_resources.png");
  snapPopup(lbar::bar::PopupKind::Clock, "popup_clock.png");
  snapPopup(lbar::bar::PopupKind::Battery, "popup_battery.png");
  snapPopup(lbar::bar::PopupKind::Weather, "popup_weather.png");
  snapPopup(lbar::bar::PopupKind::Recording, "popup_recording.png");
  snapPopup(lbar::bar::PopupKind::TrayMenu, "popup_systray_menu.png", &ti,
            &menu);
  // Also snapshot TrayMenu with Pin/Unpin + DBusMenu and TrayOverflow grid
  {
    auto &cfg = svc.cfg.mutableConfig();
    cfg.trayInvertPinnedItems = true;
    cfg.trayPinnedItems = {"telegram", "v2ray"};
    cfg.trayOrder = {"v2ray", "telegram", "chrome"};

    auto pinned =
        svc.tray.pinnedItems(cfg.trayPinnedItems, cfg.trayInvertPinnedItems,
                             cfg.trayFilterPassive, cfg.trayOrder);
    CHECK(pinned.size() == 1 && pinned[0]->id == "chrome");
    auto unpinned =
        svc.tray.unpinnedItems(cfg.trayPinnedItems, cfg.trayInvertPinnedItems,
                               cfg.trayFilterPassive, cfg.trayOrder);
    CHECK(unpinned.size() == 2 && unpinned[0]->id == "v2ray" &&
          unpinned[1]->id == "telegram");

    snapPopup(lbar::bar::PopupKind::TrayMenu, "popup_tray_menu.png", &ti,
              &menu);
    snapPopup(lbar::bar::PopupKind::TrayOverflow, "popup_tray_overflow.png");

    // Restore fixture default
    cfg.trayPinnedItems = {"Fcitx"};
    cfg.trayOrder.clear();
  }
  std::cout << "[PASS] testPopupSnapshots\n";
}

void testSidebarRightSnapshots() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);

  // Enable quick sliders and configure rich toggles/notifications/network/audio
  auto &cfg = svc.cfg.mutableConfig();
  cfg.quickTogglesStyle = "android";
  cfg.quickSlidersEnable = true;
  cfg.quickSlidersShowBrightness = true;
  cfg.quickSlidersShowVolume = true;
  cfg.quickSlidersShowMic = true;
  cfg.androidToggleColumns = 5;
  cfg.androidToggles = {
      {"network", 2}, {"bluetooth", 2}, {"idleInhibitor", 1},
      {"mic", 1},     {"audio", 2},     {"nightLight", 2},
  };

  lbar::BrightnessState br;
  br.available = true;
  br.brightness = 0.72;
  br.gamma = 100;
  br.colorTemp = 4600;
  br.tempActive = true;
  svc.brightness.setSnapshotState(br);

  lbar::NetworkState net = svc.network.state();
  net.wifiScanning = true;
  net.wifiNetworks = {
      {"HomeWiFi_5G", "aa:bb:cc:dd:ee:01", "WPA2", 86, 5180, true, true, false},
      {"Neighbor_2.4", "aa:bb:cc:dd:ee:02", "WPA2", 62, 2437, false, false,
       false},
      {"CafeGuest", "aa:bb:cc:dd:ee:03", "", 40, 2412, false, false, false},
  };
  svc.network.setSnapshotState(net);

  lbar::BluetoothState bt = svc.bluetooth.state();
  bt.available = true;
  bt.enabled = true;
  bt.discovering = true;
  bt.connected = true;
  bt.firstActiveDeviceName = "BT Keyboard";
  bt.devices = {
      {"/org/bluez/hci0/dev_11_22_33_44_55_01", "BT Keyboard",
       "11:22:33:44:55:01", "input-keyboard", true, true, true, 100},
      {"/org/bluez/hci0/dev_11_22_33_44_55_02", "PBS-80", "11:22:33:44:55:02",
       "audio-headphones", true, true, true, 70},
      {"/org/bluez/hci0/dev_11_22_33_44_55_03", "JBL TUNE520BT",
       "11:22:33:44:55:03", "audio-headphones", true, true, false, -1},
  };
  svc.bluetooth.setSnapshotState(bt);

  lbar::AudioState au = svc.audio.state();
  au.sinks = {
      {42, "Starship/Matisse HD Audio (Analog Stereo)", 0.65, false, true,
       false},
      {43, "WH-1000XM5 (Bluetooth A2DP)", 0.50, false, false, false},
  };
  au.sinkStreams = {
      {101, "Google Chrome", 0.80, false, false, true},
      {102, "Telegram Desktop", 0.45, true, false, true},
  };
  svc.audio.setSnapshotState(au);

  svc.notifications.setSnapshotState(
      {
          {1,
           "Telegram",
           "org.telegram.desktop-symbolic",
           "Alex",
           "Sent you the new screenshot tests for logical-bar!",
           "Normal",
           0,
           {},
           ""},
          {2,
           "System",
           "",
           "Battery Saver",
           "Switched to balanced power profile.",
           "Low",
           0,
           {},
           ""},
      },
      2, false);

  lbar::TimerState ts;
  ts.pomodoroCycle = 1;
  ts.pomodoroRunning = true;
  ts.pomodoroSecondsLeft = 1085;
  ts.stopwatchTime = 4273;
  ts.stopwatchLaps = {1240, 2815, 4273};
  svc.timers.setSnapshotState(ts);

  auto snapSr = [&](const std::string &file,
                    lbar::sr::SidebarRightViewState &vs, int w = 460,
                    int h = 1000) {
    OffscreenCanvas surf(w, h);
    lbar::sr::renderSidebarRight(surf.painter, svc, w, h, vs, 0);
    CHECK(countOpaquePixels(surf) > 50000);
    CHECK(!vs.hits.empty());
    saveSurface(surf, file);
  };

  {
    lbar::sr::SidebarRightViewState vs;
    snapSr("sidebar_right_default.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.bottomTab = 1;
    snapSr("sidebar_right_todo.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.bottomTab = 2;
    vs.timerTab = 0;
    snapSr("sidebar_right_pomodoro.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.bottomTab = 2;
    vs.timerTab = 1;
    vs.bottomExpanded = true;
    snapSr("sidebar_right_expanded.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.editMode = true;
    vs.bottomCollapsed = true;
    snapSr("sidebar_right_edit_mode.png", vs);
  }
  // Live-animated edit mode fully open (assert no bright 1px border on active
  // tile)
  {
    lbar::sr::SidebarRightViewState vs;
    vs.useLiveAnims = true;
    vs.editMode = true;
    vs.editModeFrac = 1.0;
    vs.bottomCollapsed = true;
    OffscreenCanvas surf(460, 1000);
    lbar::sr::renderSidebarRight(surf.painter, svc, 460, 1000, vs, 0);
    saveSurface(surf, "sidebar_right_edit.png");
    // Sample left vertical edge of inactive 1x tile "idleInhibitor" (must NOT
    // have bright border)
    auto it = vs.lastTileRects.find("idleInhibitor");
    CHECK(it != vs.lastTileRects.end());
    uint32_t edgePx = samplePx(
        surf, static_cast<int>(std::round(it->second.x)),
        static_cast<int>(std::round(it->second.y + it->second.h * 0.5)));
    int er = (edgePx >> 16) & 0xFF;
    int eg = (edgePx >> 8) & 0xFF;
    int eb = edgePx & 0xFF;
    CHECK(er < 100 && eg < 100 && eb < 120);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.activeDialog = lbar::RightDialogKind::Wifi;
    vs.dialogExpandedKey = "HomeWiFi_5G";
    snapSr("sidebar_right_wifi_dialog.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.activeDialog = lbar::RightDialogKind::Wifi;
    vs.dialogExpandedKey = "Neighbor_2.4";
    vs.wifiPassFocused = true;
    vs.wifiPassInput.setText("secret123", true);
    snapSr("sidebar_right_wifi_dialog_password.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.activeDialog = lbar::RightDialogKind::Bluetooth;
    vs.dialogExpandedKey = "/org/bluez/hci0/dev_11_22_33_44_55_01";
    snapSr("sidebar_right_bluetooth_dialog.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.activeDialog = lbar::RightDialogKind::AudioOutput;
    snapSr("sidebar_right_volume_dialog.png", vs);
  }
  // White quick-tiles regression test: dragging brightness slider shows tooltip
  // and must NOT paint AndroidQuickPanel background white.
  {
    lbar::sr::SidebarRightViewState vs;
    vs.draggingSlider = true;
    vs.draggedSliderKind = lbar::sr::SrHitKind::SliderBrightness;
    vs.dragSliderValue = 0.65;
    OffscreenCanvas surf(460, 1000);
    lbar::sr::renderSidebarRight(surf.painter, svc, 460, 1000, vs, 0);
    // Sample dark card background gap near top-right corner of
    // AndroidQuickPanel
    int px =
        static_cast<int>(vs.androidPanelRect.x + vs.androidPanelRect.w - 6.0);
    int py = static_cast<int>(vs.androidPanelRect.y + 4.0);
    uint32_t bgPx = samplePx(surf, px, py);
    int r = (bgPx >> 16) & 0xFF;
    int g = (bgPx >> 8) & 0xFF;
    int b = bgPx & 0xFF;
    CHECK(r < 80 && g < 80 && b < 90);
    saveSurface(surf, "sidebar_right_brightness_drag.png");
  }
  // Mid-morph Android Tile -> Dialog Container Transform
  {
    lbar::sr::SidebarRightViewState vs;
    // First pass populates lastTileRects
    {
      OffscreenCanvas tmp(460, 1000);
      lbar::sr::renderSidebarRight(tmp.painter, svc, 460, 1000, vs, 0);
    }
    vs.activeDialog = lbar::RightDialogKind::Wifi;
    vs.renderedDialog = lbar::RightDialogKind::Wifi;
    vs.dialogFrac = 0.58;
    vs.dialogOriginType = "network";
    vs.dialogOriginRect = vs.lastTileRects["network"];
    vs.dialogOriginRadius = vs.lastTileRadii["network"];
    vs.dialogOriginColor = vs.lastTileColors["network"];
    vs.dialogOriginIcon = "wifi";
    vs.dialogOriginTitle = "Internet";
    snapSr("sidebar_right_dialog_morph.png", vs);
  }
  // Grouped & expanded notification cards (matching Android grouped style + Silent section)
  {
    std::string thumbPath =
        "/tmp/lbar_test_notif_thumb_" + std::to_string(getpid()) + ".png";
    {
      OffscreenCanvas ts(72, 72);
      ts.painter.fillRect(lbar::Rect{0, 0, 72, 72},
                          lbar::Color{0.88, 0.36, 0.25, 1.0});
      ts.painter.fillCircle(36.0, 36.0, 20.0,
                            lbar::Color{0.98, 0.86, 0.56, 1.0});
      CHECK(ts.painter.savePng(thumbPath));
    }
    std::tm nowTm = svc.state.currentLocalTime();
    int64_t nowMs = static_cast<int64_t>(std::mktime(&nowTm)) * 1000LL;
    svc.notifications.setSnapshotState(
        {
            {1,
             "AliExpress",
             "applications-shopping",
             "Year in Review",
             "110 days spent exploring deals and favorites across 2026.",
             "Normal",
             nowMs - 4 * 3600LL * 1000LL,
             {{"open", "Open"}, {"mute", "Mute"}},
             ""},
            {2,
             "AliExpress",
             "applications-shopping",
             "Price drop alert",
             "RGB LED strip lights BTF-LIGHTING 5m kit is now 37% off.",
             "Normal",
             nowMs - 12 * 3600LL * 1000LL,
             {},
             "file://" + thumbPath},
            {3,
             "AliExpress",
             "applications-shopping",
             "Special coupon",
             "Use your bonus coupon before midnight on selected accessories.",
             "Normal",
             nowMs - 20 * 3600LL * 1000LL,
             {},
             thumbPath},
            {4,
             "Gmail",
             "mail-unread",
             "Reddit",
             "\"Yet another dynamic island for Hyprland\" is trending today.",
             "Normal",
             nowMs - 6 * 3600LL * 1000LL,
             {},
             ""},
            {5,
             "Gmail",
             "mail-unread",
             "Weekly Digest",
             "Here are your saved articles and project updates from this week.",
             "Normal",
             nowMs - 8 * 3600LL * 1000LL,
             {},
             ""},
            {6,
             "Screen Recorder",
             "camera-video",
             "Screen recording saved",
             "Tap to view",
             "Normal",
             nowMs - 3 * 3600LL * 1000LL,
             {},
             thumbPath},
            {7,
             "System",
             "",
             "Battery Saver",
             "Switched to balanced power profile.",
             "Low",
             nowMs - 15 * 60LL * 1000LL,
             {},
             ""},
        },
        7, false);
    {
      lbar::sr::SidebarRightViewState vs;
      vs.bottomCollapsed = true;
      snapSr("sidebar_right_notif_grouped.png", vs);
    }
    {
      lbar::sr::SidebarRightViewState vs;
      vs.bottomCollapsed = true;
      vs.notifGroupExpanded["AliExpress"] = true;
      vs.dndToggledFrac = 1.0;
      vs.dndBounceFrac = 0.6;
      svc.notifications.setSnapshotState(svc.notifications.list(), 7, true);
      snapSr("sidebar_right_notif_expanded.png", vs);
      svc.notifications.setSnapshotState(svc.notifications.list(), 7, false);
    }
    unlink(thumbPath.c_str());
  }
  // Edit-mode drag-and-drop preview with dashed slot & lifted floating tile
  {
    lbar::sr::SidebarRightViewState vs;
    vs.editMode = true;
    vs.bottomCollapsed = true;
    vs.editDragging = true;
    vs.editDragType = "bluetooth";
    vs.editDragSize = 2;
    vs.editDragOverUnused = false;
    vs.editPreviewToggles = {
        {"idleInhibitor", 1}, {"bluetooth", 2}, {"network", 2},
        {"mic", 1},           {"audio", 2},     {"nightLight", 2},
    };
    vs.editDragGrabX = 55.0;
    vs.editDragGrabY = 28.0;
    vs.editDragX = 210.0;
    vs.editDragY = 240.0;
    snapSr("sidebar_right_edit_drag.png", vs);
  }
  // Android quick tile press expansion (hover keeps exact size, press expands,
  // inactive stays circular)
  {
    struct TileInkMetrics {
      int width = 0;
      int height = 0;
      bool cornerFilled = false;
    };
    auto measureTileInk = [&](lbar::sr::SidebarRightViewState &vs,
                              const std::string &tileType,
                              const std::string &saveName) {
      OffscreenCanvas s(460, 1000);
      lbar::sr::renderSidebarRight(s.painter, svc, 460, 1000, vs, 0);
      auto rit = vs.lastTileRects.find(tileType);
      CHECK(rit != vs.lastTileRects.end());
      lbar::Rect tr = rit->second;
      // Sample Layer1 panel bg inside top padding and tile fill away from
      // center icon
      int bgPxX = static_cast<int>(
          std::round(vs.androidPanelRect.x + vs.androidPanelRect.w * 0.5));
      int bgPxY = static_cast<int>(std::floor(vs.androidPanelRect.y + 3.0));
      uint32_t bgPx = samplePx(s, bgPxX, bgPxY);
      auto diffFromBg = [&](int px, int py) {
        uint32_t p = samplePx(s, px, py);
        int dr = std::abs(int((p >> 16) & 0xFF) - int((bgPx >> 16) & 0xFF));
        int dg = std::abs(int((p >> 8) & 0xFF) - int((bgPx >> 8) & 0xFF));
        int db = std::abs(int(p & 0xFF) - int(bgPx & 0xFF));
        return std::max({dr, dg, db});
      };
      int cy = static_cast<int>(std::round(tr.y + tr.h * 0.5));
      int cx = static_cast<int>(std::round(tr.x + tr.w * 0.5));
      int fillX = static_cast<int>(std::round(tr.x + 12.0));
      int fillDelta = std::max(2, diffFromBg(fillX, cy));
      int thresh = std::max(2, (fillDelta + 1) / 2);
      int x0 = std::max(0, static_cast<int>(std::floor(tr.x)) - 10);
      int x1 = std::min(459, static_cast<int>(std::ceil(tr.x + tr.w)) + 10);
      int leftX = static_cast<int>(std::round(tr.x + 10.0));
      while (leftX > x0 && diffFromBg(leftX - 1, cy) >= thresh)
        --leftX;
      int rightX = static_cast<int>(std::round(tr.x + tr.w - 10.0));
      while (rightX < x1 && diffFromBg(rightX + 1, cy) >= thresh)
        ++rightX;
      int y0 = std::max(0, static_cast<int>(std::floor(tr.y)) - 5);
      int y1 = std::min(999, static_cast<int>(std::ceil(tr.y + tr.h)) + 5);
      int topY = static_cast<int>(std::round(tr.y + 8.0));
      while (topY > y0 && diffFromBg(cx, topY - 1) >= thresh)
        --topY;
      int botY = static_cast<int>(std::round(tr.y + tr.h - 8.0));
      while (botY < y1 && diffFromBg(cx, botY + 1) >= thresh)
        ++botY;
      // Corner pixel inside r=18.5 rounded square yet outside r=28 circle
      // relative to drawn bounds
      int cornerX = std::clamp(leftX + 6, 0, 459);
      int cornerY = std::clamp(topY + 6, 0, 999);
      bool cornerFilled = (diffFromBg(cornerX, cornerY) >= thresh);
      if (!saveName.empty())
        saveSurface(s, saveName);
      return TileInkMetrics{rightX - leftX + 1, botY - topY + 1, cornerFilled};
    };

    lbar::sr::SidebarRightViewState vsBase;
    auto restM = measureTileInk(vsBase, "idleInhibitor", "");
    int idleAnimId = 0;
    for (const auto &h : vsBase.hits) {
      if (h.kind == lbar::sr::SrHitKind::ToggleTile &&
          h.strData == "idleInhibitor") {
        idleAnimId = h.animId;
        break;
      }
    }
    CHECK(idleAnimId != 0);
    // Resting radius is pure circle (28px) -> corner stays background
    CHECK(vsBase.lastTileRadii["idleInhibitor"] >= 27.9);
    CHECK(!restM.cornerFilled);

    // Hovered tile must NOT expand
    lbar::sr::SidebarRightViewState vsHov;
    vsHov.hoverAnims.setHovered(idleAnimId, 0);
    vsHov.hoverAnims.tick(500);
    auto hovM = measureTileInk(vsHov, "idleInhibitor", "");
    CHECK(hovM.width == restM.width && hovM.height == restM.height);

    // Pressed tile MUST expand ONLY horizontally and remain circular (no
    // decorative press corner rounding)
    lbar::sr::SidebarRightViewState vsPrs;
    vsPrs.hoverAnims.setPressed(idleAnimId, true, 0);
    for (uint64_t t = 16; t <= 600; t += 16)
      vsPrs.hoverAnims.tick(t);
    auto prsM = measureTileInk(vsPrs, "idleInhibitor",
                               "sidebar_right_tile_pressed.png");
    CHECK(prsM.width >= restM.width + 6);
    CHECK(prsM.height == restM.height);
    CHECK(vsPrs.lastTileRadii["idleInhibitor"] >= 27.9);
    CHECK(!prsM.cornerFilled);

    // Active tile morphs to rounder rounded square (18.5px) -> corner fills in
    auto oldExtra = svc.quickToggles.extraState();
    auto activeExtra = oldExtra;
    activeExtra.idleInhibitor = true;
    svc.quickToggles.setSnapshotExtraState(activeExtra);
    lbar::sr::SidebarRightViewState vsAct;
    auto actM = measureTileInk(vsAct, "idleInhibitor", "");
    CHECK(vsAct.lastTileRadii["idleInhibitor"] >= 18.0 &&
          vsAct.lastTileRadii["idleInhibitor"] <= 19.0);
    CHECK(actM.cornerFilled);
    svc.quickToggles.setSnapshotExtraState(oldExtra);
  }
  // Custom manifest tile renders inside SidebarRight
  {
    std::string base = "/tmp/lbar_test_sr_manifest";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);
    FILE *fp = std::fopen((base + "/demo.json").c_str(), "w");
    CHECK(fp != nullptr);
    const char *body =
        R"({"id":"customApp","name":"DemoApp","icon":"rocket_launch","kind":"toggle","defaultSize":2,"statusOn":"Running","statusOff":"Idle"})";
    std::fwrite(body, 1, std::strlen(body), fp);
    std::fclose(fp);
    svc.quickToggles.loadManifestsFromDirs({base});
    auto oldToggles = svc.cfg.mutableConfig().androidToggles;
    svc.cfg.mutableConfig().androidToggles.push_back({"customApp", 2});
    lbar::sr::SidebarRightViewState vs;
    snapSr("sidebar_right_manifest_tile.png", vs);
    CHECK(vs.lastTileRects.count("customApp") == 1);
    svc.cfg.mutableConfig().androidToggles = oldToggles;
    fs::remove_all(base, ec);
  }
  std::cout << "[PASS] testSidebarRightSnapshots\n";
}

void testOsdAndMediaSnapshots() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);

  // OSD snapshots (200x76)
  auto snapOsd = [&](const std::string &file, lbar::osd::OsdViewState vs) {
    OffscreenCanvas surf(200, 76);
    lbar::osd::renderOsd(surf.painter, svc, 200, 76, vs);
    CHECK(countOpaquePixels(surf) > 4000);
    saveSurface(surf, file);
  };
  snapOsd("osd_brightness.png", {lbar::osd::OsdKind::Brightness, 0.72, 0.72,
                                 0.0, false, false, 1.0, ""});
  snapOsd("osd_gamma.png",
          {lbar::osd::OsdKind::Gamma, 0.65, 0.65, 0.20, false, true, 1.0, ""});
  snapOsd("osd_volume.png",
          {lbar::osd::OsdKind::Volume, 0.48, 0.48, 0.0, false, false, 1.0, ""});

  // MediaControls snapshots (using synthetic green album cover matching
  // uploaded_media_2)
  std::string greenArtPath = kSnapDir + "/test_green_cover.png";
  {
    std::error_code ec;
    fs::create_directories(kSnapDir, ec);
    OffscreenCanvas art(200, 200);
    art.painter.fillRect(lbar::Rect{0, 0, 200, 200},
                         lbar::Color{0.08, 0.62, 0.14, 1.0});
    art.painter.fillCircle(100, 100, 58, lbar::Color{0.18, 0.85, 0.25, 1.0});
    art.painter.fillCircle(100, 100, 28, lbar::Color{0.03, 0.22, 0.06, 1.0});
    CHECK(art.painter.savePng(greenArtPath));
  }
  auto makeGreenArtCache = [&]() {
    lbar::media::CoverArtCacheEntry e;
    e.art = ltk::Image::fromFile(greenArtPath);
    e.blurred = ltk::Image::fromFile(greenArtPath);
    e.dominant = lbar::Color{0.08, 0.62, 0.14, 1.0};
    e.loaded = e.art.valid();
    return e;
  };
  {
    lbar::MprisState p1;
    p1.hasPlayer = true;
    p1.isPlaying = true;
    p1.canSeek = true;
    p1.dbusName = "org.mpris.MediaPlayer2.spotify";
    p1.identity = "Spotify";
    p1.artUrl = "file://" + greenArtPath;
    p1.trackTitle = "OXXXYMIRON — miXXXtape III";
    p1.trackArtist = "oxxxymironofficial";
    p1.positionSec = 1466.0;
    p1.lengthSec = 3927.0;
    svc.mpris.setSnapshotPlayers({p1});

    // Test AudioSpectrumService cava frame parsing and decay to zero
    {
      lbar::AudioSpectrumService specTest;
      std::string line;
      for (size_t i = 0; i < lbar::AudioSpectrumService::kNumBands; ++i) {
        if (i > 0)
          line += ';';
        int val = (i % 4 == 0) ? 1000 : ((i % 2 == 0) ? 500 : 250);
        line += std::to_string(val);
      }
      CHECK(specTest.parseCavaLineForTest(line));
      uint64_t t0 = lbar::steadyNowMs();
      for (int step = 0; step < 10; ++step)
        specTest.tick(t0 + static_cast<uint64_t>(step * 16));
      CHECK(specTest.hasEnergy());
      CHECK(specTest.bands()[0] > 0.7 && specTest.bands()[0] <= 1.0);
      CHECK(specTest.bands()[1] > 0.15 && specTest.bands()[1] < 0.35);
      // Wait past silence timeout (250ms) and verify smooth decay to exact 0
      uint64_t tSilent = t0 + 400;
      for (int step = 0; step < 60; ++step)
        specTest.tick(tSilent + static_cast<uint64_t>(step * 30));
      CHECK(!specTest.hasEnergy());
      for (double v : specTest.bands())
        CHECK(v == 0.0);
    }

    // Populate real-shaped snapshot spectrum bands for
    // media_controls_playing.png
    std::vector<double> playingBands(lbar::AudioSpectrumService::kNumBands,
                                     0.0);
    for (size_t i = 0; i < playingBands.size(); ++i) {
      double u =
          static_cast<double>(i) / static_cast<double>(playingBands.size() - 1);
      playingBands[i] =
          std::clamp(0.75 * std::exp(-3.2 * (u - 0.18) * (u - 0.18)) +
                         0.45 * std::exp(-18.0 * (u - 0.62) * (u - 0.62)),
                     0.0, 1.0);
    }
    svc.spectrum.setSnapshotBands(playingBands);

    lbar::media::MediaControlsViewState vs;
    vs.openFrac = 1.0;
    vs.wavePhase = 1.2;
    vs.artCache[p1.artUrl] = makeGreenArtCache();
    OffscreenCanvas surf(440, 160);
    lbar::media::renderMediaControls(surf.painter, svc, 440, 160, vs, 0);
    CHECK(countOpaquePixels(surf) > 30000);
    CHECK(!vs.hits.empty());
    // Assert green-adapted card background (G > R && G > B)
    uint32_t bgPx = samplePx(surf, 320, 72);
    CHECK(((bgPx >> 8) & 0xFF) > ((bgPx >> 16) & 0xFF));
    CHECK(((bgPx >> 8) & 0xFF) > (bgPx & 0xFF));
    saveSurface(surf, "media_controls_playing.png");

    // Verify silence (all-zero bands) draws completely flat / zero wave
    std::vector<double> silentBands(lbar::AudioSpectrumService::kNumBands, 0.0);
    svc.spectrum.setSnapshotBands(silentBands);
    OffscreenCanvas surfSilent(440, 160);
    lbar::media::renderMediaControls(surfSilent.painter, svc, 440, 160, vs, 0);
    CHECK(samplePx(surf, 260, 138) != samplePx(surfSilent, 260, 138));
    // Verify changing wavePhase with silent bands produces identical bottom
    // pixels (no fake sin animation)
    vs.wavePhase = 5.7;
    OffscreenCanvas surfSilent2(440, 160);
    lbar::media::renderMediaControls(surfSilent2.painter, svc, 440, 160, vs, 0);
    CHECK(samplePx(surfSilent, 260, 138) == samplePx(surfSilent2, 260, 138));
    CHECK(samplePx(surfSilent, 310, 138) == samplePx(surfSilent2, 310, 138));
  }
  {
    lbar::MprisState p1;
    p1.hasPlayer = true;
    p1.isPlaying = false;
    p1.canSeek = true;
    p1.dbusName = "org.mpris.MediaPlayer2.chromium";
    p1.identity = "Chromium";
    p1.artUrl = "file://" + greenArtPath;
    p1.trackTitle = "OXXXYMIRON — miXXXtape III";
    p1.trackArtist = "oxxxymironofficial";
    p1.positionSec = 1466.0;
    p1.lengthSec = 3927.0;
    svc.mpris.setSnapshotPlayers({p1});

    lbar::media::MediaControlsViewState vs;
    vs.openFrac = 1.0;
    vs.wavePhase = 0.8;
    vs.artCache[p1.artUrl] = makeGreenArtCache();
    OffscreenCanvas surf(440, 160);
    lbar::media::renderMediaControls(surf.painter, svc, 440, 160, vs, 0);
    CHECK(countOpaquePixels(surf) > 30000);
    // Card background must be green-tinted
    uint32_t bgPx = samplePx(surf, 320, 72);
    CHECK(((bgPx >> 8) & 0xFF) > ((bgPx >> 16) & 0xFF));
    CHECK(((bgPx >> 8) & 0xFF) > (bgPx & 0xFF));
    // Paused Play circle (center-ish ring away from triangle icon) must be
    // green-tinted, not purple-gray
    uint32_t btnPx = samplePx(surf, 395, 74);
    CHECK(((btnPx >> 8) & 0xFF) > ((btnPx >> 16) & 0xFF));
    CHECK(((btnPx >> 8) & 0xFF) > (btnPx & 0xFF));
    saveSurface(surf, "media_controls_paused_green.png");
  }
  {
    svc.mpris.setSnapshotPlayers({});
    lbar::media::MediaControlsViewState vs;
    vs.openFrac = 1.0;
    OffscreenCanvas surf(440, 116);
    lbar::media::renderMediaControls(surf.painter, svc, 440, 116, vs, 0);
    CHECK(countOpaquePixels(surf) > 20000);
    saveSurface(surf, "media_controls_empty.png");
  }

  std::cout << "[PASS] testOsdAndMediaSnapshots\n";
}

void testLogicalPkgEngine() {
  // 1. Package name validation
  CHECK(lpkg::isValidPackageName("logical-ai"));
  CHECK(lpkg::isValidPackageName("libstdc++"));
  CHECK(lpkg::isValidPackageName("foo.bar-1_2"));
  CHECK(!lpkg::isValidPackageName(""));
  CHECK(!lpkg::isValidPackageName("-y"));
  CHECK(!lpkg::isValidPackageName("--help"));
  CHECK(!lpkg::isValidPackageName("a;rm"));
  CHECK(!lpkg::isValidPackageName("a b"));
  CHECK(!lpkg::isValidPackageName("a/b"));

  // 2. ANSI stripping
  std::string ansi =
      "\x1b[1;32m[1/3]\x1b[0m \x1b]0;title\x07" "Downloading\x1b[K\x1b]8;;url\x1b\\ ok";
  CHECK(lpkg::stripAnsiSequences(ansi) == "[1/3] Downloading ok");

  // 3. dnf5 install transcript
  {
    lpkg::DnfOutputParser parser;
    parser.reset(lpkg::PackageAction::Install, true);
    CHECK(parser.progress().stage == lpkg::DnfStage::Authenticating);

    double prevOverall = -1.0;
    auto checkMono = [&]() {
      double cur = parser.progress().overallProgress;
      if (cur >= 0.0) {
        CHECK(cur >= prevOverall - 1e-9);
        prevOverall = cur;
      }
    };

    parser.feedChunk(std::string(lpkg::DnfOutputParser::kSudoPromptSentinel) +
                     "\n");
    CHECK(parser.progress().recentLog.empty());

    parser.feedChunk("Updating and loading repositories:\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::LoadingMetadata);
    checkMono();

    parser.feedChunk("Repositories loaded.\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Resolving);
    checkMono();

    parser.feedChunk("Installing:\n");
    parser.feedChunk("Installing dependencies:\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Resolving);

    parser.feedChunk("Downloading Packages:\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Downloading);
    checkMono();

    parser.feedChunk(
        "\x1b[32m[1/3]\x1b[0m logical-ai-1.0.0-1.fc45.x86_64   40% | 1.2 MiB/s\r");
    CHECK(parser.progress().stage == lpkg::DnfStage::Downloading);
    CHECK(parser.progress().completedItems == 1);
    CHECK(parser.progress().totalItems == 3);
    CHECK(parser.progress().currentItem.find("logical-ai") != std::string::npos);
    checkMono();

    parser.feedChunk("[1/1] Verify package files   100%\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Verifying);
    checkMono();

    parser.feedChunk("Running transaction\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Preparing);
    checkMono();

    parser.feedChunk("[1/5] Prepare transaction   100%\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Preparing);
    checkMono();

    parser.feedChunk("[3/5] Installing logical-ai-1.0.0-1.fc45.x86_64   100%\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Installing);
    CHECK(parser.progress().completedItems == 3);
    CHECK(parser.progress().totalItems == 5);
    CHECK(parser.progress().currentItem.find("logical-ai") != std::string::npos);
    checkMono();

    parser.feedChunk(
        "Running post-install scriptlet: logical-ai-1.0.0-1.fc45.x86_64\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::RunningScriptlets);
    checkMono();

    parser.feedChunk("[5/5] Cleanup logical-ai-1.0.0-1.fc45.x86_64   100%\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Cleanup);
    checkMono();

    parser.feedChunk("Complete!\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Completed);
    CHECK(std::abs(parser.progress().overallProgress - 1.0) < 1e-6);

    parser.finish(0);
    CHECK(parser.progress().stage == lpkg::DnfStage::Completed);
    for (const auto &line : parser.progress().recentLog) {
      CHECK(line.find(lpkg::DnfOutputParser::kSudoPromptSentinel) ==
            std::string::npos);
    }
  }

  // 4. dnf5 remove transcript (summary header must NOT trigger Removing early)
  {
    lpkg::DnfOutputParser parser;
    parser.reset(lpkg::PackageAction::Remove, false);
    parser.feedChunk("Transaction Summary:\n");
    parser.feedChunk("Removing:\n");
    parser.feedChunk("Removing unused dependencies:\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Resolving);

    parser.feedChunk("Running transaction\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Preparing);

    parser.feedChunk("[1/2] Removing logical-ai-1.0.0-1.fc45.x86_64   100%\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Removing);
    CHECK(parser.progress().completedItems == 1);
    CHECK(parser.progress().totalItems == 2);

    parser.feedChunk("Complete!\n");
    parser.finish(0);
    CHECK(parser.progress().stage == lpkg::DnfStage::Completed);
    CHECK(std::abs(parser.progress().overallProgress - 1.0) < 1e-6);
  }

  // 5. dnf4 transcript
  {
    lpkg::DnfOutputParser parser;
    parser.reset(lpkg::PackageAction::Install, false);
    parser.feedChunk("Downloading Packages:\n");
    parser.feedChunk("(1/2): logical-ai-1.0.0.rpm   50%\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Downloading);
    CHECK(parser.progress().completedItems == 1);
    CHECK(parser.progress().totalItems == 2);

    parser.feedChunk("Running transaction\n");
    parser.feedChunk("  Preparing        :   1/1\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Preparing);

    parser.feedChunk("  Installing       : logical-ai-1.0.0.x86_64   1/2\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Installing);

    parser.feedChunk("  Erasing          : old-pkg-0.9.x86_64   2/2\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Removing);

    parser.feedChunk("  Verifying        : logical-ai-1.0.0.x86_64   1/2\n");
    CHECK(parser.progress().stage == lpkg::DnfStage::Cleanup);

    parser.feedChunk("Complete!\n");
    parser.finish(0);
    CHECK(parser.progress().stage == lpkg::DnfStage::Completed);
  }

  // 6. Auth failure & package-not-found error cases
  {
    lpkg::DnfOutputParser parser;
    parser.reset(lpkg::PackageAction::Install, true);
    parser.feedChunk("Sorry, try again.\n");
    parser.feedChunk("sudo: 1 incorrect password attempt\n");
    parser.finish(1);
    CHECK(parser.progress().stage == lpkg::DnfStage::Failed);
    CHECK(parser.progress().authFailed);
  }
  {
    lpkg::DnfOutputParser parser;
    parser.reset(lpkg::PackageAction::Install, false);
    parser.feedChunk("No matches found for \"logical-ai\".\n");
    parser.finish(1);
    CHECK(parser.progress().stage == lpkg::DnfStage::Failed);
    CHECK(!parser.progress().authFailed);
    CHECK(parser.progress().errorMessage.find("No matches found") !=
          std::string::npos);
  }

  // 7. End-to-end async PackageManager test with /bin/sh hooks over real PTY + eventfd
  {
    std::string dir = "/tmp/lpkg_test_" + std::to_string(getpid());
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    std::string markerFile = dir + "/installed";
    std::string argvFile = dir + "/argv.txt";
    std::string checkScript = dir + "/check.sh";
    std::string probeScript = dir + "/probe.sh";
    std::string actionScript = dir + "/action.sh";

    auto writeExec = [](const std::string &path, const std::string &body) {
      FILE *fp = std::fopen(path.c_str(), "w");
      CHECK(fp != nullptr);
      std::fwrite(body.data(), 1, body.size(), fp);
      std::fclose(fp);
      fs::permissions(path,
                      fs::perms::owner_all | fs::perms::group_read |
                          fs::perms::group_exec | fs::perms::others_read |
                          fs::perms::others_exec);
    };

    writeExec(checkScript,
              "#!/bin/sh\n"
              "if [ -f \"" + markerFile + "\" ]; then\n"
              "  echo \"1.2.3-1.fc45\"\n"
              "  exit 0\n"
              "fi\n"
              "exit 1\n");
    writeExec(probeScript, "#!/bin/sh\nexit 1\n");
    writeExec(
        actionScript,
        "#!/bin/sh\n"
        "ACTION=\"$1\"\n"
        "printf '%s\\n' \"$*\" > \"" + argvFile + "\"\n"
        "echo \"" + std::string(lpkg::DnfOutputParser::kSudoPromptSentinel) + "\"\n"
        "IFS= read -r PWD_IN\n"
        "if [ \"$PWD_IN\" != \"secret-pass\" ]; then\n"
        "  echo \"Sorry, try again.\"\n"
        "  echo \"sudo: 1 incorrect password attempt\"\n"
        "  exit 1\n"
        "fi\n"
        "if [ \"$ACTION\" = \"install\" ]; then\n"
        "  echo \"Updating and loading repositories:\"\n"
        "  sleep 0.05\n"
        "  echo \"Repositories loaded.\"\n"
        "  echo \"Downloading Packages:\"\n"
        "  echo \"[1/2] logical-ai-1.2.3-1.fc45.x86_64   50%\"\n"
        "  sleep 0.08\n"
        "  echo \"Running transaction\"\n"
        "  echo \"[1/2] Installing logical-ai-1.2.3-1.fc45.x86_64   100%\"\n"
        "  touch \"" + markerFile + "\"\n"
        "  echo \"Complete!\"\n"
        "else\n"
        "  echo \"Transaction Summary:\"\n"
        "  echo \"Removing:\"\n"
        "  echo \"Running transaction\"\n"
        "  echo \"[1/1] Removing logical-ai-1.2.3-1.fc45.x86_64   100%\"\n"
        "  sleep 0.05\n"
        "  rm -f \"" + markerFile + "\"\n"
        "  echo \"Complete!\"\n"
        "fi\n"
        "exit 0\n");

    lpkg::PackageManager pm;
    lpkg::CommandHooks hooks;
    hooks.buildCheckCommand = [checkScript](const std::string &) {
      return std::vector<std::string>{checkScript};
    };
    hooks.buildSudoProbeCommand = [probeScript]() {
      return std::vector<std::string>{probeScript};
    };
    hooks.buildActionCommand = [actionScript](lpkg::PackageAction action,
                                              const std::string &pkg, bool) {
      return std::vector<std::string>{
          actionScript,
          action == lpkg::PackageAction::Install ? "install" : "remove", pkg};
    };
    pm.setCommandHooks(std::move(hooks));

    bool sawDownloadStage = false;
    bool sawRemoveStage = false;
    pm.onStateChanged = [&](const std::string &pkg) {
      auto st = pm.stateFor(pkg);
      if (st.isBusy() && st.progress.stage == lpkg::DnfStage::Downloading)
        sawDownloadStage = true;
      if (st.isBusy() && st.progress.stage == lpkg::DnfStage::Removing)
        sawRemoveStage = true;
    };

    auto waitUntil = [&](auto pred) {
      int fd = pm.wakeupFd();
      for (int i = 0; i < 100; ++i) {
        pm.processEvents();
        if (pred())
          return true;
        pollfd pfd{fd, POLLIN, 0};
        poll(&pfd, 1, 50);
      }
      pm.processEvents();
      return pred();
    };

    // Initial check -> NotInstalled
    pm.checkInstalled("logical-ai");
    CHECK(waitUntil([&]() {
      return pm.stateFor("logical-ai").status ==
             lpkg::PackageStatus::NotInstalled;
    }));
    CHECK(!pm.stateFor("logical-ai").passwordlessSudo);

    // Wrong password -> lastAuthFailed == true, remains NotInstalled
    CHECK(pm.install("logical-ai", "wrong-pass"));
    CHECK(waitUntil([&]() { return !pm.stateFor("logical-ai").isBusy(); }));
    CHECK(pm.stateFor("logical-ai").lastAuthFailed);
    CHECK(pm.stateFor("logical-ai").status == lpkg::PackageStatus::NotInstalled);

    // Valid password -> install succeeds, intermediate Downloading stage seen, password NOT in argv
    CHECK(pm.install("logical-ai", "secret-pass"));
    CHECK(waitUntil([&]() { return !pm.stateFor("logical-ai").isBusy(); }));
    CHECK(sawDownloadStage);
    CHECK(!pm.stateFor("logical-ai").lastAuthFailed);
    CHECK(pm.stateFor("logical-ai").status == lpkg::PackageStatus::Installed);
    CHECK(pm.stateFor("logical-ai").installedVersion == "1.2.3-1.fc45");
    {
      FILE *fp = std::fopen(argvFile.c_str(), "r");
      CHECK(fp != nullptr);
      char buf[256]{};
      size_t n = std::fread(buf, 1, sizeof(buf) - 1, fp);
      std::fclose(fp);
      std::string argvStr(buf, n);
      CHECK(argvStr.find("secret-pass") == std::string::npos);
    }

    // Valid password -> bidirectional remove transitions Installed -> Removing -> NotInstalled
    CHECK(pm.remove("logical-ai", "secret-pass"));
    CHECK(waitUntil([&]() { return !pm.stateFor("logical-ai").isBusy(); }));
    CHECK(sawRemoveStage);
    CHECK(pm.stateFor("logical-ai").status == lpkg::PackageStatus::NotInstalled);
    CHECK(pm.stateFor("logical-ai").installedVersion.empty());

    fs::remove_all(dir, ec);
  }

  std::cout << "[PASS] testLogicalPkgEngine\n";
}

void testSidebarLeftSnapshots() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);

  auto &cfg = svc.cfg.mutableConfig();
  cfg.policyAi = 1;
  cfg.translatorEnable = true;
  cfg.policyWeeb = 1;

  auto snapSl = [&](const std::string &file, lbar::sl::SidebarLeftViewState &vs,
                    int w = 460, int h = 1000, uint64_t nowMs = 0) {
    OffscreenCanvas surf(w, h);
    lbar::sl::renderSidebarLeft(surf.painter, svc, w, h, vs, nowMs);
    CHECK(countOpaquePixels(surf) > 50000);
    CHECK(!vs.hits.empty());
    saveSurface(surf, file);
  };

  // 1a. Intelligence tab — Not installed (offers Install)
  {
    lpkg::PackageState st;
    st.packageName = "logical-ai";
    st.status = lpkg::PackageStatus::NotInstalled;
    svc.packages.setSnapshotState("logical-ai", st);

    lbar::sl::SidebarLeftViewState vs;
    snapSl("sidebar_left_intelligence.png", vs);
    CHECK(vs.tabs.size() == 3);
    CHECK(vs.tabs[0] == lbar::sl::SlTabKind::Intelligence);
    for (const auto &hz : vs.hits) {
      CHECK(hz.kind == lbar::sl::SlHitKind::Card ||
            hz.kind == lbar::sl::SlHitKind::TopTab);
    }
    CHECK(vs.aiPkgView.hitCount() > 0);
    // Idle nextWakeupMs must be UINT64_MAX
    CHECK(vs.aiPkgView.nextWakeupMs(1000, st, false) ==
          std::numeric_limits<uint64_t>::max());
  }

  // 1b. Intelligence tab — Inline sudo password prompt
  {
    lpkg::PackageState st;
    st.packageName = "logical-ai";
    st.status = lpkg::PackageStatus::NotInstalled;
    svc.packages.setSnapshotState("logical-ai", st);

    lbar::sl::SidebarLeftViewState vs;
    vs.aiPkgView.openPromptForSnapshot(lpkg::PackageAction::Install,
                                       "hunter2pass", false);
    snapSl("sidebar_left_intelligence_password.png", vs, 460, 1000, 0);
    CHECK(vs.aiPkgView.nextWakeupMs(1000, st, false) <= 530);
  }

  // 1c. Intelligence tab — Installing (loading indicator + dnf stage + progress + pipeline pills)
  {
    lpkg::PackageState st;
    st.packageName = "logical-ai";
    st.status = lpkg::PackageStatus::NotInstalled;
    st.activeAction = lpkg::PackageAction::Install;
    st.progress.stage = lpkg::DnfStage::Downloading;
    st.progress.stageText = "Downloading packages";
    st.progress.currentItem = "logical-ai-1.2.3-1.fc45.x86_64";
    st.progress.detailLine =
        "[2/5] logical-ai-1.2.3-1.fc45.x86_64   64% | 4.8 MiB/s";
    st.progress.completedItems = 2;
    st.progress.totalItems = 5;
    st.progress.stageProgress = 0.64;
    st.progress.overallProgress = 0.46;
    st.progress.recentLog = {
        "Updating and loading repositories:",
        "Repositories loaded.",
        "Downloading Packages:",
        "[1/5] liblogical-core-1.0.0-1.fc45.x86_64   100%",
        "[2/5] logical-ai-1.2.3-1.fc45.x86_64   64% | 4.8 MiB/s",
    };
    svc.packages.setSnapshotState("logical-ai", st);

    lbar::sl::SidebarLeftViewState vs;
    vs.aiPkgView.tick(1200, st);
    snapSl("sidebar_left_intelligence_installing.png", vs, 460, 1000, 1200);
    CHECK(vs.aiPkgView.nextWakeupMs(1200, st, false) == 0);
    CHECK(vs.aiPkgView.nextWakeupMs(1200, st, true) ==
          std::numeric_limits<uint64_t>::max());
  }

  // 1d. Intelligence tab — Installed (version badge + Remove button)
  {
    lpkg::PackageState st;
    st.packageName = "logical-ai";
    st.status = lpkg::PackageStatus::Installed;
    st.installedVersion = "1.2.3-1.fc45";
    svc.packages.setSnapshotState("logical-ai", st);

    lbar::sl::SidebarLeftViewState vs;
    snapSl("sidebar_left_intelligence_installed.png", vs);
    CHECK(vs.aiPkgView.hitCount() > 0);
  }

  // 1e. Intelligence tab — Removing (loading indicator + Removing packages stage)
  {
    lpkg::PackageState st;
    st.packageName = "logical-ai";
    st.status = lpkg::PackageStatus::Installed;
    st.installedVersion = "1.2.3-1.fc45";
    st.activeAction = lpkg::PackageAction::Remove;
    st.progress.stage = lpkg::DnfStage::Removing;
    st.progress.stageText = "Removing packages";
    st.progress.currentItem = "logical-ai-1.2.3-1.fc45.x86_64";
    st.progress.completedItems = 1;
    st.progress.totalItems = 2;
    st.progress.stageProgress = 0.5;
    st.progress.overallProgress = 0.64;
    st.progress.recentLog = {
        "Transaction Summary:",
        "Removing:",
        "Running transaction",
        "[1/2] Removing logical-ai-1.2.3-1.fc45.x86_64",
    };
    svc.packages.setSnapshotState("logical-ai", st);

    lbar::sl::SidebarLeftViewState vs;
    vs.aiPkgView.tick(800, st);
    snapSl("sidebar_left_intelligence_removing.png", vs, 460, 1000, 800);
  }

  // 1f. Intelligence tab — Error banner + expanded DNF log
  {
    lpkg::PackageState st;
    st.packageName = "logical-ai";
    st.status = lpkg::PackageStatus::NotInstalled;
    st.lastError = "No matches found for \"logical-ai\".";
    st.progress.stage = lpkg::DnfStage::Failed;
    st.progress.recentLog = {
        "Updating and loading repositories:",
        "Repositories loaded.",
        "Failed to resolve the transaction:",
        "No matches found for \"logical-ai\".",
    };
    svc.packages.setSnapshotState("logical-ai", st);

    lbar::sl::SidebarLeftViewState vs;
    vs.aiPkgView.setShowDetailsLogForSnapshot(true);
    snapSl("sidebar_left_intelligence_error.png", vs);
  }

  // 2. Extended width (750px)
  {
    lpkg::PackageState st;
    st.packageName = "logical-ai";
    st.status = lpkg::PackageStatus::NotInstalled;
    svc.packages.setSnapshotState("logical-ai", st);

    lbar::sl::SidebarLeftViewState vs;
    vs.extended = true;
    snapSl("sidebar_left_extended.png", vs, 750, 1000);
  }

  // 3. Translator tab
  {
    svc.translator.setSnapshotState("auto", "ru",
                                    "Привет, мир! Панель отлично работает.",
                                    {"auto", "en", "ru", "de", "fr", "ja"});
    lbar::sl::SidebarLeftViewState vs;
    vs.activeTabIndex = 1;
    vs.transInput.setText("Hello, world! The bar works great.", true);
    snapSl("sidebar_left_translator.png", vs);
  }

  std::cout << "[PASS] testSidebarLeftSnapshots\n";
}

void testClockFontAndMidAnimations() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);
  const auto &ap = svc.cfg.appearance();

  // 1. Verify measureUiText(nullptr, ...) matches valid Painter* with zero
  // GLib/Pango criticals
  OffscreenCanvas tmp(220, 40);
  {
    lbar::Vec2 ruCr = lbar::ui::measureUiText(&tmp.painter, "ru",
                                              ap.fontFamily.main,
                                              ap.fontSize.small, 450);
    lbar::Vec2 ruNull = lbar::ui::measureUiText(
        nullptr, "ru", ap.fontFamily.main, ap.fontSize.small, 450);
    lbar::Vec2 usCr = lbar::ui::measureUiText(&tmp.painter, "us",
                                              ap.fontFamily.main,
                                              ap.fontSize.small, 450);
    lbar::Vec2 usNull = lbar::ui::measureUiText(
        nullptr, "us", ap.fontFamily.main, ap.fontSize.small, 450);
    CHECK(ruNull.x > 10.0 && std::abs(ruNull.x - ruCr.x) < 0.01);
    CHECK(usNull.x > 10.0 && std::abs(usNull.x - usCr.x) < 0.01);
  }
  // 2. Verify "01:28 • Sun, 20/12" width matches Qt (122px ± 3px) and generate
  // side-by-side crop
  double tw = lbar::ui::measureUiText(&tmp.painter, "01:28",
                                      ap.fontFamily.main, ap.fontSize.large,
                                      450)
                  .x;
  double bw = lbar::ui::measureUiText(&tmp.painter, "•", ap.fontFamily.main,
                                      ap.fontSize.small, 450)
                  .x;
  double dw = lbar::ui::measureUiText(&tmp.painter, "Sun, 20/12",
                                      ap.fontFamily.main, ap.fontSize.small,
                                      450)
                  .x;
  double totClockW = tw + 4.0 + bw + 4.0 + dw;
  std::cout << "[INFO] Clock measured width ('01:28 • Sun, 20/12'): "
            << totClockW << " (time=" << tw << ", sep=" << bw << ", date=" << dw
            << ")\n";

  lbar::Color bg = ap.colors.colLayer1;
  tmp.painter.fillRect(lbar::Rect{0, 0, 220, 40}, bg);
  double sx = (220.0 - totClockW) * 0.5;
  lbar::ui::UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.large;
  topts.weight = 450;
  topts.elideRight = false;
  lbar::ui::drawUiText(tmp.painter, "01:28", ap.colors.colOnLayer1,
                       lbar::Rect{sx, 0.0, tw + 2.0, 40.0}, topts);
  topts.sizePx = ap.fontSize.small;
  lbar::ui::drawUiText(tmp.painter, "•", ap.colors.colOnLayer1,
                       lbar::Rect{sx + tw + 4.0, 0.0, bw + 2.0, 40.0}, topts);
  lbar::ui::drawUiText(
      tmp.painter, "Sun, 20/12", ap.colors.colOnLayer1,
      lbar::Rect{sx + tw + 4.0 + bw + 4.0, 0.0, dw + 2.0, 40.0}, topts);

  auto measureBbox = [&](const OffscreenCanvas &s, int x0, int x1, int y0,
                         int y1) {
    int br = int(std::round(bg.r * 255.0));
    int bgr = int(std::round(bg.g * 255.0));
    int bb = int(std::round(bg.b * 255.0));
    int minx = x1, maxx = x0, miny = y1, maxy = y0;
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        uint32_t px = samplePx(s, x, y);
        int dr = std::abs(int((px >> 16) & 0xFF) - br);
        int dg = std::abs(int((px >> 8) & 0xFF) - bgr);
        int db = std::abs(int(px & 0xFF) - bb);
        if (std::max({dr, dg, db}) > 25) {
          minx = std::min(minx, x);
          maxx = std::max(maxx, x);
          miny = std::min(miny, y);
          maxy = std::max(maxy, y);
        }
      }
    }
    return std::array<int, 4>{minx, maxx, miny, maxy};
  };

  auto ourBox = measureBbox(tmp, 0, 220, 0, 40);
  int ourW = ourBox[1] - ourBox[0] + 1;
  int ourH = ourBox[3] - ourBox[2] + 1;
  std::cout << "[INFO] Ours clock inked bbox: w=" << ourW << " h=" << ourH
            << " x=[" << ourBox[0] << ".." << ourBox[1] << "] y=[" << ourBox[2]
            << ".." << ourBox[3] << "]\n";

  CHECK(std::abs(totClockW - 122.0) <= 3.0);

  // 2. Verify mid-animation renders for SidebarRight and SidebarLeft
  {
    OffscreenCanvas s1(460, 1000);
    OffscreenCanvas s2(460, 1000);
    lbar::sr::SidebarRightViewState vs1, vs2;
    vs1.bottomTab = 0;
    vs2.bottomTab = 1;
    vs2.railIndicatorIdx = 0.5;
    vs2.bottomTabFade = 0.5;
    vs2.bottomTabSlideY = 6.0;
    vs2.bottomHeightPx = 220.0;
    vs2.centerOpacity = 0.5;
    vs2.editModeFrac = 0.5;
    vs2.activeDialog = lbar::RightDialogKind::Wifi;
    vs2.renderedDialog = lbar::RightDialogKind::Wifi;
    vs2.dialogFrac = 0.5;

    lbar::sr::renderSidebarRight(s1.painter, svc, 460, 1000, vs1, 0);
    lbar::sr::renderSidebarRight(s2.painter, svc, 460, 1000, vs2, 0);
    CHECK(countOpaquePixels(s2) > 50000);
    CHECK(samplePx(s1, 230, 500) != samplePx(s2, 230, 500));
  }
  {
    OffscreenCanvas s1(760, 1000);
    lbar::sl::SidebarLeftViewState vs;
    vs.cardWidthPx = 605.0;
    vs.hasTabIndicator = true;
    vs.tabIndicatorRelX = 60.0;
    vs.tabIndicatorW = 140.0;
    vs.activeTabIndex = 1;
    vs.showLangDialog = true;
    vs.langDialogAnimating = true;
    vs.langDialogFrac = 0.5;
    lbar::sl::renderSidebarLeft(s1.painter, svc, 760, 1000, vs, 0);
    CHECK(countOpaquePixels(s1) > 50000);
    CHECK(vs.cardRect.w > 500.0 && vs.cardRect.w < 700.0);
  }

  // 3. Mid-animation keyboard layout switch (ru -> us) & presence-scaled
  // indicators
  {
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    anim.prevLayoutAbbr = "ru";
    anim.layoutSwitchFrac = 0.45;
    anim.layoutSwitchDir = 1;
    anim.sinkMutedPresence = 0.65;
    anim.sourceMutedPresence = 0.50;
    anim.notifPresence = 0.80;
    anim.notifBadgePresence = 0.80;
    anim.bluetoothPresence = 0.70;
    anim.recordingPresence = 0.60;
    auto xkb = svc.hyprland.xkb();
    xkb.currentLayoutCode = "us";
    xkb.currentLayoutName = "English (US)";
    svc.hyprland.setSnapshotState(
        svc.hyprland.monitors(), svc.hyprland.workspaces(),
        svc.hyprland.clients(), svc.hyprland.activeWindow(), xkb);
    renderBarSnap(svc, 1920, 63, anim, "bar_layout_anim.png");
  }

  std::cout << "[PASS] testClockFontAndMidAnimations\n";
}

void testSessionScreenSnapshot() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);
  const auto &ap = svc.cfg.appearance();

  const int W = 1920;
  const int H = 1080;
  lbar::session::SessionViewState vs;
  vs.focusedIdx = 0;
  vs.hoveredIdx = -1;
  vs.downloadRunning = true;
  vs.packageManagerRunning = false;
  vs.radii[0] = 60.0;
  for (int i = 1; i < lbar::session::kActionCount; ++i)
    vs.radii[i] = ap.rounding.verylarge;

  OffscreenCanvas surf(W, H);
  auto layout = lbar::session::renderSessionScreen(surf.painter, svc, W, H, vs);

  // Verify 4x2 grid of 120x120 buttons, horizontally centered
  double minX = 1e9, maxX = -1e9;
  for (int i = 0; i < lbar::session::kActionCount; ++i) {
    const auto &r = layout.buttonRects[i];
    CHECK(std::abs(r.w - 120.0) < 0.5 && std::abs(r.h - 120.0) < 0.5);
    minX = std::min(minX, r.x);
    maxX = std::max(maxX, r.x + r.w);
    if (i % 4 > 0)
      CHECK(r.x > layout.buttonRects[i - 1].x + layout.buttonRects[i - 1].w);
    if (i >= 4)
      CHECK(r.y > layout.buttonRects[i - 4].y + layout.buttonRects[i - 4].h);
  }
  CHECK(std::abs(((minX + maxX) * 0.5) - W * 0.5) < 1.5);
  CHECK(layout.subtitleRect.w > 40.0 && layout.subtitleRect.h > 25.0);

  // Button 0 is circular (corner pixel matches translucent bg, interior matches colPrimary)
  uint32_t bgPx = samplePx(surf, 10, 10);
  uint32_t cornerPx = samplePx(
      surf, static_cast<int>(layout.buttonRects[0].x + 2.0),
      static_cast<int>(layout.buttonRects[0].y + 2.0));
  uint32_t fillPx = samplePx(
      surf, static_cast<int>(layout.buttonRects[0].x + 22.0),
      static_cast<int>(layout.buttonRects[0].y + 60.0));
  CHECK(cornerPx == bgPx);
  assertMatchesColor(fillPx, ap.colors.colPrimary);

  saveSurface(surf, "session_screen.png");
  std::cout << "[PASS] testSessionScreenSnapshot\n";
}

void testQuickTileSpringSmoothness() {
  // Verify sub-millisecond SpringValue advances smoothly at 165 Hz / 240 Hz
  // without integer millisecond dt plateaus or premature snap jumps.
  lbar::SpringValue s{0.0};
  const double dt165 = 1000.0 / 165.0; // ~6.0606 ms
  const double dt240 = 1000.0 / 240.0; // ~4.1667 ms
  double t = 1000.25;
  s.animateTo(1.0, lbar::motion::effectsDefault(), t);
  double prev = s.value();
  for (int i = 1; i <= 12; ++i) {
    t += dt165;
    s.update(t);
    CHECK(s.value() > prev);
    prev = s.value();
  }
  CHECK(s.running());

  lbar::SpringValue s2{0.0};
  t = 5000.125;
  s2.animateTo(100.0, lbar::motion::pixelSpatialFast(), t);
  double prev2 = s2.value();
  double maxStep = 0.0;
  for (int i = 1; i <= 40; ++i) {
    t += dt240;
    s2.update(t);
    double step = std::abs(s2.value() - prev2);
    if (i > 1)
      CHECK(step > 0.0 || !s2.running());
    maxStep = std::max(maxStep, step);
    prev2 = s2.value();
  }
  CHECK(maxStep > 1.0);

  // Verify SymbolFontKey + drawSymbol renders smoothly across 101 FILL steps
  OffscreenCanvas surf(128, 128);
  for (int i = 0; i <= 100; ++i) {
    lbar::ui::drawSymbol(surf.painter, "wifi", 22.0, lbar::Color{1, 1, 1, 1},
                         64.0 + i * 0.01, 64.0, i / 100.0);
  }

  // Verify closing dialog (activeDialog == None, dialogFrac > 0.01) does NOT
  // register blocking dialog hit zones over SysSettings / Quick Tiles.
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);
  lbar::sr::SidebarRightViewState vs;
  vs.useLiveAnims = true;
  vs.activeDialog = lbar::RightDialogKind::None;
  vs.renderedDialog = lbar::RightDialogKind::Wifi;
  vs.dialogFrac = 0.5;
  OffscreenCanvas srSurf(460, 1000);
  lbar::sr::renderSidebarRight(srSurf.painter, svc, 460, 1000, vs, 0);
  bool foundSysSettings = false;
  for (const auto &h : vs.hits) {
    CHECK(h.kind != lbar::sr::SrHitKind::DialogScrim);
    CHECK(h.kind != lbar::sr::SrHitKind::DialogClose);
    if (h.kind == lbar::sr::SrHitKind::SysSettings)
      foundSysSettings = true;
  }
  CHECK(foundSysSettings);

  // Verify lastTileRects retains its bucket table across repeated frames.
  lbar::sr::SidebarRightViewState vs2;
  vs2.useLiveAnims = true;
  OffscreenCanvas srSurf2(460, 1000);
  for (int i = 0; i < 3; ++i) {
    lbar::sr::renderSidebarRight(srSurf2.painter, svc, 460, 1000, vs2, i * 16);
  }
  CHECK(!vs2.lastTileRects.empty());
  std::cout << "[PASS] testQuickTileSpringSmoothness\n";
}

void testLogicalSettingsLaunchAndSidebarClicks() {
  // 1. Non-existent executable reports failure without leaving zombies.
  std::string err;
  bool okMissing = lbar::ProcessRunner::spawnDetached(
      {"/nonexistent/logical-settings-missing-bin"}, &err);
  CHECK(!okMissing);
  CHECK(!err.empty());

  // 2. Valid short-lived command succeeds and leaves no zombie child.
  //    (GdkPixbuf/glycin may keep a live loader child, so WNOHANG can be 0.)
  std::string err2;
  bool okTrue = lbar::ProcessRunner::spawnDetached({"/bin/true"}, &err2);
  CHECK(okTrue);
  int st = 0;
  pid_t wr = waitpid(-1, &st, WNOHANG);
  if (wr > 0) {
    std::cerr << "Unexpected unreaped child pid=" << wr << "\n";
  }
  CHECK(wr == 0 || (wr == -1 && errno == ECHILD));

  // 3. Mock logical-settings.sock verifies "open" + "open app logical-bar"
  //    handoff across two separate connections (matching logical-settings IPC).
  std::string tmpDir =
      "/tmp/lbar-settings-test-" + std::to_string(getpid());
  fs::create_directories(tmpDir);
  std::string sockPath = tmpDir + "/logical-settings.sock";
  const char *prevXdg = std::getenv("XDG_RUNTIME_DIR");
  std::string savedXdg = prevXdg ? prevXdg : "";
  const char *prevHypr = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
  std::string savedHypr = prevHypr ? prevHypr : "";
  setenv("XDG_RUNTIME_DIR", tmpDir.c_str(), 1);
  unsetenv("HYPRLAND_INSTANCE_SIGNATURE");

  int listenFd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  CHECK(listenFd >= 0);
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  CHECK(sockPath.size() < sizeof(addr.sun_path));
  std::strncpy(addr.sun_path, sockPath.c_str(), sizeof(addr.sun_path) - 1);
  unlink(sockPath.c_str());
  CHECK(bind(listenFd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0);
  CHECK(listen(listenFd, 4) == 0);

  ltk::wayland::AppLoop wl;
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);
  lbar::sr::SidebarRight sr(wl, svc);
  // Click SysSettings while bottomExpanded is true: must collapse bottom widget
  // AND still launch logical-settings instead of swallowing the click.
  sr.viewState().bottomExpanded = true;
  OffscreenCanvas srSurf(460, 1000);
  lbar::sr::renderSidebarRight(srSurf.painter, svc, 460, 1000, sr.viewState(),
                               0);
  lbar::Rect settingsHit{};
  for (const auto &h : sr.viewState().hits) {
    if (h.kind == lbar::sr::SrHitKind::SysSettings)
      settingsHit = h.rect;
  }
  CHECK(settingsHit.h >= 39.5);
  CHECK(!sr.viewState().bottomCardRect.contains(
      settingsHit.x + settingsHit.w * 0.5,
      settingsHit.y + settingsHit.h * 0.5));
  double sx = settingsHit.x + settingsHit.w * 0.5;
  double sy = settingsHit.y + settingsHit.h * 0.5;
  sr.simulatePointerButton(272 /* BTN_LEFT */, true, sx, sy);
  sr.simulatePointerButton(272 /* BTN_LEFT */, false, sx, sy);
  CHECK(!sr.viewState().bottomExpanded);

  std::vector<std::string> received;
  for (int attempt = 0; attempt < 100 && received.size() < 2; ++attempt) {
    pollfd pfd{listenFd, POLLIN, 0};
    if (poll(&pfd, 1, 20) > 0 && (pfd.revents & POLLIN)) {
      int cfd = accept(listenFd, nullptr, nullptr);
      if (cfd >= 0) {
        char buf[256]{};
        ssize_t n = read(cfd, buf, sizeof(buf) - 1);
        close(cfd);
        if (n > 0) {
          std::string s(buf, static_cast<size_t>(n));
          while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
          received.push_back(std::move(s));
        }
      }
    }
  }
  close(listenFd);
  unlink(sockPath.c_str());
  fs::remove_all(tmpDir);
  if (!savedXdg.empty())
    setenv("XDG_RUNTIME_DIR", savedXdg.c_str(), 1);
  else
    unsetenv("XDG_RUNTIME_DIR");
  if (!savedHypr.empty())
    setenv("HYPRLAND_INSTANCE_SIGNATURE", savedHypr.c_str(), 1);

  CHECK(received.size() == 2);
  CHECK(received[0] == "open");
  CHECK(received[1] == "open app logical-bar");
  std::cout << "[PASS] testLogicalSettingsLaunchAndSidebarClicks\n";
}

void testAsyncMediaAndSpectrum() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);

  // Verify spectrum stop() never stalls and parseCavaLine handles chunks cleanly.
  CHECK(svc.spectrum.parseCavaLineForTest("100;500;900;"));
  svc.spectrum.stop();

  // Create a temporary 64x64 cover PNG and verify file:// loading is async.
  std::string pngPath =
      "/tmp/lbar-test-cover-" + std::to_string(getpid()) + ".png";
  {
    OffscreenCanvas tmp(64, 64);
    tmp.painter.fillRect(lbar::Rect{0, 0, 64, 64},
                         lbar::Color{0.25, 0.55, 0.85, 1.0});
    CHECK(tmp.painter.savePng(pngPath));
  }

  // Verify MPRIS snapshot & state recompute + async file:// cover art decode.
  lbar::MprisState p{};
  p.hasPlayer = true;
  p.isPlaying = true;
  p.canSeek = true;
  p.dbusName = "org.mpris.MediaPlayer2.test";
  p.identity = "Test Player";
  p.trackTitle = "Smooth Track";
  p.trackArtist = "Artist";
  p.artUrl = "file://" + pngPath;
  p.positionSec = 12.0;
  p.lengthSec = 180.0;
  svc.mpris.setSnapshotPlayers({p});
  CHECK(svc.mpris.state().trackTitle == "Smooth Track");

  ltk::wayland::AppLoop wl;
  lbar::media::MediaControls mc(wl, svc);
  mc.preloadArtForPlayers();
  CHECK(mc.viewState().artCache.empty());

  int runnerFd = svc.runner.wakeupFd();
  CHECK(runnerFd >= 0);
  for (int attempt = 0; attempt < 100 && mc.viewState().artCache.empty();
       ++attempt) {
    pollfd pfd{runnerFd, POLLIN, 0};
    if (poll(&pfd, 1, 20) > 0 && (pfd.revents & POLLIN)) {
      svc.runner.processCompleted();
    }
  }
  auto ait = mc.viewState().artCache.find(p.artUrl);
  CHECK(ait != mc.viewState().artCache.end());
  CHECK(ait->second.loaded);
  CHECK(ait->second.art.valid());
  CHECK(ait->second.blurred.valid());

  auto &pa = mc.viewState().playerAnims[p.dbusName];
  pa.initialized = true;
  pa.displayBands.assign(lbar::AudioSpectrumService::kNumBands, 0.5);
  OffscreenCanvas surf(440, 160);
  lbar::media::renderMediaControls(surf.painter, svc, 440, 160, mc.viewState(),
                                   1000);
  unlink(pngPath.c_str());

  // Verify HyprlandService default & pointer construction + icon clearCaches.
  lbar::HyprlandService hypr(&svc.runner);
  CHECK(hypr.eventFd() == -1);
  svc.icons.clearCaches();
  std::cout << "[PASS] testAsyncMediaAndSpectrum\n";
}

void testNotificationClearPersistence() {
  namespace fs = std::filesystem;
  const char *origXdg = std::getenv("XDG_CACHE_HOME");
  std::string savedXdg = origXdg ? origXdg : "";
  bool hadXdg = (origXdg != nullptr);

  fs::path tmpRoot =
      fs::temp_directory_path() /
      ("lbar_notif_test_" + std::to_string(getpid()));
  std::error_code ec;
  fs::remove_all(tmpRoot, ec);
  fs::create_directories(tmpRoot / "notifications", ec);
  setenv("XDG_CACHE_HOME", tmpRoot.c_str(), 1);

  fs::path notifFile = tmpRoot / "notifications" / "notifications.json";
  auto writeJson = [&](const std::string &content) {
    std::ofstream out(notifFile);
    out << content;
    out.flush();
    CHECK(out.good());
  };

  {
    lbar::NotificationService ns;
    // 1. Add initial notifications
    writeJson(R"([
      {"notificationId": 1, "appName": "AppA", "summary": "First", "body": "Body 1", "time": 1000},
      {"notificationId": 2, "appName": "AppB", "summary": "Second", "body": "Body 2", "time": 2000}
    ])");
    ns.reload();
    CHECK(ns.list().size() == 2);

    // 2. Clear all
    ns.discardAll();
    CHECK(ns.list().empty());
    CHECK(ns.unread() == 0);

    // 3. Simulate external writer appending 1 new notification to its stale history
    writeJson(R"([
      {"notificationId": 1, "appName": "AppA", "summary": "First", "body": "Body 1", "time": 1000},
      {"notificationId": 2, "appName": "AppB", "summary": "Second", "body": "Body 2", "time": 2000},
      {"notificationId": 3, "appName": "AppC", "summary": "Third", "body": "Body 3", "time": 3000}
    ])");
    ns.reload();
    CHECK(ns.list().size() == 1);
    CHECK(ns.list()[0].id == 3);
    CHECK(ns.list()[0].summary == "Third");

    // Verify notifications.json on disk was also cleaned to only the 1 new notification
    std::ifstream in(notifFile);
    std::string diskContent((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
    CHECK(diskContent.find("First") == std::string::npos);
    CHECK(diskContent.find("Second") == std::string::npos);
    CHECK(diskContent.find("Third") != std::string::npos);
  }

  // 4. Verify persistence across NotificationService restart
  {
    lbar::NotificationService ns2;
    writeJson(R"([
      {"notificationId": 1, "appName": "AppA", "summary": "First", "body": "Body 1", "time": 1000},
      {"notificationId": 2, "appName": "AppB", "summary": "Second", "body": "Body 2", "time": 2000},
      {"notificationId": 3, "appName": "AppC", "summary": "Third", "body": "Body 3", "time": 3000}
    ])");
    ns2.reload();
    CHECK(ns2.list().size() == 1);
    CHECK(ns2.list()[0].id == 3);

    // Also verify single discard stays gone across stale rewrite
    ns2.discard(3);
    CHECK(ns2.list().empty());
    writeJson(R"([
      {"notificationId": 3, "appName": "AppC", "summary": "Third", "body": "Body 3", "time": 3000},
      {"notificationId": 4, "appName": "AppD", "summary": "Fourth", "body": "Body 4", "time": 4000}
    ])");
    ns2.reload();
    CHECK(ns2.list().size() == 1);
    CHECK(ns2.list()[0].id == 4);
  }

  if (hadXdg)
    setenv("XDG_CACHE_HOME", savedXdg.c_str(), 1);
  else
    unsetenv("XDG_CACHE_HOME");
  fs::remove_all(tmpRoot, ec);
  std::cout << "[PASS] testNotificationClearPersistence\n";
}

void testSidebarRightNotificationInteractions() {
  namespace fs = std::filesystem;
  const char *origCache = std::getenv("XDG_CACHE_HOME");
  bool hadCache = (origCache != nullptr);
  std::string savedCache = hadCache ? origCache : "";
  std::string tmpRoot =
      "/tmp/lbar_test_sr_notif_int_" + std::to_string(getpid());
  std::error_code ec;
  fs::remove_all(tmpRoot, ec);
  fs::create_directories(tmpRoot, ec);
  setenv("XDG_CACHE_HOME", tmpRoot.c_str(), 1);

  std::string thumbPath = tmpRoot + "/thumb.png";
  {
    OffscreenCanvas ts(64, 64);
    ts.painter.fillRect(lbar::Rect{0, 0, 64, 64},
                        lbar::Color{0.2, 0.65, 0.9, 1.0});
    CHECK(ts.painter.savePng(thumbPath));
  }

  {
    ltk::wayland::AppLoop wl;
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    auto &cfg = svc.cfg.mutableConfig();
    cfg.quickTogglesStyle = "android";
    cfg.androidToggleColumns = 5;
    cfg.androidToggles = {
        {"network", 2}, {"bluetooth", 2}, {"idleInhibitor", 1},
    };

    std::tm nowTm = svc.state.currentLocalTime();
    int64_t nowMs = static_cast<int64_t>(std::mktime(&nowTm)) * 1000LL;
    svc.notifications.setSnapshotState(
        {
            {101,
             "AliExpress",
             "",
             "Year in Review",
             "First line of a longer notification body that should wrap "
             "cleanly across multiple lines when expanded inside the group "
             "card and stay legible without clipping controls.",
             "Normal",
             nowMs - 4 * 3600LL * 1000LL,
             {{"reply", "Reply"}, {"mark-read", "Mark read"}},
             thumbPath},
            {102,
             "AliExpress",
             "",
             "Price drop alert",
             "RGB LED strip lights are now discounted with a coupon inside.",
             "Normal",
             nowMs - 12 * 3600LL * 1000LL,
             {},
             ""},
            {103,
             "AliExpress",
             "",
             "Special coupon",
             "Bonus voucher waiting for checkout today before midnight.",
             "Normal",
             nowMs - 20 * 3600LL * 1000LL,
             {},
             ""},
            {201,
             "Gmail",
             "",
             "Reddit",
             "Yet another dynamic island for Hyprland is trending.",
             "Normal",
             nowMs - 6 * 3600LL * 1000LL,
             {},
             ""},
            {202,
             "Gmail",
             "",
             "Digest",
             "Weekly project updates and unread threads summary.",
             "Normal",
             nowMs - 8 * 3600LL * 1000LL,
             {},
             ""},
            {301,
             "Notes",
             "",
             "Sync complete",
             "Line one of a multi-line single notification body.\n"
             "Line two adds extra height to verify layout.\n"
             "Line three ensures action buttons remain strictly unclipped "
             "inside the expanded single-item notification card.",
             "Normal",
             nowMs - 2 * 3600LL * 1000LL,
             {{"open", "Open"}},
             thumbPath},
            {401,
             "System",
             "",
             "Battery Saver",
             "Switched to balanced power profile.",
             "Low",
             nowMs - 15 * 60LL * 1000LL,
             {},
             ""},
        },
        7, false);

    lbar::sr::SidebarRight sr(wl, svc);
    auto &vs = sr.viewState();
    vs.bottomCollapsed = true;

    auto renderOnce = [&]() {
      OffscreenCanvas s(460, 1000);
      lbar::sr::renderSidebarRight(s.painter, svc, 460, 1000, vs, 1000);
    };
    auto rectContainsRect = [](const lbar::Rect &outer,
                               const lbar::Rect &inner) {
      return inner.x >= outer.x - 0.5 && inner.y >= outer.y - 0.5 &&
             inner.x + inner.w <= outer.x + outer.w + 0.5 &&
             inner.y + inner.h <= outer.y + outer.h + 0.5;
    };
    auto findHit = [&](lbar::sr::SrHitKind kind, const std::string &str = "",
                       int idx = -999) -> lbar::sr::SrHitZone {
      for (int i = static_cast<int>(vs.hits.size()) - 1; i >= 0; --i) {
        const auto &h = vs.hits[i];
        if (h.kind != kind)
          continue;
        if (!str.empty() && h.strData != str)
          continue;
        if (idx != -999 && h.index != idx)
          continue;
        return h;
      }
      return {};
    };
    auto clickRect = [&](const lbar::Rect &r) {
      double cx = r.x + r.w * 0.5;
      double cy = r.y + r.h * 0.5;
      sr.simulatePointerButton(272 /* BTN_LEFT */, true, cx, cy);
      sr.simulatePointerButton(272 /* BTN_LEFT */, false, cx, cy);
    };

    renderOnce();

    // Verify split quick tile ToggleIcon is hit inside left icon box and ToggleTile on right half
    auto netTile = vs.lastTileRects.find("network");
    CHECK(netTile != vs.lastTileRects.end());
    auto iconHit = lbar::sr::hitTestSidebarRight(
        vs, netTile->second.x + 28.0, netTile->second.y + 28.0);
    CHECK(iconHit.kind == lbar::sr::SrHitKind::ToggleIcon);
    CHECK(iconHit.strData == "network");
    auto bodyHit = lbar::sr::hitTestSidebarRight(
        vs, netTile->second.x + netTile->second.w - 20.0,
        netTile->second.y + 28.0);
    CHECK(bodyHit.kind == lbar::sr::SrHitKind::ToggleTile);
    CHECK(bodyHit.strData == "network");

    // Verify footer buttons exist strictly below notifListRect
    auto clrH = findHit(lbar::sr::SrHitKind::NotifClear);
    auto dndH = findHit(lbar::sr::SrHitKind::NotifDnd);
    CHECK(clrH.kind == lbar::sr::SrHitKind::NotifClear);
    CHECK(dndH.kind == lbar::sr::SrHitKind::NotifDnd);
    CHECK(clrH.rect.y >= vs.notifListRect.y + vs.notifListRect.h);
    CHECK(dndH.rect.y >= vs.notifListRect.y + vs.notifListRect.h);

    // Verify group expand pills exist for AliExpress, Gmail, Notes, System
    auto aliExp = findHit(lbar::sr::SrHitKind::NotifGroupExpand, "AliExpress");
    auto aliCardCol =
        findHit(lbar::sr::SrHitKind::NotifGroupCard, "AliExpress");
    CHECK(aliExp.kind == lbar::sr::SrHitKind::NotifGroupExpand);
    CHECK(aliCardCol.kind == lbar::sr::SrHitKind::NotifGroupCard);
    CHECK(findHit(lbar::sr::SrHitKind::NotifGroupExpand, "Gmail").kind ==
          lbar::sr::SrHitKind::NotifGroupExpand);
    CHECK(findHit(lbar::sr::SrHitKind::NotifGroupExpand, "Notes").kind ==
          lbar::sr::SrHitKind::NotifGroupExpand);
    CHECK(findHit(lbar::sr::SrHitKind::NotifGroupExpand, "System").kind ==
          lbar::sr::SrHitKind::NotifGroupExpand);

    // Clicking AliExpress expand pill flips state and increases card height
    clickRect(aliExp.rect);
    CHECK(vs.notifGroupExpanded["AliExpress"]);
    renderOnce();
    auto aliCardExp =
        findHit(lbar::sr::SrHitKind::NotifGroupCard, "AliExpress");
    CHECK(aliCardExp.rect.h > aliCardCol.rect.h + 40.0);

    // Inner controls for item 101 must exist strictly inside list & AliExpress card
    // (no action pills or standalone copy-icon column)
    auto item101Exp =
        findHit(lbar::sr::SrHitKind::NotifItemExpand, "", 101);
    auto item101Close = findHit(lbar::sr::SrHitKind::NotifClose, "", 101);
    auto item101Act =
        findHit(lbar::sr::SrHitKind::NotifAction, "reply", 101);
    auto item101Copy = findHit(lbar::sr::SrHitKind::NotifCopy, "", 101);
    CHECK(item101Exp.kind == lbar::sr::SrHitKind::NotifItemExpand);
    CHECK(item101Close.kind == lbar::sr::SrHitKind::NotifClose);
    CHECK(item101Act.kind == lbar::sr::SrHitKind::None);
    CHECK(item101Copy.kind == lbar::sr::SrHitKind::None);
    CHECK(rectContainsRect(vs.notifListRect, item101Exp.rect));
    CHECK(rectContainsRect(aliCardExp.rect, item101Exp.rect));
    CHECK(rectContainsRect(aliCardExp.rect, item101Close.rect));

    // Clicking inner item expand toggles item 101 WITHOUT collapsing AliExpress
    // and reveals its clean M3 text action button ("Reply").
    double cardHBeforeItem = aliCardExp.rect.h;
    clickRect(item101Exp.rect);
    CHECK(vs.notifGroupExpanded["AliExpress"]);
    CHECK(vs.notifItemExpanded[101]);
    renderOnce();
    auto aliCardItemExp =
        findHit(lbar::sr::SrHitKind::NotifGroupCard, "AliExpress");
    CHECK(aliCardItemExp.rect.h >= cardHBeforeItem);
    CHECK(findHit(lbar::sr::SrHitKind::NotifAction, "reply", 101).kind ==
          lbar::sr::SrHitKind::NotifAction);
    // Every expanded group item keeps its expand chevron unconditionally
    CHECK(findHit(lbar::sr::SrHitKind::NotifItemExpand, "", 102).kind ==
          lbar::sr::SrHitKind::NotifItemExpand);

    // Scroll test: every notification hit stays clipped to notifListRect and shifts by scrollY
    double aliExpYBeforeScroll =
        findHit(lbar::sr::SrHitKind::NotifGroupExpand, "AliExpress").rect.y;
    if (vs.notifMaxScroll > 10.0) {
      vs.notifScrollY = 20.0;
      renderOnce();
      auto aliExpScrolled =
          findHit(lbar::sr::SrHitKind::NotifGroupExpand, "AliExpress");
      if (aliExpScrolled.kind == lbar::sr::SrHitKind::NotifGroupExpand) {
        CHECK(std::abs((aliExpYBeforeScroll - 20.0) - aliExpScrolled.rect.y) <
              1.0);
      }
      for (const auto &h : vs.hits) {
        if (h.kind == lbar::sr::SrHitKind::NotifGroupCard ||
            h.kind == lbar::sr::SrHitKind::NotifGroupExpand ||
            h.kind == lbar::sr::SrHitKind::NotifItemExpand ||
            h.kind == lbar::sr::SrHitKind::NotifClose ||
            h.kind == lbar::sr::SrHitKind::NotifAction ||
            h.kind == lbar::sr::SrHitKind::NotifCopy) {
          CHECK(rectContainsRect(vs.notifListRect, h.rect));
        }
      }
      vs.notifScrollY = 0.0;
      renderOnce();
    }

    // Clicking NotifClose dismisses item 101 while keeping item 102 and 103
    item101Close = findHit(lbar::sr::SrHitKind::NotifClose, "", 101);
    CHECK(item101Close.kind == lbar::sr::SrHitKind::NotifClose);
    clickRect(item101Close.rect);
    renderOnce();
    CHECK(svc.notifications.list().size() == 6);

    // Clicking NotifClose dismisses item 102 while keeping item 103
    auto item102Close = findHit(lbar::sr::SrHitKind::NotifClose, "", 102);
    CHECK(item102Close.kind == lbar::sr::SrHitKind::NotifClose);
    clickRect(item102Close.rect);
    renderOnce();
    CHECK(svc.notifications.list().size() == 5);
    bool found103 = false;
    for (const auto &n : svc.notifications.list()) {
      if (n.id == 103)
        found103 = true;
    }
    CHECK(found103);

    // Clicking group card toggles expansion (Gmail: expand then collapse)
    auto gmailCard = findHit(lbar::sr::SrHitKind::NotifGroupCard, "Gmail");
    CHECK(gmailCard.kind == lbar::sr::SrHitKind::NotifGroupCard);
    double gmailColH = gmailCard.rect.h;
    clickRect(gmailCard.rect);
    CHECK(vs.notifGroupExpanded["Gmail"]);
    renderOnce();
    auto gmailCardExp = findHit(lbar::sr::SrHitKind::NotifGroupCard, "Gmail");
    CHECK(gmailCardExp.rect.h > gmailColH + 20.0);
    auto gmailExpBtn =
        findHit(lbar::sr::SrHitKind::NotifGroupExpand, "Gmail");
    clickRect(gmailExpBtn.rect);
    CHECK(!vs.notifGroupExpanded["Gmail"]);
    renderOnce();
    CHECK(std::abs(findHit(lbar::sr::SrHitKind::NotifGroupCard, "Gmail")
                       .rect.h -
                   gmailColH) < 1.0);

    // Expand single-item multi-line Notes notification and verify unclipped header close control
    auto notesExp = findHit(lbar::sr::SrHitKind::NotifGroupExpand, "Notes");
    CHECK(notesExp.kind == lbar::sr::SrHitKind::NotifGroupExpand);
    clickRect(notesExp.rect);
    CHECK(vs.notifGroupExpanded["Notes"]);
    renderOnce();
    auto notesCardExp = findHit(lbar::sr::SrHitKind::NotifGroupCard, "Notes");
    auto notesAct = findHit(lbar::sr::SrHitKind::NotifAction, "open", 301);
    auto notesCopy = findHit(lbar::sr::SrHitKind::NotifCopy, "", 301);
    auto notesClose = findHit(lbar::sr::SrHitKind::NotifClose, "", 301);
    CHECK(notesAct.kind == lbar::sr::SrHitKind::NotifAction);
    CHECK(notesCopy.kind == lbar::sr::SrHitKind::None);
    CHECK(notesClose.kind == lbar::sr::SrHitKind::NotifClose);
    CHECK(rectContainsRect(notesCardExp.rect, notesAct.rect));
    CHECK(rectContainsRect(notesCardExp.rect, notesClose.rect));

    // Clicking DND toggles silent state false -> true -> false
    CHECK(!svc.notifications.silent());
    dndH = findHit(lbar::sr::SrHitKind::NotifDnd);
    clickRect(dndH.rect);
    CHECK(svc.notifications.silent());
    renderOnce();
    dndH = findHit(lbar::sr::SrHitKind::NotifDnd);
    clickRect(dndH.rect);
    CHECK(!svc.notifications.silent());
    renderOnce();

    // Clicking Clear all clears all notifications
    clrH = findHit(lbar::sr::SrHitKind::NotifClear);
    clickRect(clrH.rect);
    CHECK(svc.notifications.list().empty());
  }

  if (hadCache)
    setenv("XDG_CACHE_HOME", savedCache.c_str(), 1);
  else
    unsetenv("XDG_CACHE_HOME");
  fs::remove_all(tmpRoot, ec);
  std::cout << "[PASS] testSidebarRightNotificationInteractions\n";
}

void testFullscreenMaximizeLogic() {
  CHECK(!lbar::HyprlandService::isTrueFullscreenMode(0));
  CHECK(!lbar::HyprlandService::isTrueFullscreenMode(1));
  CHECK(lbar::HyprlandService::isTrueFullscreenMode(2));
  CHECK(lbar::HyprlandService::isTrueFullscreenMode(3));

  lbar::HyprlandService hypr;
  std::vector<lbar::HyprMonitorInfo> mons = {
      {0, "DP-1", 1, "", 0, 0, 1920, 1080, 1.0}};
  std::vector<lbar::HyprClientInfo> cls = {
      {"0x1", "kitty", "kitty", "max", 1, 0, 1920, 1080, 1, 100, true, false},
      {"0x2", "mpv", "mpv", "fs", 2, 0, 1920, 1080, 2, 101, true, false},
      {"0x3", "mpv", "mpv", "both", 3, 0, 1920, 1080, 3, 102, true, false},
      {"0x4", "mpv", "mpv", "unmapped", 4, 0, 1920, 1080, 2, 103, false, false},
      {"0x5", "mpv", "mpv", "hidden", 5, 0, 1920, 1080, 2, 104, true, true},
  };
  hypr.setSnapshotState(mons, {}, cls, {}, {});
  CHECK(!hypr.monitorHasFullscreen("DP-1")); // workspace 1: Maximize (1)

  mons[0].activeWorkspaceId = 2;
  hypr.setSnapshotState(mons, {}, cls, {}, {});
  CHECK(hypr.monitorHasFullscreen("DP-1")); // workspace 2: True fullscreen (2)

  mons[0].activeWorkspaceId = 3;
  hypr.setSnapshotState(mons, {}, cls, {}, {});
  CHECK(hypr.monitorHasFullscreen("DP-1")); // workspace 3: Max + fullscreen (3)

  mons[0].activeWorkspaceId = 4;
  hypr.setSnapshotState(mons, {}, cls, {}, {});
  CHECK(!hypr.monitorHasFullscreen("DP-1")); // workspace 4: unmapped

  mons[0].activeWorkspaceId = 5;
  hypr.setSnapshotState(mons, {}, cls, {}, {});
  CHECK(!hypr.monitorHasFullscreen("DP-1")); // workspace 5: hidden

  // Switching back to maximized workspace clears fullscreen immediately
  mons[0].activeWorkspaceId = 1;
  hypr.setSnapshotState(mons, {}, cls, {}, {});
  CHECK(!hypr.monitorHasFullscreen("DP-1"));

  // External hide overrides hover/mustShow, fullscreen, and autoHide orthogonally
  CHECK(lbar::bar::BarWindow::computeHiddenState(true, false, false, true, false));
  CHECK(lbar::bar::BarWindow::computeHiddenState(true, false, false, true, true));
  CHECK(lbar::bar::BarWindow::computeHiddenState(true, true, false, false, true));
  // Clearing external hide restores exact prior visibility state
  CHECK(!lbar::bar::BarWindow::computeHiddenState(false, false, false, true, false));
  CHECK(lbar::bar::BarWindow::computeHiddenState(false, false, true, true, false));
  CHECK(!lbar::bar::BarWindow::computeHiddenState(false, false, true, true, true));
  CHECK(lbar::bar::BarWindow::computeHiddenState(false, true, false, false, false));
  CHECK(!lbar::bar::BarWindow::computeHiddenState(false, true, false, false, true));

  // OVERLAY elevation/restoration with wlr-layer-shell version guard
  {
    bool elev = false;
    CHECK(lbar::bar::BarWindow::computeExternalLayer(
              ltk::wayland::Layer::Top, true, false, elev, 2) ==
          ltk::wayland::Layer::Overlay);
    CHECK(elev);
    CHECK(lbar::bar::BarWindow::computeExternalLayer(
              ltk::wayland::Layer::Top, false, true, elev, 2) ==
          ltk::wayland::Layer::Overlay);
    CHECK(elev);
    CHECK(lbar::bar::BarWindow::computeExternalLayer(
              ltk::wayland::Layer::Top, false, false, elev, 2) ==
          ltk::wayland::Layer::Top);
    CHECK(!elev);

    elev = false;
    CHECK(lbar::bar::BarWindow::computeExternalLayer(
              ltk::wayland::Layer::Top, true, false, elev, 1) ==
          ltk::wayland::Layer::Top);
    CHECK(!elev);

    elev = false;
    CHECK(lbar::bar::BarWindow::computeExternalLayer(
              ltk::wayland::Layer::Overlay, true, false, elev, 4) ==
          ltk::wayland::Layer::Overlay);
    CHECK(elev);
    CHECK(lbar::bar::BarWindow::computeExternalLayer(
              ltk::wayland::Layer::Overlay, false, true, elev, 4) ==
          ltk::wayland::Layer::Overlay);
    CHECK(elev);
    CHECK(lbar::bar::BarWindow::computeExternalLayer(
              ltk::wayland::Layer::Overlay, false, false, elev, 4) ==
          ltk::wayland::Layer::Overlay);
    CHECK(!elev);
  }

  std::cout << "[PASS] testFullscreenMaximizeLogic\n";
}

} // namespace

int main() {
  testCoreHelpers();
  testFullscreenMaximizeLogic();
  testLogicalPkgEngine();
  testBarSnapshotsAndRefCompare();
  testPopupSnapshots();
  testSidebarRightSnapshots();
  testSidebarLeftSnapshots();
  testOsdAndMediaSnapshots();
  testClockFontAndMidAnimations();
  testSessionScreenSnapshot();
  testQuickTileSpringSmoothness();
  testLogicalSettingsLaunchAndSidebarClicks();
  testAsyncMediaAndSpectrum();
  testNotificationClearPersistence();
  testSidebarRightNotificationInteractions();
  lbar::ui::clearPrimitiveCaches();
  std::cout << "ALL TESTS PASSED\n";
  return 0;
}
