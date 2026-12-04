# jeep-gc-2010-tool

ESP32-S3 firmware, built with [ESP-IDF](https://github.com/espressif/esp-idf), Espressif's official SDK (HAL, drivers, FreeRTOS, toolchains).

## Layout

| Path | What |
| --- | --- |
| `firmware/` | The ESP-IDF application (`idf.py` runs from here) |
| `sdk/esp-idf/` | ESP-IDF, pinned as a git submodule (currently **v6.1.1**) |
| `tools/` | Setup and environment scripts |
| `.espressif/` | Toolchains and Python env, installed by `tools/setup.*` (git-ignored) |

## Prerequisites

- **Windows:** Git and Python 3.10+. Everything else (GCC, CMake, Ninja, OpenOCD, ...) is downloaded by the setup script.
- **Linux/macOS:** Git, Python 3.10+, plus the system packages listed in Espressif's [Linux/macOS setup guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/linux-macos-setup.html#step-1-install-prerequisites).

## One-time setup

```powershell
.\tools\setup.ps1        # Windows
```

```sh
./tools/setup.sh         # Linux / macOS
```

This fetches the ESP-IDF submodule (~0.7 GB) and installs the ESP32-S3 tools into `.espressif/` (~6.5 GB). The downloaded archives in `.espressif/dist/` (~1.5 GB) can be deleted once setup finishes.

## Every new terminal

```powershell
. .\tools\env.ps1        # Windows (note the leading ". ")
```

```sh
. ./tools/env.sh         # Linux / macOS
```

## Build, flash, monitor

```sh
cd firmware
idf.py build
idf.py -p COM5 flash monitor     # use your board's port, e.g. /dev/ttyUSB0 on Linux
```

Exit the monitor with `Ctrl+]`. Change project settings with `idf.py menuconfig`, then run `idf.py save-defconfig` to save them into `sdkconfig.defaults` (the generated `sdkconfig` is not committed).

## Updating ESP-IDF

```sh
git -C sdk/esp-idf fetch --depth 1 origin tag v6.1.2
git -C sdk/esp-idf checkout v6.1.2
./tools/setup.sh                 # or .\tools\setup.ps1
git add sdk/esp-idf              # commit the new submodule pointer
```
