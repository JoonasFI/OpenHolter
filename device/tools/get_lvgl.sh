#!/bin/sh
# Fetches LVGL 9.5.0 (MIT) into third_party/lvgl. Both the firmware and the simulator build it from there.
set -eu
cd "$(dirname "$0")/.."
if [ -d third_party/lvgl ]; then
  echo "third_party/lvgl is already there"
  exit 0
fi
mkdir -p third_party
git clone --depth 1 --branch v9.5.0 https://github.com/lvgl/lvgl.git third_party/lvgl
