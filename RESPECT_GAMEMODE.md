# Respecting Game Mode

`logical-bar` computes `gamemode = manual toggle || gamemoded has clients` and pushes it to
other programs. While it is `true`, Hyprland runs with no animations/blur/shadows/gaps and
`direct_scanout` enabled, so anything that keeps redrawing or overlays a fullscreen game hurts.

## 1. Receiving the state

Channel: the bar's IPC Unix socket `$XDG_RUNTIME_DIR/logical-bar.sock`
(fallback `/tmp/logical-bar-<uid>.sock`).

1. Connect and send the line `subscribe\n`. Keep the connection open.
2. You immediately get the current state, then one line on every change:

```
gamemode 1
gamemode 0
```

Quick test: `printf 'subscribe\n' | socat - UNIX-CONNECT:$XDG_RUNTIME_DIR/logical-bar.sock`

Minimal client (Python; add the fd to your event loop, don't block a render thread):

```python
import os, socket
s = socket.socket(socket.AF_UNIX)
s.connect(os.environ["XDG_RUNTIME_DIR"] + "/logical-bar.sock")
s.sendall(b"subscribe\n")
for line in s.makefile():
    gamemode = line.strip() == "gamemode 1"
    # pause() if gamemode else resume()
```

If the bar isn't running, the connect fails: treat that as `gamemode = false` and retry occasionally.

Control (one-shot commands, e.g. `logical-bar --ipc "gamemode toggle"`):
`gamemode on|off|toggle` (manual) and `gamemode auto on|off` (what gamemoded sets).

## 2. When `gamemode = true` you MUST

- Stop the render loop completely: no animations, no `wl_surface::frame` requests/callbacks, no background Cairo/OpenGL redraws.
- Stop or heavily throttle (>= 30 s) timers and polling: sensors, audio visualizers, CPU/RAM/network stats, per-second clocks.
- Not keep translucent/blurred `layer-shell` surfaces or overlays above fullscreen windows (they break `direct_scanout`).
- Hide/unmap non-critical surfaces (attach a null buffer + commit) and not allocate or update GPU buffers.
- **VRAM rule:** unmap/hide surfaces and release GPU buffers while inactive in Game Mode; don't just skip redraws.
- **Animation rule:** snap every UI transition to its target state immediately (0 ms duration, no frame-callback loops).
- Keep only the IPC socket listener (and whatever lets the user turn Game Mode off).

## 3. When `gamemode = false`

Recreate/map hidden surfaces, restart timers and the render loop, and do **one** redraw with
freshly read state (stats and clocks are stale after a long game session).

## 4. Verification checklist

- [ ] `gamemode 1` arrives within ~100 ms of toggling (`socat` test above).
- [ ] `btop` / `top -p <pid>`: your process sits at ~0 % CPU and wakeups are near 0 (`perf stat`/`powertop`).
- [ ] `nvtop`: no GPU usage from your process.
- [ ] `strace -p <pid> -e trace=ppoll,poll,epoll_wait` shows no periodic wakeups and no `wl_surface.frame` traffic (`WAYLAND_DEBUG=1`).
- [ ] `hyprctl layers` lists none of your surfaces above the game (or they have no buffer).
- [ ] `hyprctl getoption render:direct_scanout` is `1` and the fullscreen game is scanned out directly (no compositing; check with `hyprctl monitors`/GPU load).
- [ ] After `gamemode 0`: surfaces return, state is fresh, CPU returns to normal.

## gamemoded hooks (optional)

The bar subscribes to `com.feralinteractive.GameMode` on D-Bus itself, so no hooks are
required. To drive it from `~/.config/gamemode.ini` instead:

```ini
[custom]
start=logical-bar --ipc "gamemode auto on"
end=logical-bar --ipc "gamemode auto off"
```

### Max-performance `~/.config/gamemode.ini` (AMD GPU)

```ini
[general]
renice=10

[gpu]
apply_gpu_optimisations=accept-responsibility
gpu_device=0
amd_performance_level=high
```

(Merge with the `[custom]` section above if you use it.)

## FPS launch tips

- Steam launch options: `gamemoderun %command%`
- Proton: `PROTON_USE_NTSYNC=1 gamemoderun %command%`
- Upscaling with gamescope + FSR: `gamescope -W 3440 -H 1440 -w 2560 -h 1080 -F fsr -f -- %command%`

## Bar-side extras

While Game Mode is on, the bar also sets `general:allow_tearing` and `misc:vfr` to `true`
(restored afterwards) and sends `SIGSTOP` to your processes named in
`LOGICAL_GAMEMODE_FREEZE` (comma list, default `cava`), `SIGCONT` on exit from Game Mode.
Turning it off manually while `gamemoded` is active overrides auto-mode until its client count returns to 0.
