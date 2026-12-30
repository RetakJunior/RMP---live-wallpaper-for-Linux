# RMP Live Wallpaper

Ultra-lightweight, **near-zero CPU/RAM** live wallpaper engine for **Linux Mint (Cinnamon)**, **Ubuntu**, **Debian**, and **Arch Linux** — with native **4K / 8K hardware-accelerated video playback** and full **multi-monitor** support.

> **Türkçe Özet:** Linux Mint (Cinnamon) öncelikli olmak üzere Ubuntu, Debian ve Arch tabanlı tüm Linux dağıtımlarında sıfıra yakın kaynak tüketimiyle 4K/8K videoları kayıpsız oynatan, çoklu monitör ve akıllı duraklatma destekli canlı duvar kağıdı motoru.

---

## Features / Özellikler

- **Near-Zero Resource Usage (~0% CPU idle):** Pure C daemon (`rmp`) with an event-driven `poll()` loop over X11 events, Unix IPC socket, and signal pipe. No polling spin loops, no Electron/WebView bloat.
- **4K & 8K Lossless Playback:** Dynamically loads your system's `libmpv` (`libmpv.so.2` / `libmpv.so.1`, with `mpv` CLI fallback) for **zero-copy GPU hardware decoding** (`VA-API`, `NVDEC`, `VDPAU`, `Vulkan`).
- **Any Resolution, Any Monitor:**
  - `per-monitor` — independent video per display (with per-monitor fullscreen pause!)
  - `clone` — mirror the same video across all monitors
  - `span` — stretch one ultrawide/8K canvas across all monitors
  - Scaling modes: `fill` (crop/cover), `fit` (lossless full frame), `stretch`, `center` (1:1 pixels)
- **Linux Mint (Cinnamon) First-Class Support:** Smart desktop layer detection (`auto`, `above-desktop`, `desktop`, `below`, `root`) with `XFixes` / `XShape` click-through input region so desktop clicks, drags, and panels always work cleanly.
- **Smart Auto-Pause (0% Gaming FPS Loss):** Instantly pauses when a fullscreen game/app (or optionally maximized window / battery power) is active.
- **Zero-Overhead Mute:** Uses `ao=null` when muted so PipeWire/PulseAudio isn't even woken up.
- **Lightweight Control Panel (`rmp-gui`):** Optional GTK3 GUI with **English / Türkçe** UI, drag-and-drop video picker, monitor assignment, performance presets (`lossless`, `balanced`, `eco`), and system tray icon.
- **Live Hot-Reload IPC:** Change video, scaling, preset, pause, or audio instantaneously via CLI or GUI without restarting the daemon.

---

## Quick Start (AppImage)

1. Download `RMP-v1.0-x86_64.AppImage` from [Releases](https://github.com/RetakJunior/RMP---live-wallpaper-for-Linux/releases/tag/v1.0).
2. Make it executable and run:
   ```bash
   chmod +x RMP-v1.0-x86_64.AppImage
   ./RMP-v1.0-x86_64.AppImage          # Opens GTK3 Control Panel
   ./RMP-v1.0-x86_64.AppImage start /path/to/wallpaper_4k.mp4
   ```

### Runtime Dependencies (System GPU Acceleration)

RMP intentionally uses your distro's native `libmpv` so **VA-API / NVDEC / Vulkan hardware decoding** stays 100% compatible with your GPU drivers:

- **Linux Mint / Ubuntu / Debian:**
  ```bash
  sudo apt install libmpv2 python3-gi gir1.2-gtk-3.0
  ```
- **Arch / Manjaro / EndeavourOS:**
  ```bash
  sudo pacman -S mpv python-gobject gtk3
  ```
- **Wayland (Hyprland / Sway / wlroots):** Optional `mpvpaper` is automatically used if installed.

---

## CLI Usage

```bash
rmp                              # Launch GUI control panel
rmp check                        # Diagnose libmpv, GPU drivers & session
rmp monitors                     # List connected monitors & geometry
rmp start /path/to/video.mp4     # Start daemon in background
rmp start -f video.mp4           # Run in foreground
rmp set /path/to/other_8k.mp4    # Switch wallpaper live (no flicker)
rmp set-mon DP-1 /path/to/a.mp4  # Set wallpaper on a specific monitor
rmp mode span                    # per-monitor | clone | span
rmp scale fill                   # fill | fit | stretch | center
rmp preset lossless              # lossless | balanced | eco
rmp layer above-desktop          # auto | above-desktop | desktop | below | root
rmp pause | resume | toggle      # Playback control
rmp mute | unmute | volume 60    # Audio control
rmp status                       # Live status & hwdec info
rmp autostart on|off|status      # Login autostart (~/.config/autostart/rmp.desktop)
rmp stop                         # Stop daemon cleanly
```

---

## Build from Source

Requires `gcc`, `make`, and X11 development headers (`libx11-dev libxrandr-dev libxext-dev libxfixes-dev` on Ubuntu/Mint, or `libx11 libxrandr libxext libxfixes` on Arch):

```bash
git clone https://github.com/RetakJunior/RMP---live-wallpaper-for-Linux.git
cd RMP---live-wallpaper-for-Linux
make
sudo make install
```

Build the AppImage:
```bash
bash scripts/build-appimage.sh
```

Run tests:
```bash
make test
```

---

## Configuration

Stored at `~/.config/rmp/config.ini` (INI format, editable from GUI or any text editor).

## License

MIT License — see [LICENSE](LICENSE).
