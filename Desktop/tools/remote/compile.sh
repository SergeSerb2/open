#!/bin/bash
# Run on the M5 under guard.py after preparation.
set -euo pipefail
mode=${1:?proof or build}
log=$PWD/${2:?log directory}
kit=$(cd "$(dirname "$0")" && pwd)
test "$OPEN_HEAVY_KIND" = exclusive
unset SDKROOT CPATH LIBRARY_PATH
export PATH="$PWD/climb/tsrs:$PWD/depot_tools:/opt/homebrew/bin:$PATH"
export DEPOT_TOOLS_UPDATE=0 GOMAXPROCS=3 GOMEMLIMIT=4GiB
export PYTHON_CPU_COUNT=2 RAYON_NUM_THREADS=2
mkdir -p "$log"
cd src
cmp "$kit/args.gn" out/Open/args.gn
# At this Siso revision each named pool has its own semaphore. The global
# step semaphore encloses all the pools, remote steps and local steps alike.
export SISO_LIMITS=step=6,remote=6,local=1,scandeps=1,preproc=2,rewrap=1,fastlocal=0
case "$mode" in
  proof)
    third_party/ninja/ninja -C out/Open -t targets all > "$log/targets"
    targets=()
    for lang in cxx objcxx; do
      while read -r obj; do targets+=("$obj"); done < <(
        awk -v lang="$lang" '$1 ~ /^obj\/base\/base\/.*\.o:$/ && $2 == lang {
          sub(/:$/, "", $1); print $1; if (++n == 2) exit
        }' "$log/targets")
    done
    test "${#targets[@]}" = 4
    printf '%s\n' "${targets[@]}" > "$log/objects"
    for obj in "${targets[@]}"; do rm -f "out/Open/$obj"; done
    ;;
  build) targets=(chrome) ;;
  *) exit 2 ;;
esac
third_party/siso/cipd/siso ninja -C out/Open -project=open-remote \
  -reapi_address=127.0.0.1:50051 -reapi_insecure -reapi_instance=default_instance \
  -reapi_grpc_conn_pool=8 -reapi_grpc_data_conn_pool=8 -strict_remote \
  -fs_state_compression_threads=2 -local_jobs=1 -log_dir="$log" "${targets[@]}"
if [[ "$mode" == proof ]]; then
  /opt/homebrew/bin/python3 "$kit/verify-remote.py" "$log"
  cd out/Open
  for obj in "${targets[@]}"; do
    cmd=$(../../third_party/ninja/ninja -t commands "$obj" | tail -1)
    [[ "$cmd" == ../../third_party/llvm-build/Release+Asserts/bin/clang++\ * ]]
    [[ "$cmd" == *" -o $obj"* ]]
    # Keep the original output name, working directory and response flags.
    cp "$obj" "$log/$(basename "$obj").remote"
    /bin/sh -ec "$cmd"
    cmp "$obj" "$log/$(basename "$obj").remote"
    shasum -a 256 "$obj" "$log/$(basename "$obj").remote"
  done
else
  test -x out/Open/Chromium.app/Contents/MacOS/Chromium
  echo "$PWD/out/Open/Chromium.app"
fi
