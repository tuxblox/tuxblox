> [!WARNING]
> **Roblox Player support is still in progress!** TuxBlox currently supports Roblox Studio. Updates will be posted on our [Discord](https://tuxblox.net/discord).

<p align="center">
  <img src="https://tuxblox.net/static/images/banner/tuxblox-banner.png" width="600">
</p>

***

# TuxBlox 🐧

TuxBlox is a free, open-source launcher and compatibility layer for Roblox Studio. It runs the official, unmodified Roblox Windows client on Linux, built and tuned specifically for Roblox. TuxBlox is currently in active development.

## How It Works

TuxBlox doesn't emulate an operating system or use a virtual machine. It runs the official versions of Roblox on Linux by translating its OS API calls at runtime.

TuxBlox maintains its own compatibility layer made specifically for Roblox and bundles it. Targeting a single application lets us fix problems at the source, including upstream bugs that affect Roblox, instead of working around them with configuration.

TuxBlox runs the **official, unmodified** Roblox binaries. It never patches or repackages them.

## Features

### Roblox App

* **Full desktop Roblox app experience** on Linux.
* **Proper input mapping**.
* **Full controller support**, including haptics.
* **Proper Discord integration** for Roblox, including CorestrapRPC support for Discord Rich Presence.

### Roblox Studio

* **Docking and panels** behave the same way they do on Windows.
* **WebView2 panels work**, through a Linux-side WebKitGTK runtime.
* **No random black windows or squares.**
* **Windows-accurate font rendering.**
* **Lower memory use** than standard Wine.
* **NTSYNC, fsync and esync** support.
* **Discord Rich Presence** and Roblox link handling.
* **Studio's MCP server** works.
* **File uploads** through your own file manager, and **`.rbxl` / `.rbxlx` files** open directly.

Known issues are listed in the [documentation](https://tuxblox.net/docs).

### Launcher

* **Works out of the box:** installation, updates and graphics setup are handled for you. There are no launch options to supply and no prefix to maintain.
* **Session manager:** see each running session's memory use, process ID, Roblox version and logs, and stop sessions.
* **Version picker:** download any Roblox version you choose, straight from Roblox's servers.
* **FastFlag manager.**
* **Release channels:** switch between stable, canary and experimental, with automatic updates.
* **Full control:** every default the launcher applies can be changed in its settings.

## System Requirements

| Requirement | Minimum | Recommended |
|-|-|-|
| Architecture | x86_64 | x86_64 |
| CPU | Any x86_64 | Any x86_64 with SSE3+ support and at least 4 cores |
| Storage | 4 GB | 10 GB or more |
| Memory | 4 GB | 8 GB or more |
| NVIDIA GPU | GeForce GTX 900 series (Maxwell) | GeForce GTX 1650 or RTX 2060 (Turing) or newer |
| NVIDIA Driver | 510.47.03 | 595.84 or newer |
| AMD GPU | Radeon RX 400 series (Polaris) | Radeon RX 5500 XT (RDNA) or newer |
| AMD Driver | Mesa 22.2 | Mesa 26.2 or newer |
| Intel GPU | HD Graphics 530 (Skylake) | Arc A-series or newer |
| Intel Driver | Mesa 22.2, Skylake or newer | Mesa 26.2 or newer |
| Kernel | 5.4 | 6.14 or newer |
| C library | 2.31 | 2.31 or newer |
| Display | X11 or Wayland | X11, or Wayland via XWayland |
| Audio | PulseAudio, PipeWire or ALSA | PipeWire |

## Installation

### 1. Install from the Releases page
We distribute TuxBlox files here in [GitHub releases](https://github.com/tuxblox/tuxblox/releases) and [tuxblox.net/releases](https://tuxblox.net/releases). Head over to whichever page you prefer, then download the `TuxBloxInstaller` binary.

Make sure to set `chmod +x` on the installer:
```bash
chmod +x TuxBloxInstaller
```
Then run the installer.

We also distribute `TuxBlox.AppImage`, which is the whole of TuxBlox in one file rather than an installer: the compatibility layer is already inside it, so there is nothing to install. Set `chmod +x` on it and run it. It keeps itself up to date by replacing its own file, and it adds itself to your application menu the first time it opens.

### 2. Install from the command line

This will automatically install the latest stable version of TuxBlox for you. Open a terminal and run:

```bash
curl -fsSL https://tuxblox.net/install.sh | bash
```

Feel free to inspect the script first:

```bash
curl -fsSL https://tuxblox.net/install.sh -o install.sh
less install.sh
bash install.sh
```

### 3. Install the Flatpak
We also release Flatpak versions of TuxBlox, however **they are very experimental and Flatpak's sandbox might break TuxBlox**. We recommend using the releases page or the command-line.

Head over to [GitHub Releases](https://github.com/tuxblox/tuxblox/releases) or [tuxblox.net/releases](https://tuxblox.net/releases), and download `net.tuxblox.TuxBlox.flatpak`.

Then open a terminal, and go to your Downloads folder:
```bash
cd ~/Downloads # change this to where you downloaded the flatpak to
flatpak install --user ./net.tuxblox.TuxBlox.flatpak
```
Note that the Flatpak releases do not automatically update, so you'll need to manually reinstall the Flatpak every time.

## Building From Source

For a full build, run `make`. For the Flatpak only, run `make flatpak`.
Full documentation for building from source and the requirements can be seen here: https://tuxblox.net/docs/development/building-from-source

## Privacy

Some features contact TuxBlox's own servers: self-updates, the optional server-location lookup for Team Create, and optional crash reports. Roblox itself is always downloaded from Roblox's servers, and your Roblox account cookie is never sent to TuxBlox. See our [privacy policy](https://tuxblox.net/privacy).

## FAQ

**Is TuxBlox a fork of Vinegar or Sober?**

No, TuxBlox is its own project. Vinegar runs the Windows client through the Wine you install yourself, while TuxBlox bundles its own compatibility layer built for Roblox. Sober runs the Android version of Roblox instead.

**Does it work on Wayland?**

Yes. The launcher runs natively on Wayland, and Studio runs through XWayland.

**Why isn't there a distro package?**

TuxBlox updates itself whenever a release is published, which is not how a distribution's package manager expects to work.

**Can I run other Windows apps with it?**

No. TuxBlox only runs programs signed by Roblox or by TuxBlox itself.

**Is it free?**

Yes. TuxBlox is free and open source under GPL-3.0-or-later.

Additional questions are answered in [tuxblox.net/docs/getting-started/faq](https://tuxblox.net/docs/getting-started/faq).

## Contributing

Contributions are welcome! Read [CONTRIBUTING.md](CONTRIBUTING.md) before opening a pull request. If you use AI tools, also read [AGENTS.md](AGENTS.md) for the repository's AI policy.

To report a security vulnerability, **don't open a public issue**. See [SECURITY.md](SECURITY.md).

## Any Questions?

Join our [Discord server](https://tuxblox.net/discord) for support, development updates and discussion, or read the [documentation](https://tuxblox.net/docs).

## Legal & Disclaimer

- **TuxBlox is an independent, unofficial community project.** It is not affiliated with, authorized or endorsed by Roblox Corporation. Roblox is a trademark of Roblox Corporation.
- **TuxBlox's own code is licensed under GPL-3.0-or-later.**
- **This project includes a modified version of WineHQ's [Wine](https://gitlab.winehq.org/wine/wine) and parts of Valve's [Proton](https://github.com/ValveSoftware/Proton)**, which remain licensed under LGPL-2.1-or-later. TuxBlox's own code inside `compat/` (`compat/tuxblox/` and `compat/webkitgtk/bundle/`) is GPL-3.0-or-later.
- See [`third_party_licenses/`](third_party_licenses/) for the full licence text of all third-party code in this repository.
