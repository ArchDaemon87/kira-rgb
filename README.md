<p align="center">
  <img src="share/kira.jpg" alt="Kira — Kira-RGB Mascot" width="320" />
</p>

<h1 align="center">Kira-RGB</h1>

<p align="center">
  <strong>Modern, Linux-native RGB lighting controller built for Omarchy.</strong><br />
  <em>Featuring Kira, the Kira-RGB mascot.</em>
</p>

Kira-RGB replaces legacy multi-platform RGB bloat with a fast, single-binary Qt Quick application that scans your USB HID, I2C/SMBus, and Linux sysfs hardware in ~360 ms, configures zones automatically, syncs live with your Omarchy desktop theme, and drives every controller in lockstep.

<p align="center">
  <img src="share/screenshot.png" alt="Kira-RGB — Omarchy RGB Lighting Controller" width="880" />
</p>

> [!IMPORTANT]
> **Hardware Compatibility Notice (Beta):** Kira-RGB has currently only been tested on the author's own hardware (ASUS Aura USB motherboard, ASUS/ENE SMBus GPU, Corsair Vengeance RGB Pro DRAM, Lian Li UNI Hub SL v1.8, and Corsair Commander Core AIO). The goal is to support as many RGB vendors and controllers as possible — **collaboration, pull requests, driver additions, and hardware reports are very welcome!** See [Hardware Support & Contributing](#hardware-support--contributing) below.

## Supported Hardware Drivers

| Category | Supported Vendors & Controllers |
| --- | --- |
| **Motherboards (USB HID)** | ASUS Aura USB (Gen1 & Gen2, 9 PIDs), Gigabyte / AORUS RGB Fusion 2.0 USB (`IT8297` / `IT5702` / `IT5711`), ASRock Polychrome USB (`0x26CE:0x01A2`) |
| **Graphics Cards (I2C/SMBus)** | ASUS ROG STRIX / TUF (ENE SMBus), Gigabyte / AORUS RGB Fusion 2.0 (SMBus), Sapphire Nitro+ Glow V3 (SMBus) |
| **Memory / DRAM (I2C/SMBus)** | Corsair Vengeance RGB Pro & Dominator Platinum, ENE SMBus DRAM (G.Skill Trident Z / Neo / Royal / Z5, ASUS Aura DRAM, TeamGroup T-Force, GeIL, Patriot Viper, Zadak, PNY XLR8), Crucial Ballistix RGB (Micron), Kingston Fury Beast & Renegade (DDR4/DDR5) |
| **Coolers & Fan Hubs (USB HID)** | Corsair Commander Core / Core XT / ST, Corsair Lighting Node Pro / Core / Commander Pro / LS100 / LT100, Lian Li UNI Hub SL / AL / SL-Infinity / SL V2 / AL V2, NZXT Hue 2 / Smart Device V2 / RGB & Fan Controller / Kraken X3, Razer Chroma ARGB Controller, AMD Wraith Prism, Cooler Master ARGB Controller |
| **Peripherals & System LEDs** | Razer Chroma (mice, keyboards, mats, headsets, O11 Dynamic Razer Edition), Logitech LIGHTSYNC HID++ 2.0 (dynamic `0x8070`/`0x8071` discovery across G-series mice, keyboards, headsets, speakers), SteelSeries Rival mice, QMK OpenRGB custom keyboards (`0xFF60:0x61`), Linux `/sys/class/leds` multicolor LEDs |

## Features

- **Zero-config hardware auto-discovery**: Native Linux C++ USB HID, I2C/SMBus, and sysfs drivers that scan and configure zones automatically (including auto-sizing 3-pin ARGB headers for case strips and querying connected AIO/fan ports) with zero legacy runtime dependencies.
- **Theme Symphony & 17 Synchronized Effects**: Automatic multi-color Omarchy theme orchestration (`Theme Symphony`) plus `Omarchy Solid`, `Lights Off`, `Static`, `Breathing`, `Gradient Wave`, `Comet`, `Rain`, `Starry Night`, `Aurora`, `Visor`, `Marquee`, `Runway`, `Color Shift`, `Plasma`, `Rainbow Wave`, and `Spectrum Cycle` — all following your live Omarchy `colors.toml` palette or custom colors, defaulting to Primary + Secondary with dynamic `+ Add Color` / `×` stops.
- **Per-component effects & zone sizing**: Pick a unique effect, live theme color role (`Primary`, `Secondary`, `Tertiary`, or `Full Palette`) or custom hex colors, independent speed, and category-wide apply (e.g. all RAM sticks at once) for every controller.
- **Background daemon & Omarchy top bar applet**: `kira-rgb daemon` (`kira-rgb.service`, ~7 MB RAM) keeps animations, live theme sync, and keep-alives running continuously with zero bus contention over `$XDG_RUNTIME_DIR/kira-rgb.sock`, paired with the included Omarchy shell bar widget (`plugin/kira-rgb`).
- **Actionable hardware diagnostics**: Clearly reports missing `/dev/hidraw*` or `/dev/i2c-*` permissions, competing daemons, hardware write errors, and unsupported firmware instead of silently doing less.
- **Headless CLI**: Drive Kira-RGB from Hyprland keybinds, scripts, or agents with `--json` output.

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Toggle Lights Off / On |
| `T` | Sync with Omarchy theme |
| `1` – `9` | Switch lighting mode |
| `Up` / `Down` | Select All Devices or an individual controller |
| `R` | Rescan hardware |
| `S` | Save current lighting profile |
| `D` | Open hardware diagnostics |
| `?` | Show or hide the shortcuts overlay |
| `Escape` | Leave a text field / close dialogs |
| `Q` | Quit |

## Command Line

```bash
kira-rgb open                                    # Open the GUI
kira-rgb scan --json                             # Scan hardware and print JSON inventory
kira-rgb status --json                           # Show current state and hardware status
kira-rgb off                                     # Turn all RGB lighting off
kira-rgb toggle                                  # Toggle Lights Off / On
kira-rgb restore                                 # Re-apply saved lighting state to hardware
kira-rgb theme                                   # Sync all RGB lighting to current Omarchy theme
kira-rgb color #FF00FF --brightness 80           # Solid color across all synced devices
kira-rgb color #00FFFF --device "Lian Li"        # Set a single device's independent color
kira-rgb effect runway --color #FF00FF --color2 #FFFF00
kira-rgb profile list --json                     # List saved profiles
kira-rgb profile save "Night"                    # Save current settings as a profile
kira-rgb profile "Synthwave"                     # Apply a saved profile
kira-rgb profile delete "Night"                  # Delete a saved profile
```

## Install on Arch Linux / Omarchy (Pacman)

### Option 1: Prebuilt Pacman package (fastest)

```bash
sudo pacman -U https://github.com/ArchDaemon87/kira-rgb/releases/download/v0.1.0-beta/kira-rgb-0.1.0beta-1-x86_64.pkg.tar.zst
systemctl --user enable --now kira-rgb.service
```

This installs `/usr/bin/kira-rgb`, the desktop launcher entry and icon, the `kira-rgb.service` systemd user unit, udev rules (`60-kira-rgb.rules`), `i2c-dev` module loading (`kira-rgb.conf`), and the Omarchy bar plugin under `/usr/share/kira-rgb/plugin/kira-rgb`.

### Option 2: Build the Pacman package from source

```bash
git clone https://github.com/ArchDaemon87/kira-rgb.git
cd kira-rgb/packaging
makepkg -si
systemctl --user enable --now kira-rgb.service
```

## Build from Source (Local Dev)

```bash
./bin/build
./bin/test -V
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=~/.local
cmake --build build -j"$(nproc)"
cmake --install build

# Enable the background lighting daemon (~7 MB RAM, live theme sync + animations)
mkdir -p ~/.config/systemd/user
cp build/kira-rgb.service ~/.config/systemd/user/kira-rgb.service
systemctl --user daemon-reload
systemctl --user enable --now kira-rgb.service
```

## Omarchy Top Bar Applet

Copy the included shell plugin (from `/usr/share/kira-rgb/plugin/kira-rgb` when installed via Pacman, or `plugin/kira-rgb` from the repo) into `~/.config/omarchy/plugins/<username>.kira-rgb/` (updating `id` in `manifest.json` and `moduleName` in `BarWidget.qml` to match `<username>.kira-rgb`), then add it to your bar:

```bash
cp -r /usr/share/kira-rgb/plugin/kira-rgb ~/.config/omarchy/plugins/$(whoami).kira-rgb
sed -i "s/local\.kira-rgb/$(whoami).kira-rgb/g" \
  ~/.config/omarchy/plugins/$(whoami).kira-rgb/manifest.json \
  ~/.config/omarchy/plugins/$(whoami).kira-rgb/BarWidget.qml
omarchy plugin validate ~/.config/omarchy/plugins/$(whoami).kira-rgb
omarchy bar put $(whoami).kira-rgb --section right
```

- **Left-click**: Open popup card (Theme Symphony, Omarchy Solid, Lights Off/On, quick effects, brightness presets, per-component toggles, Open Studio).
- **Right-click**: Toggle Lights Off / On.
- **Scroll wheel**: Adjust brightness in 10% steps.
- **Middle-click**: Open Kira-RGB Studio.

## Hardware Support & Contributing

Kira-RGB is in active beta (`v0.1.0-beta`) and has so far only been verified against the author's own tower. I want Kira-RGB to work cleanly across as many vendors and devices as possible (MSI, Gigabyte, ASRock, NZXT, Razer, Cooler Master, G.Skill, Kingston, SteelSeries, Logitech, and more), and I will implement as many hardware drivers as I can.

Because testing physical RGB protocols requires real hardware, **community collaboration is warmly welcomed**:

- **Report your hardware**: Open an issue with the output of `kira-rgb scan --json`, `lsusb`, and `i2cdetect -l` if your controller isn't detected or behaves unexpectedly.
- **Contribute a driver**: Native drivers implement the minimal `RgbDevice` interface in `src/rgb_driver.h` using the built-in Linux `HidDevice` and `SmbusPort` transports — pull requests for new vendors, USB PIDs, or SMBus revisions are encouraged.
- **Test across revisions**: Testing feedback on additional motherboard, GPU, RAM, fan hub, and peripheral revisions helps stabilize Kira-RGB toward `1.0`.
