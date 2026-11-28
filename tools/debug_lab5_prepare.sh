#!/usr/bin/env bash
# Build a private, source-level-debuggable QEMU. Never installs over /usr/bin.
set -euo pipefail
debug_dir="${LAB5_QEMU_DEBUG_DIR:-$HOME/.local/src/lab5-qemu-debug}"
mkdir -p "$debug_dir"
cd "$debug_dir"
if [[ ! -s qemu-8.2.2.tar.xz ]] || ! xz --test qemu-8.2.2.tar.xz 2>/dev/null; then
    curl --fail --location --retry 3 https://download.qemu.org/qemu-8.2.2.tar.xz \
        --continue-at - --output qemu-8.2.2.tar.xz
fi
if [[ ! -d qemu-8.2.2 ]]; then
    tar -xf qemu-8.2.2.tar.xz
fi
mkdir -p python
if [[ ! -x python/bin/ninja ]]; then
    python3 -m pip install --target "$debug_dir/python" ninja \
        "$debug_dir/qemu-8.2.2/python/wheels/meson-1.2.3-py3-none-any.whl"
fi
export PYTHONPATH="$debug_dir/python${PYTHONPATH:+:$PYTHONPATH}"
export PATH="$debug_dir/python/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
mkdir -p build
cd build
if [[ ! -f build.ninja ]]; then
    ../qemu-8.2.2/configure --target-list=riscv64-softmmu --enable-debug \
        --disable-werror --disable-docs --disable-gtk --disable-sdl \
        --disable-vnc --disable-curses --disable-opengl --disable-virglrenderer \
        --disable-tools --disable-guest-agent --disable-slirp --disable-curl \
        --disable-capstone
fi
ninja -j"${LAB5_QEMU_JOBS:-8}" qemu-system-riscv64
./qemu-system-riscv64 --version
printf '\nRun from Lab5 after building the hello kernel:\n'
printf 'python3 tools/debug_lab5.py --qemu %q --source %q\n' \
    "$debug_dir/build/qemu-system-riscv64" "$debug_dir/qemu-8.2.2"
