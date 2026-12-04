# jeep-gc-2010-tool

ESP32-S3 firmware for the [Waveshare ESP32-S3-RS485-CAN](https://docs.waveshare.com/ESP32-S3-RS485-CAN) board, built with [ESP-IDF](https://github.com/espressif/esp-idf), Espressif's official SDK (HAL, drivers, FreeRTOS, toolchains). The board's pin map is in [firmware/main/board.h](firmware/main/board.h).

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

## Phone display

The board runs its own Wi-Fi network. Join **JeepFuel** (password `grandcherokee`; change both under `idf.py menuconfig` > *Jeep GC tool*) and open **http://192.168.4.1**. The page refreshes once a second. Add it to your home screen for one-tap access. The network has no internet, so tell your phone to stay connected if it asks.

## VS Code

Uses the **CMake Tools** and **C/C++** extensions; the ESP-IDF extension isn't needed. Run the one-time setup first.

1. Open the repo folder. When CMake Tools asks for a kit, pick **ESP-IDF (ESP32-S3)**. If it doesn't ask, open the command palette (`Ctrl+Shift+P`) and run *CMake: Select a Kit*. The kit runs `tools/env.bat` to load the toolchain.
2. Build with **F7** or the *Build* button in the status bar. Optimization comes from `sdkconfig`, so the only build variant is `sdkconfig`.
3. To flash, set the status-bar build target to `flash` and build, or run the task **ESP-IDF: flash + monitor** (command palette > *Tasks: Run Task*). The serial monitor and menuconfig are tasks because they need an interactive terminal. The port is auto-detected; set the `ESPPORT` environment variable to pin it.

CMake Tools and `idf.py` share `firmware/build/`, so you can mix them freely.

## Updating ESP-IDF

```sh
git -C sdk/esp-idf fetch --depth 1 origin tag v6.1.2
git -C sdk/esp-idf checkout v6.1.2
./tools/setup.sh                 # or .\tools\setup.ps1
git add sdk/esp-idf              # commit the new submodule pointer
```
