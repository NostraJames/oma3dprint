# Oma3dprint

![The plate view: a boat, sliced, with its print time and the layers playing](docs/plate.png)

Slice, send, and watch your Bambu Lab A1 print, from one window, built for
[Omarchy](https://omarchy.org).

Oma3dprint puts [Plate](https://github.com/NostraJames/plate) (the slicer) and
[Print HUD](https://github.com/NostraJames/printhud) (the print monitor) together
in one app with two views. **Tab** flips between them.

**Blender** → `~/Prints/inbox` → **Plate view** (slice, print) → **Printer view** (watch it print)

- **Drop in and go.** The newest STL or 3MF in `~/Prints/inbox` loads on the
  plate by itself.
- **Space to slice, Space to print.** It asks before anything goes to the printer.
- **See the toolpath.** After slicing, the preview builds up layer by layer on a
  loop, with the print time and filament weight.
- **Watch it print.** Once the printer has started your job, the window flips
  to the printer view: the model turning in 3D, filled in as it prints, with
  the nozzle and bed temperatures, progress, and time left.
- **A watchdog and the camera.** It watches for a failed print, a stall, a
  cold nozzle or spaghetti, and can pause the print for you. Pause, stop, the
  chamber light and the camera are a key away, and a phone on your Tailscale
  network can look at the camera.
- **Clean hand-off.** A sent model moves to `~/Prints/printed`, and the plate
  waits for the next one. A model that arrives mid-print waits on the plate,
  with a note in the printer view.
- **Fits any window,** from a narrow tile to full screen, and follows your
  Omarchy theme and language live.

Nothing goes through Bambu's cloud.

![The printer view during a print, the part printed so far filled in](docs/printer.png)

## Contents

- [Install](#install)
- [OrcaSlicer](#orcaslicer)
- [Connect your printer](#connect-your-printer)
- [Using it](#using-it)
- [Privacy and security](#privacy-and-security)
- [Troubleshooting](#troubleshooting)
- [Update or uninstall](#update-or-uninstall)
- [Build it yourself](#build-it-yourself)
- [Development](#development)

## Install

On Omarchy, or any Arch-based Linux running Wayland:

```sh
curl -fsSL https://raw.githubusercontent.com/NostraJames/oma3dprint/main/install.sh | bash
```

It's a short script, and you should read any script before piping it to bash:

```sh
curl -fsSL https://raw.githubusercontent.com/NostraJames/oma3dprint/main/install.sh | less
```

What it does:

1. Installs the build tools and Qt packages you're missing with
   `sudo pacman -S --needed`, after showing you the list. That's the only
   thing it uses `sudo` for, and it refuses to run as root.
2. Downloads the latest tagged release from this repository, builds it, and
   installs it into `~/.local` (the program, its launcher entry, and its
   icon). Nothing outside your home folder changes.
3. Offers to install [OrcaSlicer](#orcaslicer) if it's missing.

Then open **Oma3dprint** from the app launcher.

Requirements: an A1 (the slicer uses its 0.4 mm nozzle presets), a working GPU
driver for Qt Quick 3D, and OrcaSlicer. It's built and tested on x86_64 and on
ARM (aarch64, including Asahi Linux on Apple Silicon Macs).

It installs alongside Plate and Print HUD without touching them, and the first
time it opens it uses the printer you set up in either.

## OrcaSlicer

Oma3dprint doesn't slice by itself: it drives
[OrcaSlicer](https://github.com/SoftFever/OrcaSlicer)'s command line, so you
need OrcaSlicer installed. It's tested with OrcaSlicer 2.5.3. Watching prints
works without it.

- **x86_64:** install `orca-slicer-bin` from the AUR (`yay -S orca-slicer-bin`).
  The installer offers to do this if you have `yay` or `paru`. AUR packages are
  maintained by the community, not by Arch.
- **ARM (aarch64):** there's no package, so build OrcaSlicer from source by
  following its own build instructions.

Oma3dprint looks for `orca-slicer` on your `PATH`, then in
`~/.local/lib/OrcaSlicer`, `~/.local/bin`, and `/usr/lib/OrcaSlicer`. If yours
is elsewhere, point it there:

```sh
OMA3DPRINT_ORCA_SLICER=/path/to/orca-slicer oma3dprint
```

## Connect your printer

Press **P** in the plate view, or **S** in the printer view, and enter three
things from the printer's screen:

| Setting | Where to find it on the A1 |
| --- | --- |
| **IP address** | Settings → WLAN / Network (e.g. `192.168.1.40`) |
| **Serial number** | Settings → Device |
| **Access code** | Settings → WLAN / Network. It changes if you refresh it there. |

**To start prints, the printer must be in LAN Only mode with Developer Mode
on** (Settings → Network on the printer; Developer Mode appears once LAN Only
is on). Printers on 2025 firmware or later only take print commands from other
apps that way. Without it, the printer acknowledges the job and then drops it,
and Oma3dprint tells you so rather than claiming it's printing. Watching prints
works in either mode.

LAN Only mode turns off Bambu's cloud for the printer, so Bambu Handy and cloud
printing from Bambu Studio stop working until you turn it off again.

## Using it

1. Export an STL or 3MF **in millimetres** into `~/Prints/inbox` (press **I** to
   open the folder). It loads the newest one and centres it on the plate.
2. Press **Space** to slice. The preview plays the layers on a loop.
3. Press **Space** again, then confirm, to send it to the printer. Once the
   printer has started it, the window shows the printer view.

**Esc** goes the other way. It stops a slice or an upload that's running. With
nothing running, it goes back one step at a time: from the printer view to the
plate, then a send's error, then the slice, then the model off the plate (the
file stays in the inbox, and **Space** puts it back). Once the print command
has gone out, Esc can't take it back, and it never stops a print.

To stop a print, press **K** in the printer view, then **Enter** to confirm. A
stopped print can't be resumed.

**Two or more colours.** A 3MF whose parts have colours (the 3MF's base
materials or colour groups) prints in those colours from the AMS lite. The
plate shows the model in its colours, and the slicing settings (**E**) list
each one with the AMS slot it prints from: Oma3dprint picks the slot whose spool
is the closest colour, and you can change it. It warns when a slot is empty,
holds a different material or colour, or two colours share a slot. Every colour
uses the Filament setting's preset. An STL has no colours, so it always prints
in one.

**Orient.** **Orient for printing** in the slicing settings turns the model onto
the face that needs the least support, with a broad flat base and the lowest
height, like Bambu Studio's Orient. Press it again (**Undo orient**) to put the
model back as it was loaded.

**Copies.** Need four of the same part? Set **Copies** in the slicing settings
(**E**), up to 20, and the slice arranges that many of the model on the plate
together. The 3D view shows one until you slice; if they don't all fit, the
slice fails with OrcaSlicer's "object out of bed" and you can lower the count.

**Temperatures.** The slicing settings (**E**) show the nozzle and bed
temperatures of the filament you picked (the bed's for the chosen plate). Change
either and the slice uses yours, first layer and all; set it back to the
filament's own value, or pick another filament or plate, and it returns to the
preset. The nozzle takes 150 to 300 °C, the bed up to 100 °C.

**Fine tuning.** Under the preset's own settings, the slicing settings (**E**)
let you change the walls, top and bottom layers, infill pattern, brim, seam and
ironing. Each shows what the quality preset uses until you change it; your
changes stay when you switch quality, and **Back to the preset** clears them, the temperatures too.
More walls is what makes a print stronger and heavier: 6 walls makes most
thin parts solid.

Sliced files are kept in `~/Prints/sliced`. Sent models move to `~/Prints/printed`.
When it opens with a print under way and nothing new in the inbox, it starts
on the printer view.

**Both views**

| Key | What it does |
| --- | --- |
| **Tab** | Switch between the plate and the printer |
| **Drag** | Turn the model |
| **+ − 0** | Zoom in, out, or reset |
| **?** | Show the shortcuts |
| **Q** | Quit |

**Plate view**

| Key | What it does |
| --- | --- |
| **Space** | Slice, then print (it asks first) |
| **Esc** | Cancel what's running, or go back a step |
| **E** | Slicing settings: quality, filament, infill, supports, plate, spool, and fine tuning |
| **P** | Printer settings |
| **I** | Open the inbox folder |
| **L** | Play or pause the layer preview |
| **↑ ↓** or **[ ]** | Step through the layers |
| **PgUp PgDn**, **Home End** | Ten layers at a time, first or last layer |
| **R** | Start or stop the turning |

**Printer view**

| Key | What it does |
| --- | --- |
| **Space** | Pause or resume the turning |
| **P** | Pause or resume the print on the printer |
| **K** | Stop the print (asks first) |
| **C** | Show or hide the printer's camera |
| **L** | Turn the chamber light on or off |
| **W** | Turn the watchdog on or off |
| **U** | Copy the link for looking at the camera from your phone |
| **D** | Dismiss an alert |
| **T** | Raise a test alert, to see one |
| **S** | Printer settings |
| **Esc** | Back to the plate (it never stops a print) |

Like the plate, the printer view fits the window: in a big one the model sits
in the middle with the temperatures at the top right, and in a small tile the
readouts stack down the left with the model beside them.

`oma3dprint --demo` opens the printer view on a made-up print, to see it
without a printer.

### The watchdog (experimental)

While a print runs, Oma3dprint watches for signs it has gone wrong. An amber
bar means "keep an eye on this"; a red bar, and a desktop notification with the
last camera picture, means "go and look". The bar has **Pause** or **Resume**,
**Stop print** (it asks before stopping the job for good) and **Dismiss**.

While the printer is still getting ready (heating, levelling, before the first
layer) the watchdog stays quiet about temperatures, stalls and the picture, as
those are expected then. Instead it looks at the plate: after a print has got
past its first layer it keeps that camera picture as "the empty plate", and if
the next print's preparation shows something still sitting on the plate, you
get a **plate may not be cleared** alert (no auto-pause). It needs the chamber
light on, and learns the empty plate from your first print with the watchdog on.

A small chip at the bottom right always shows **Watchdog on** (green dot) or
**off** (red dot and outline) and, with its own dot, **Light on** (yellow) or
**off** (grey). The picture check needs the light on. Each
watchdog key (<kbd>P</kbd>, <kbd>K</kbd>, <kbd>C</kbd>, <kbd>L</kbd>,
<kbd>W</kbd>, <kbd>D</kbd>) shows a short message, such as "Pause sent" or
"Not possible right now" when there is nothing to pause. <kbd>T</kbd> fires a
test alert so you can see the bar and the notification.

### Looking from your phone (remote view)

If this computer is on [Tailscale](https://tailscale.com), Oma3dprint also
serves a small **view-only** web page with the camera picture, progress,
temperatures and the watchdog's state, in your Omarchy theme's colours. Open it
on any device signed in to the same tailnet. The link is in every alert
notification, and <kbd>U</kbd> copies it.

- It listens **only on the Tailscale address** (never the LAN or the internet),
  on port 8765 (`OMA3DPRINT_REMOTE_PORT` changes it), and every request needs the
  random token in the link, kept in `~/.config/oma3dprint/remote.json` (readable
  by you only; delete the file to get a new link).
- It can only look: no pause, stop or light. The camera streams only while
  someone has the page open or a print is being watched.
- It works while Oma3dprint runs and the computer is awake. With `ufw`, allow it:
  `sudo ufw allow in on tailscale0 to any port 8765 proto tcp`.
- `OMA3DPRINT_NO_REMOTE=1` turns it off.

What it checks, all on your computer:

- the printer says the print failed, or reports an error code or a warning;
- no progress (layer or percent) for 15 minutes (amber) or 30 (red);
- the nozzle stuck well below its target temperature for a minute;
- **the camera picture changing far more than a growing print explains**,
  which is what spaghetti or a part knocked off the plate looks like. This is a
  simple comparison, not a trained model, so it can miss things and can be
  wrong; it needs the chamber light **on** (with it off the picture is black
  and the camera panel says so, press <kbd>L</kbd>). Treat it as a second pair
  of eyes, not a guarantee.

**Auto-pause (off by default):** alerts only notify and never touch the print.
Pause yourself with <kbd>P</kbd>. Set `OMA3DPRINT_AUTOPAUSE=1` to let a red alert
(error code, cold nozzle, big picture change) pause the print for you.

The camera panel (<kbd>C</kbd>) shows the printer's own camera and the current
picture-change number, which helps you judge how far to trust it. Press
<kbd>T</kbd> to see what an alert looks like. Pause, resume, stop and the
light only ever act on the connected printer's current job, never in `--demo`.

## Privacy and security

- **Local only.** Oma3dprint talks to your printer on your own network (its
  reports over MQTT, its camera on port 6000) and to nothing else: no cloud,
  no accounts, no analytics.
- **Your access code** is the printer's password. It's kept in
  `~/.config/oma3dprint/printer.json`, readable only by you, and handed to
  `curl` through a pipe, never on the command line where other programs could
  see it.
- **The printer's certificate** is signed by Bambu Lab's own authority for a
  name that isn't the printer's address, so it can't be checked the usual way.
  Oma3dprint encrypts the connection but doesn't verify that certificate.
  It only ever connects to the address you typed, on your own network.
- **The installer** is in this repository as [`install.sh`](install.sh). It only
  uses `sudo` for pacman and installs a tagged release, not unreleased code.

Found a security problem? Please open a
[private security advisory](https://github.com/NostraJames/oma3dprint/security/advisories/new)
rather than a public issue.

## Troubleshooting

**"The printer took the job but didn't start it."** Turn on LAN Only mode and
Developer Mode on the printer (see [Connect your printer](#connect-your-printer)).

**No slicer.** OrcaSlicer isn't installed, or Oma3dprint can't find it. See
[OrcaSlicer](#orcaslicer).

**Too big.** The A1 prints up to 256 mm on each side. If a small model shows
as huge, it was probably exported in metres: export in millimetres.

**Can't reach the printer.** Check the IP address on the printer's screen, and
that your computer is on the same network.

**The printer refused the access code.** It changes when refreshed on the
printer; enter the current one with **P** or **S**.

**Nothing shows in the 3D view.** Qt Quick 3D needs a working GPU driver. Run
`oma3dprint` from a terminal and look for errors mentioning RHI, Vulkan, or
OpenGL.

## Update or uninstall

To update, run the install line again. It builds the latest release.

To uninstall (your settings stay unless you add `--purge`, and your models in
`~/Prints` are never touched):

```sh
curl -fsSL https://raw.githubusercontent.com/NostraJames/oma3dprint/main/install.sh | bash -s -- --uninstall
```

## Build it yourself

```sh
sudo pacman -S --needed base-devel cmake git qt6-base qt6-declarative qt6-quick3d \
    qt6-shadertools qt6-svg qt6-wayland curl libarchive
git clone https://github.com/NostraJames/oma3dprint.git
cd oma3dprint
bin/build
cmake --install build --prefix ~/.local
```

## Development

```sh
bin/build    # configure and build into build/
bin/test     # build, then run both test suites offscreen
```

| Path | What's in it |
| --- | --- |
| `src/main.cpp` | Startup; hands the slicer and the monitor to QML |
| `src/Main.qml` | The window: the two views, Tab, and when to switch by itself |
| `src/PlateView.qml`, `src/backend.*` | The plate: model, settings, slicing, sending, the inbox |
| `src/PrinterView.qml`, `src/monitor.*` | The printer: its reports, the job's model, the demo |
| `src/printerlink.*` | One printer, shared by both views |
| `src/engine.*`, `src/slicer.*` | Finding and running OrcaSlicer with A1 presets |
| `src/printsender.*`, `src/mqttclient.*` | Uploading over FTPS, starting the print over MQTT, and waiting until it runs |
| `src/mesh.*`, `src/toolpath.*`, `src/modelfetcher.*` | Reading models, G-code, and the job from the printer's card |
| `src/*geometry.*`, `src/shaders/` | The plate, model and toolpath in Qt Quick 3D |
| `src/theme.*`, `src/translator.*`, `src/i18n/` | Following Omarchy's theme and language |
| `tests/plate_tests.cpp` | The slicer side, and the window driven by keys |
| `tests/monitor_tests.cpp` | The printer side, and its view driven by keys |

The tests run under Qt's offscreen platform, where Qt Quick 3D can't draw, so
the 3D views themselves are checked by eye.

Translations are welcome: copy `src/i18n/en.json` to `src/i18n/<code>.json`,
translate the values, and add the file to `src/resources.qrc`.

Oma3dprint is a community project. It is not made by or affiliated with Bambu
Lab or OrcaSlicer.

## License

[MIT](LICENSE)
