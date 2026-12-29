# OmaRGB

Modern, Linux-native RGB lighting controller built for Omarchy.

OmaRGB replaces legacy multi-platform RGB bloat with a fast, single-binary Qt Quick application that scans your USB HID, I2C/SMBus, and Linux sysfs hardware in ~160 ms, configures zones automatically, syncs live with your Omarchy desktop theme, and drives every controller in lockstep.

## Features

- **Zero-config hardware auto-discovery**: Native Linux C++ drivers for ASUS Aura USB motherboards (auto-sizing 3-pin ARGB headers to 120 LEDs so case strips work immediately), Lian Li UNI Hub SL/AL/SL-Infinity/SL V2 (with full 194-byte `SendColor` frames and proper Static/Off sync), Corsair Commander Core / Core XT / ST (auto-querying connected pump and fan ports), Corsair Vengeance RGB Pro DDR4 SMBus modules, ASUS/ENE SMBus GPUs, and Linux `/sys/class/leds` multicolor LEDs.
- **Built-in Effects & Live Omarchy Theme Sync**: Lights Off, live Omarchy Theme Sync (`colors.toml`), Static, Breathing, Rainbow Wave, Spectrum Cycle, Color Shift, and Runway — all scaled and synchronized in software.
- **Per-device control & zone sizing**: Toggle individual controllers off, assign independent colors, or adjust resizable ARGB header and fan channel LED counts directly from the device inspector.
- **Actionable hardware diagnostics**: Clearly reports missing `/dev/hidraw*` or `/dev/i2c-*` permissions, competing daemons, and unsupported firmware instead of silently doing less.
- **Headless CLI**: Drive OmaRGB from Hyprland keybinds, scripts, or agents with `--json` output.

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Toggle Lights Off / On |
| `T` | Sync with Omarchy theme |
| `1` – `8` | Switch lighting mode |
| `Up` / `Down` | Select All Devices or an individual controller |
| `R` | Rescan hardware |
| `S` | Save current lighting profile |
| `D` | Open hardware diagnostics |
| `?` | Show or hide the shortcuts overlay |
| `Q` | Quit |

## Command Line

```bash
omargb open                                    # Open the GUI
omargb scan --json                             # Scan hardware and print JSON inventory
omargb off                                     # Turn all RGB lighting off
omargb theme                                   # Sync all RGB lighting to current Omarchy theme
omargb color #FF00FF --brightness 80           # Solid color across all synced devices
omargb effect runway --color #FF00FF --color2 #FFFF00
omargb profile "Synthwave"                     # Apply a saved profile
```

## Build & Test

```bash
./bin/build
./bin/test -V
cmake --install build --prefix ~/.local
```
