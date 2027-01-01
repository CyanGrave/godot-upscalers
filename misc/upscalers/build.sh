#!/bin/bash
# build.sh editor|template_release|template_debug [more scons options]
cd "$(dirname "$0")/../godot" || exit 1
E="$(cd .. && pwd)"
export PATH="$E/sdk/llvm-mingw/bin:$PATH"; unset MINGW_PREFIX MSYSTEM
T=$1; shift
exec "$E/sdk/venv/Scripts/python" -m SCons platform=windows arch=x86_64 target=$T module_mono_enabled=yes d3d12=no accesskit=no angle=no \
  use_mingw=yes use_llvm=yes cache_path="$(cygpath -m "$E/cache")" -j20 "$@"
