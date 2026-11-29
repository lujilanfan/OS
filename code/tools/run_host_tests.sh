#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
build_dir=$(mktemp -d /tmp/lab6-host.XXXXXX)
trap 'rm -rf "$build_dir"' EXIT HUP INT TERM
includes='-Ilibs -Ikern/debug -Ikern/process -Ikern/trap -Ikern/mm -Ikern/schedule -Ikern/driver'
cc=${HOSTCC:-gcc}
$cc -D__riscv_xlen=64 -std=gnu99 -fno-builtin -g -O1 -Wall -Wextra \
    -Wno-unused-parameter $includes tools/host_support.c tools/test_lab6.c \
    tools/test_rr_stride.c kern/schedule/default_sched.c \
    kern/schedule/default_sched_stride.c -o "$build_dir/rr-stride"
"$build_dir/rr-stride"
$cc -D__riscv_xlen=64 -std=gnu99 -fno-builtin -g -O1 -Wall -Wextra \
    -Wno-unused-parameter $includes tools/host_support.c tools/test_rbtree.c \
    libs/rbtree.c -o "$build_dir/rbtree"
"$build_dir/rbtree"
$cc -D__riscv_xlen=64 -std=gnu99 -fno-builtin -g -O1 -Wall -Wextra \
    -Wno-unused-parameter $includes tools/host_support.c tools/test_basic.c \
    kern/schedule/sched_basic.c kern/schedule/sched_cfs.c libs/rbtree.c \
    -o "$build_dir/basic-cfs"
"$build_dir/basic-cfs"
