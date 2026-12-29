<p align="center">
  <img src="share/aurora.jpg" alt="Aurora — OmaRGB Mascot" width="320" />
</p>

<h1 align="center">OmaRGB</h1>

<p align="center">
  <strong>Modern, Linux-native RGB lighting controller built for Omarchy.</strong><br />
  <em>Featuring Aurora, the OmaRGB mascot.</em>
</p>

OmaRGB replaces legacy multi-platform RGB bloat with a fast, single-binary Qt Quick application that scans your USB HID, I2C/SMBus, and Linux sysfs hardware in ~360 ms, configures zones automatically, syncs live with your Omarchy desktop theme, and drives every controller in lockstep.

## Features

- **Zero-config hardware auto-discovery**: Native Linux C++ drivers for ASUS Aura USB motherboards (auto-sizing 3-pin ARGB headers to 120 LEDs so case strips work immediately), Lian Li UNI Hub SL v1.8 (with full 194-byte `SendColor` frames and proper Static/Off sync), Corsair Commander Core / Core XT / ST (auto-querying connected pump and fan ports), Corsair Vengeance RGB Pro / Dominator Platinum SMBus DRAM modules, ASUS/ENE SMBus GPUs, and Linux `/sys/class/leds` multicolor LEDs.
- **Theme Symphony & 17 Synchronized Effects**: Automatic multi-color Omarchy theme orchestration (`Theme Symphony`) plus `Omarchy Solid`, `Lights Off`, `Static`, `Breathing`, `Gradient Wave`, `Comet`, `Rain`, `Starry Night`, `Aurora`, `Visor`, `Marquee`, `Runway`, `Color Shift`, `Plasma`, `Rainbow Wave`, and `Spectrum Cycle` — all following your live Omarchy `colors.toml` palette or custom colors.
- **Per-component effects & zone sizing**: Pick a unique effect, live theme color role (`Primary`, `Secondary`, `Tertiary`, or `Full Palette`) or custom hex colors, independent speed, and category-wide apply (e.g. all RAM sticks at once) for every controller.
- **Background daemon & Omarchy top bar applet**: `omargb daemon` (`omargb.service`, ~7 MB RAM) keeps animations, live theme sync, and keep-alives running continuously with zero bus contention over `$XDG_RUNTIME_DIR/omargb.sock`, paired with the included Omarchy shell bar widget (`plugin/omargb`).
- **Actionable hardware diagnostics**: Clearly reports missing `/dev/hidraw*` or `/dev/i2c-*` permissions, competing daemons, hardware write errors, and unsupported firmware instead of silently doing less.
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
| `Escape` | Leave a text field / close dialogs |
| `Q` | Quit |

## Command Line

```bash
omargb open                                    # Open the GUI
omargb scan --json                             # Scan hardware and print JSON inventory
omargb status --json                           # Show current state and hardware status
omargb off                                     # Turn all RGB lighting off
omargb toggle                                  # Toggle Lights Off / On
omargb restore                                 # Re-apply saved lighting state to hardware
omargb theme                                   # Sync all RGB lighting to current Omarchy theme
omargb color #FF00FF --brightness 80           # Solid color across all synced devices
omargb color #00FFFF --device "Lian Li"        # Set a single device's independent color
omargb effect runway --color #FF00FF --color2 #FFFF00
omargb profile list --json                     # List saved profiles
omargb profile save "Night"                    # Save current settings as a profile
omargb profile "Synthwave"                     # Apply a saved profile
omargb profile delete "Night"                  # Delete a saved profile
```

## Build, Install & Background Service

```bash
./bin/build
./bin/test -V
cmake --install build --prefix ~/.local

# Enable the background lighting daemon (~7 MB RAM, live theme sync + animations)
mkdir -p ~/.config/systemd/user
cp share/omargb.service ~/.config/systemd/user/omargb.service
systemctl --user daemon-reload
systemctl --user enable --now omargb.service
```

## Omarchy Top Bar Applet

Copy the included shell plugin into `~/.config/omarchy/plugins/<username>.omargb/` (updating `id` in `manifest.json` and `moduleName` in `BarWidget.qml` to match `<username>.omargb`), then add it to your bar:

```bash
omarchy plugin validate ~/.config/omarchy/plugins/$(whoami).omargb
omarchy bar put $(whoami).omargb --section right
```

- **Left-click**: Open popup card (Theme Symphony, Omarchy Solid, Lights Off/On, quick effects, brightness presets, per-component toggles, Open Studio).
- **Right-click**: Toggle Lights Off / On.
- **Scroll wheel**: Adjust brightness in 10% steps.
- **Middle-click**: Open OmaRGB Studio.
