Merry Christmas everybody! 🎄 
This release is the biggest TuxBlox release in history, and this release includes the one thing everybody has been waiting for: **Roblox Player support**.

The Roblox app now runs through a macOS runtime instead of a Windows runtime, Studio is still unchanged.

We've also added a new Flatpak remote, so updating Flatpak builds should be easier now! To add the remote:
```bash
flatpak remote-add --if-not-exists tuxblox https://flatpak.tuxblox.net/tuxblox.flatpakrepo
```
Then just `flatpak update` will work.

We've also lowered the system requirements a lot, here are the full system requirements:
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

Before updating, we heavily recommend a full reinstallation of TuxBlox for maximum compatibility, there are MANY breaking changes in this release.

***

# Runtime 4.0.0
- **Added support for Roblox Player through a macOS runtime**
- Fixed web panels appearing off monitor when multiple monitors are present (Fixes #14 and #17)
- Fixed web panels failing to render on some systems that use Mesa
- Fixed Studio closing instantly on startup on some systems
- Fixed Virtual Desktop Mode not showing a window
- Fixed picking files outside the virtual drive
- Fixed issues with Studio's title bar
- Fixed Roblox Studio lagging during mouse movement on certain DPI levels
- Fixed a random memory overflow error (Fixes #15)
- Changed controller vibration to always be on
- Reduced the amount of debug output in session logs
- Removed unused APIs from the runtime bootstrapper

# Launcher 4.0.0
- **Added proper support for installing and launching Roblox Player**
- **Added a new design to the launcher interface**
- **Added an Engine page, which replaces the FastFlags page**
- Added CPU usage, memory usage and uptime to the sessions tab
- Added a built-in changelog viewer
- Added a **Report bug** button to sessions, which sends the session's logs and device information to TuxBlox
- Added a button to open a session's log in its own window
- Added the **Enable VSync** setting, on by default
- Added the **Parallel shader compilation** setting, on by default, which compiles shaders using all of your processor's cores
- Added the **Use Wine file manager for Studio** setting, which switches to Wine's integrated file manager instead of your own file manager
- Added the **DirectX Runtime** setting, which allows toggling between DXVK and wined3d for DirectX
- Added the **Clear client cache** button, which also shows how much space the cache uses
- Added the **Uninstall Roblox** button
- Added a setting to choose whether TuxBlox is the default app for Roblox links and files
- Changed the graphics API options to only offer OpenGL when your graphics driver doesn't support Vulkan 1.3
- Changed the crash report telemetry format and included more details, check our privacy policy: https://tuxblox.net/privacy
- Changed the launch buttons to no longer open the sessions tab
- Renamed the Detailed logging setting to Debug Mode
- Renamed the Wipe button to Reset the Runtime
- Updated the Spanish and Brazilian Portuguese translations
- Fixed the About page saying TuxBlox is up to date while an update is waiting
- Fixed the host's Qt environment variables being passed to the runtime and Roblox
- Fixed the session log viewer falling behind whenever logs rapidly fire
- Fixed one launch button disabling the other while Roblox is still launching
- Removed the FastFlags page
- Removed the Versions tab and manual version control for Roblox, now Roblox chooses your version
- Removed the Auto-Update Roblox setting, since Roblox now updates itself
- Removed the Enable Haptics setting, since vibration is now always on
- Removed the welcome tour
- Removed the seasonal theme

# Installer 3.6.0
- Changed third-party licenses to be installed as separate files instead of a single text file
- Removed the AppImage version of the installer, replaced by the full TuxBlox AppImage

# Studio MCP 2.3.0
- Added the Studio MCP server to the Flatpak and AppImage versions of TuxBlox
- Fixed MCP uploads from outside the virtual drive not resolving properly (Fixes #13)