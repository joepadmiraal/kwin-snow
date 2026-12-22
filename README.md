# Snow

Snow is a native C++ KWin effect for KDE Plasma. It makes snow fall over the
desktop and accumulate on the top edges of windows and panels.

![Snow effect preview](docs/images/snow-effect.png)

Snow also settles on the top edge of ordinary windows:

![Snow settled on a window](docs/images/snow-on-window.png)

The effect is disabled by default after installation. Enable it in **System
Settings → Desktop Effects → Appearance → Snow**, then use the gear button to
configure it.

## What it does

- Snow can land on windows, panels, and the desktop ground.
- Fling a snowy window sideways and the snow wears off its trailing corner (can be switched off).
- Snow can fall in front of windows, or only on the desktop behind them.
- Density, flake style, wind, depth, melting, and frame-rate caps are configurable.
- Snow is suspended while the session is locked or idle, and while a fullscreen window is active.
- Optionally, snow only falls between two dates of the year, such as November 15 to January 15.

## Supported platforms

The first supported package targets are x86_64 builds of:

| Platform | KDE/Plasma and KWin line | Package |
| --- | --- | --- |
| Ubuntu/Kubuntu 26.04 LTS | Plasma 6.6, KWin 6.6.x | `.deb` from the [release page](../../releases) |
| Debian 13 (trixie) | Plasma 6.3, KWin 6.3.x | `.deb` from the [release page](../../releases) |
| Fedora KDE 45 | Plasma 6.8, KWin 6.8.x | `.rpm` from the [release page](../../releases) |
| Arch Linux | Rolling Plasma/KWin, currently 6.7.x | Arch package from the [release page](../../releases) |

## Installation

On Ubuntu/Kubuntu or Debian, install the `.deb` built for your distribution
with `apt` (or open it in Discover):

```sh
sudo apt install ./kwin-effect-snow-*.deb
```

On Fedora KDE, first bring the system fully up to date. This downloads the
updates and installs them during a reboot, not underneath your running desktop:

```sh
sudo dnf upgrade --refresh --offline
sudo dnf offline reboot
```

Do not skip this. The package needs the KWin version it was built against, so
on an outdated system installing it also upgrades much of Plasma while you are
using it, which can take down the desktop halfway through.

Then install the `.rpm` with `dnf` (or open it in Discover). Only use the
package built for your Fedora release:

```sh
sudo dnf install ./kwin-effect-snow-*.rpm
```

On Arch Linux, install the `.pkg.tar.zst` with `pacman`:

```sh
sudo pacman -U kwin-effect-snow-*.pkg.tar.zst
```

There is no package for your distribution or release? Then
[build from source](#build-from-source).

After installation, enable Snow under **System Settings → Desktop Effects →
Appearance**. KWin may need to be restarted, or you may need to log out and
back in, before a newly installed plugin appears.

### Compatibility

Snow is a native C++ KWin plugin, not a standalone application. KWin does not
provide a stable ABI for third-party native effects, so a Plasma or KWin
upgrade can require a new package build. These packages are distribution- and
KWin-line-specific; they are not universal KDE 6 binaries.

## Build from source

Follow these steps if there is no [package](#supported-platforms) for your
distribution. You need KWin 6.3 or newer, Qt 6.8 or newer, and KDE Frameworks
6.13 or newer.

### 1. Install the build dependencies

Debian, Ubuntu, and distributions based on them:

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
    extra-cmake-modules libdrm-dev libwayland-dev wayland-protocols \
    qt6-base-dev qt6-declarative-dev kwin-dev \
    libkf6config-dev libkf6configwidgets-dev libkf6coreaddons-dev \
    libkf6i18n-dev libkf6kcmutils-dev libkf6windowsystem-dev
```

Fedora:

```sh
sudo dnf install cmake ninja-build gcc-c++ extra-cmake-modules \
    libdrm-devel libepoxy-devel \
    qt6-qtbase-devel qt6-qtdeclarative-devel kwin-devel \
    kf6-kconfig-devel kf6-kconfigwidgets-devel kf6-kcoreaddons-devel \
    kf6-ki18n-devel kf6-kcmutils-devel kf6-kwindowsystem-devel
```

Arch Linux and distributions based on it:

```sh
sudo pacman -S --needed base-devel cmake ninja extra-cmake-modules \
    qt6-base qt6-declarative vulkan-headers kwin \
    kconfig kconfigwidgets kcoreaddons ki18n kcmutils kwindowsystem
```

On other distributions, install a C++20 compiler, CMake, Ninja, and the
development packages for:

- KWin
- Extra CMake Modules (ECM)
- Qt 6: Base and Declarative
- KDE Frameworks 6: Config, ConfigWidgets, CoreAddons, I18n, KCMUtils, and WindowSystem

If one is missing, the next step stops and names it.

### 2. Build and install

Run this from the root of the source tree:

```sh
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX=/usr \
    -DSNOW_QT_PLUGIN_DIR="$(qmake6 -query QT_INSTALL_PLUGINS)"
cmake --build build-release
sudo cmake --install build-release
```

This installs two files into the system's Qt plugin directory, which is where
KWin looks for effects. Log out and back in, then enable Snow under **System
Settings → Desktop Effects → Appearance**.

### After a KWin upgrade

Snow only loads into the KWin version it was built against. If it disappears
after a Plasma upgrade, delete the `build-release` directory, repeat step 2,
and log out and back in.

### Uninstall

Keep the `build-release` directory if you want to uninstall this way, because it
holds the list of installed files:

```sh
sudo xargs rm < build-release/install_manifest.txt
```

## Development

To work on Snow itself, install the [build dependencies](#1-install-the-build-dependencies),
then make a debug build and run the tests:

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

The full development workflow is described in
[`docs/development.md`](docs/development.md).

### Try changes safely

Because this is a compositor plugin, the recommended development loop uses a
nested KWin session rather than the live desktop:

```sh
tools/dev.sh --panel
```

This builds and installs the plugin into the local prefix, starts an isolated
nested compositor, and runs a Plasma panel inside it. Close the nested window
to stop the session. Run `tools/dev.sh --help` for output, scale, application,
and debugging options.

Use `tools/install-live.sh` only for final verification on real hardware.

Architecture decisions and the vocabulary used by the project are documented
in [`CONTEXT.md`](CONTEXT.md) and [`docs/adr/`](docs/adr/).

## License

Snow is distributed under the GNU General Public License, version 2 or later.
See [`LICENSE`](LICENSE).
