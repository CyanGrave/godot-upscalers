#!/bin/bash
# Downloads FSR 3.1 for Linux, built from our fork of AMD's SDK, into Engine/sdk/fidelityfx_linux.
# A game needs libamd_fidelityfx_vk.so next to its executable, and the license text has to be shipped with it.
set -e
VERSION=linux-v2.4.0-1
CHECKSUM=f8a8edd223b9f6fb6aebbd2196a86a925383ac14fcb93beb8593867a4fe12bfe
HERE="$(cd "$(dirname "$0")/.." && pwd)"
TO="$HERE/sdk/fidelityfx_linux"
URL="https://github.com/CyanGrave/FidelityFX-SDK-Linux/releases/download/$VERSION"
mkdir -p "$TO"
for f in libamd_fidelityfx_vk.so fidelityfx.license.md; do curl -sSfL -o "$TO/$f.new" "$URL/$f"; done
if ! echo "$CHECKSUM  $TO/libamd_fidelityfx_vk.so.new" | sha256sum -c --quiet; then
	rm "$TO"/*.new
	echo "The library is not the one that belongs to this engine."
	exit 1
fi
for f in libamd_fidelityfx_vk.so fidelityfx.license.md; do mv "$TO/$f.new" "$TO/$f"; done
echo "FSR 3.1 for Linux ($VERSION) is in $TO"
