#!/bin/bash
# Run on the M5 under guard.py after preparation.
set -euo pipefail
mode=${1:?proof, owned or build}
log=$PWD/${2:?log directory}
kit=$(cd "$(dirname "$0")" && pwd)
test "$OPEN_HEAVY_KIND" = exclusive
unset SDKROOT CPATH LIBRARY_PATH
export GOFLAGS=-p=1 GOCACHE="$PWD/climb/go-cache"
export PATH="$PWD/climb/go/bin:$PWD/climb/tsrs:$PWD/depot_tools:/opt/homebrew/bin:$PATH"
export DEPOT_TOOLS_UPDATE=0 GOMAXPROCS=3 GOMEMLIMIT=4GiB
export RAYON_NUM_THREADS=2
# Chromium 160's bundled Python 3.11 does not honor PYTHON_CPU_COUNT.
# Both GRIT translation loading and output generation have their own pools.
export GRIT_DISABLE_MULTIPROCESSING=1
mkdir -p "$log"
cd src
cmp "$kit/args.gn" out/Open/args.gn
if [[ -f "$kit/shared-m5" ]]; then
  cmp "$kit/shared.py" out/Open/open-link.py
  grep -Fq 'open-link.py link' out/Open/toolchain.ninja
fi
# Siso creates a separate semaphore per Ninja pool, capped by local_jobs.
# Mac GN declares action, apple_bundle and link. The other three slots
# are default, console and scanner. Reject rules which would route local
# work through a separate rewrapper semaphore. Siso's native REAPI uses
# remote_wrapper on the worker, independent of use_remote_exec_wrapper.
find out/Open -name '*.ninja' -type f -print0 |
  xargs -0 awk -v shared="$(test -f "$kit/shared-m5" && echo 1 || echo 0)" '
    /^pool / {print $2}
    shared && /^[[:space:]]+pool[[:space:]]*=/ {print FILENAME; exit 1}
  ' | LC_ALL=C sort > "$log/pools"
cat "$log/pools"
printf '%s\n' build_toolchain_action_pool build_toolchain_apple_bundle_pool build_toolchain_link_pool |
  cmp - "$log/pools"
find build/config/siso -name '*.star' -type f -print0 |
  xargs -0 awk '/use_remote_exec_wrapper/ {print FILENAME; exit 1}'
export SISO_LIMITS=step=192,remote=160,local=1,scandeps=1,preproc=1,rewrap=1,fastlocal=0
flags=()
case "$mode" in
  owned)
    /opt/homebrew/bin/python3 "$kit/owned.py" "$log" > "$log/targets"
    targets=()
    while read -r target; do targets+=("$target"); done < "$log/targets"
    flags=(-k 0)
    ;;
  proof)
    # These four objects share a graph of generated files and host tools
    # with no Rust compiles. All compiler actions in this wave use Clang.
    targets=(obj/third_party/angle/angle_common/{Float16ToFloat32,MemoryBuffer,apple_platform_utils}.o
             obj/third_party/angle/angle_gpu_info_util/SystemInfo_macos.o)
    third_party/ninja/ninja -C out/Open -t commands "${targets[@]}" > "$log/commands"
    if grep -Eq 'rustc_wrapper|\.[sS] ' "$log/commands"; then exit 1; fi
    printf '%s\n' "${targets[@]}" > "$log/objects"
    # Exercise the exact generator which forked sixteen workers under
    # a single Siso action slot. Keep it out of the compiler replay list.
    targets+=(gen/ui/strings/grit/ax_strings.h)
    for obj in "${targets[@]}"; do rm -f "out/Open/$obj"; done
    ;;
  build) targets=(chrome) ;;
  *) exit 2 ;;
esac
third_party/siso/cipd/siso ninja -C out/Open -project=open-remote \
  -reapi_address=127.0.0.1:51051 -reapi_insecure -reapi_instance=default_instance \
  -reapi_grpc_conn_pool=8 -reapi_grpc_data_conn_pool=8 -strict_remote \
  -fs_state_compression_threads=2 -fast_local=false -local_jobs=1 -log_dir="$log" ${flags[@]+"${flags[@]}"} "${targets[@]}"
if [[ "$mode" == proof ]]; then
  /opt/homebrew/bin/python3 "$kit/verify-remote.py" "$log"
elif [[ "$mode" == build ]]; then
  test -x out/Open/Chromium.app/Contents/MacOS/Chromium
  echo "$PWD/out/Open/Chromium.app"
fi
