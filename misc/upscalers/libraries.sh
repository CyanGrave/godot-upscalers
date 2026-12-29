#!/bin/bash
# Copies the NVIDIA and AMD libraries next to an executable: libraries.sh FOLDER
# They are not part of any Git repository. Their licence texts have to be shipped with a game.
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
TO="${1:-$HERE/godot/bin}"
SL="$HERE/sdk/streamline/bin/x64"
FFX="$HERE/sdk/fidelityfx/Kits/FidelityFX"
mkdir -p "$TO/licenses"
for f in sl.interposer sl.common sl.dlss sl.dlss_g sl.reflex sl.pcl nvngx_dlss nvngx_dlssg NvLowLatencyVk; do cp "$SL/$f.dll" "$TO/"; done
for f in loader upscaler framegeneration; do cp "$FFX/signedbin/amd_fidelityfx_${f}_vk.dll" "$TO/"; done
cp "$SL/nvngx_dlss.license.txt" "$SL/reflex.license.txt" "$TO/licenses/"
cp "$HERE/sdk/streamline/license.txt" "$TO/licenses/streamline.license.txt"
cp "$FFX/docs/license.md" "$TO/licenses/fidelityfx.license.md"
echo "Libraries copied to $TO"
