#!/usr/bin/env bash
# One-time setup for ESP32-S3 development (Linux / macOS).
#
# Fetches the pinned ESP-IDF submodule (sdk/esp-idf) and installs the ESP32-S3
# toolchains plus the ESP-IDF Python environment into .espressif/ inside this
# repo. Re-run it after changing the ESP-IDF version.
#
#   ./tools/setup.sh
set -euo pipefail

repo_root="$(cd "$(dirname "$0")/.." && pwd)"
export IDF_TOOLS_PATH="$repo_root/.espressif"
cd "$repo_root"

echo "==> Fetching ESP-IDF (sdk/esp-idf) and its submodules..."
git submodule update --init --depth 1 sdk/esp-idf
git -C sdk/esp-idf submodule update --init --recursive --depth 1 --jobs 8

echo "==> Installing ESP32-S3 tools into $IDF_TOOLS_PATH ..."
./sdk/esp-idf/install.sh esp32s3

echo
echo "Setup complete. In each new shell run:"
echo "    . ./tools/env.sh"
