Guidelines and technical context for AI agents working on this repository.

## Project Overview

`logical-notifications` is a standalone C++20 Wayland notification daemon (`org.freedesktop.Notifications` v1.2) for Linux/Wayland (Hyprland), built on the `logical-ui` stack and replicating the exact Android / Material 3 notification design from `logical-bar` (`SidebarRight`):

- **Windowing / Shell:** Wayland + `wlr-layer-shell-unstable-v1` (overlay layer, namespace `logical-notifications`)
- **D-Bus Service:** `org.freedesktop.Notifications` on the session bus (`/org/freedesktop/Notifications`)
- **Rendering:** Cairo + PangoCairo via `logical-ui` (`liblogical-ui.so.1`, v1.0.0)
- **Targets:** `logical_notifications_core` (static lib — pure state/logic + rendering helpers), `logical-notifications` (daemon binary), `logical-notifications-tests` (unit tests + visual snapshots in `build/snapshots/`)

All UI rendering, D-Bus handling, config watching, and Wayland event dispatch run on a **single thread** via `poll()` (no background threads touching Cairo/Pango/`lui` or D-Bus).

## Repository Layout

- `src/store/` — Pure C++20 notification state machine (`NotificationStore`): monotonic IDs, `replaces_id`, grouping by `app_name`, expand/collapse state, expiry timers, hover pause/resume, markup sanitization, and ring-buffer history. Zero Wayland/D-Bus/Cairo/`lui` dependencies so it is fully unit-testable headless.
- `src/dbus/` — `org.freedesktop.Notifications` v1.2 server (`GetCapabilities`, `GetServerInformation`, `Notify`, `CloseNotification`, signals `NotificationClosed` and `ActionInvoked`, defensive `hints` parsing including premultiplied `image-data` / `icon_data` and `image-path`).
- `src/ui/` — Notification card/group layout & rendering (`NotificationRenderer`), shared `LayoutResult` geometry (single source of truth for both rendering and hit-testing), local `ui::` text/symbol/hover wrappers and primitives ported from `logical-bar` (`BarPrimitives` subset).
- `src/wayland/` — `wl_display`, `zwlr_layer_shell_v1`, double-buffered `wl_shm`, HiDPI `buffer_scale`, pointer input, dynamic `wl_surface_set_input_region`, and frame-paced slide animations.
- `src/core/` — Config & color scheme watching (`inotify`), `AppearancePalette` (synced with `~/.config/logical/colors.json`), icon resolution (`IconTheme`), and optional CLI/IPC control.
- `tests/` — Unit tests for `NotificationStore` / markup / grouping / expiry and headless Cairo snapshot tests rendering into `build/snapshots/`.

## Build, Test, and Verification

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -V
```

Always build cleanly with zero errors/warnings in modified files and run ctest after making changes.
Snapshot tests render into build/snapshots/ (single notification, critical urgency, action buttons, markup/wrapping, collapsed group with count/chevron pill, expanded group, hover states). Always inspect visual output when modifying rendering or layout.
Architecture & Runtime Invariants
Event Loop (Single-Threaded poll())
Never spawn worker threads for D-Bus or rendering; never call sleep() or blocking wl_display_dispatch() in the main loop.
Multiplex Wayland fd, D-Bus fd, inotify fd, and next timer deadline (min(nextExpiryMs, nextAnimFrameMs, dbusTimeoutMs), or -1 when idle) in one poll() loop using the standard wl_display_prepare_read() / wl_display_flush() / wl_display_read_events() / wl_display_cancel_read() pattern.
Exit cleanly on POLLERR/POLLHUP on the Wayland fd and on SIGINT/SIGTERM.
Wayland Surface, Input Region & Animations
Namespace: Always use logical-notifications (never quickshell: artifacts).
Zero click-blocking when idle: When no popups are active (and slide-out animations have finished), detach the surface buffer (wl_surface_attach(surface, nullptr, 0, 0) + wl_surface_commit) and apply an empty wl_region as the input region.
Exact input region when visible: Restrict wl_surface_set_input_region strictly to the union of active notification card rectangles (excluding transparent margins/gaps).
Single source of truth for hit-testing: Compute a LayoutResult containing all card, close button, group expand/collapse pill, and action button rects (including current horizontal slide offsets) and feed that exact struct to both the Cairo/lui renderer and pointer hover/click handlers.
Animations: Horizontal slide-in / slide-out at fixed card width. Drive frame ticks only while animations are active; idle CPU usage must be 0%.
Visual parity with logical-bar:
Preserve distinct vertical paddings for single-item vs. grouped notifications (never let items look glued together).
Use the compact, darker count/chevron pill style for grouped notifications.
Use theme palette tokens (onSurface, onSurfaceVariant, surface containers, urgency accents) and weights 500–600. Never hardcode #fff, #ffffff, or arbitrary RGB grays.
D-Bus Spec Safety (org.freedesktop.Notifications v1.2)
Notify signature: (susssasa{sv}i) -> u; CloseNotification: (u) -> (); NotificationClosed: (uu); ActionInvoked: (us).
Parse hints (a{sv}) defensively: skip unknown keys or unexpected variant types without failing the call.
Validate image-data / icon_data (iiibiiay) dimensions and buffer bounds (width/height in 1..4096, data.size() >= height * rowstride) and convert pixels to premultiplied alpha CAIRO_FORMAT_ARGB32.
Respect expire_timeout (0 = persistent, < 0 = default by urgency, > 0 = explicit ms), pause remaining timer on pointer hover, and resume on leave.
Using logical-ui (lui namespace)

Single include: #include <logical-ui/LogicalUI.hpp>. Immediate-mode drawing toolkit (does not manage windows, input, or clocks). Check logical-ui headers and examples/ before using any unfamiliar symbol — never guess lui:: APIs.

Core Rules & Gotchas
Always call theme.recomputeColors(...) after creating a lui::Theme or modifying theme.m3; otherwise theme.colors.* are all transparent.
Thread safety: Single-threaded only (render thread). Pango/Cairo caches are global and unlocked.
Coordinates & time: Logical pixels (double); monotonic milliseconds (uint64_t nowMs).
Color::mix(a, b, pct) — pct is the weight of the first argument (a).
ControlAnimSet IDs must be non-zero (0 means "none").
Move-only objects: Keep lui::InputTextLayout alive across frames; do not recreate it every frame.
UTF-8: All string offsets are UTF-8 byte offsets; use lui::utf8* helpers, never ±1.
Markup: Always sanitize untrusted notification text (summary, body, app_name, action labels) with lui::escapePangoMarkup(...) (after stripping/normalizing Freedesktop markup tags) before passing to Pango markup functions.
Fonts: Defaults are "Google Sans Flex", "JetBrains Mono, monospace", and "Material Symbols Rounded" (icons are ligature strings; missing font renders literal text).
Frame scheduling: Keep redrawing while any update()/tick() returns true, running() is true, or a slide/hover transition is active; stop immediately once settled.
Known logical-ui Gaps & Local Replacements

Do not blindly switch back to broken or missing logical-ui APIs without checking API_TODO.md:

Do NOT include or call Components.hpp: It exists in /usr/include/logical-ui/, but is not included by LogicalUI.hpp and no symbols from it are exported in liblogical-ui.so (causes undefined reference).
Text rendering: Prefer local ui::drawUiText / ui::measureUiText (ported from logical-bar) over lui::drawText (fixes CAIRO_HINT_METRICS_OFF, tight clipping, and Google Sans Flex opsz/wght mismatch vs Qt).
Icons: Prefer local ui::drawSymbol over lui::drawMaterialSymbol (supports fractional FILL, dynamic opsz, calibrated wght = 360 + 180 * fill, and optical centering).
Hover animations: Prefer ui::HoverAnimSet (EffectsDefault, eraseRange) over lui::ControlAnimSet (EffectsFast, stiffness = 3800) for card/button hover effects.
Local UI primitives (src/ui/): Reuse ported helpers from logical-bar (drawRoundedRectCorners, drawPopupCard, drawDivider, etc.) rather than duplicating raw Cairo drawing code.
Theme sync: lui::Theme defaults differ slightly from Appearance.qml (autoContentTransparency and colLayer0Border); keep colors synced through AppearancePalette.
Configuration
System defaults: /etc/logical-notifications/config.json
Shared ecosystem config: ~/.config/logical/system.json
Primary user config: ~/.config/logical/notifications.json
Settings manifest: /etc/logical-settings.d/40-logical-notifications.json
Color scheme: ~/.config/logical/colors.json (fallback: ~/.local/state/quickshell/user/generated/colors.json)
Live reload IPC (if enabled): logical-notifications --ipc "reload"
Git Workflow (Required)
Commit every change as soon as it is complete and verified (do not batch unrelated edits together).
Write a clear, concise commit message describing what changed.
Always append the following trailer at the end of every commit message (replace the model/agent name as appropriate):
Co-Authored-by: Antigravity (Model Name, e.g. Gemini Neon) <antigravity@localhost>
