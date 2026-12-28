#!/usr/bin/env bash
# Native Clang + Ninja build for checkpoint-based TAS search. Pass any extra
# CMake cache options (e.g. -DNMO_LUA_SOURCE_DIR=...) after the three paths.
# BTK_BALLANCE_BIN selects the native BTK CLI. LLVM_PROFDATA selects the merge
# tool. Set NMO_TAS_PROFILE to reuse a previously merged profile.
set -euo pipefail

if (( $# < 3 )); then
    echo "Usage: $0 BUILD_ROOT IVP_SOURCE GAME_DIR [CMAKE_OPTIONS...]" >&2
    exit 2
fi
src=$(cd "$(dirname "$0")/../../.." && pwd)
mkdir -p "$1"
build=$(cd "$1" && pwd)
ivp=$(cd "$2" && pwd)
game=$(cd "$3" && pwd)
shift 3
train="$build/libnmo-tas-train"
release="$build/libnmo-tas-pgo"
options=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DNMO_BUILD_SHARED=ON
         -DNMO_USE_CCACHE=ON -DNMO_ENABLE_CHECKPOINTS=ON "-DNMO_IVP_SOURCE_DIR=$ivp"
         # The first two let pool workers load each other's snapshots in place
         # of replaying commands. The others keep the shared physics pages small.
         -DNMO_COW_ENABLED=ON -DNMO_IVP_HANDLE_WORLD=ON
         -DIVP_COMPACT_WORLD_PAGES=ON -DIVP_WORLD_LZ4=ON
         -DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=ON -DIVP_X87_ARITHMETIC=OFF
         -DIVP_X87_ARITHMETIC_TRANSCENDENTAL=OFF -DIVP_ENABLE_X87_EMULATION=OFF "$@")
export CC=${CC:-clang}

build_cli() {
    local dest=$1
    shift
    cmake -S "$src" -B "$dest" "${options[@]}" "$@"
    cmake --build "$dest" --target nmo_cli --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-5}"
}

profile=${NMO_TAS_PROFILE:-}
if [[ -z $profile ]]; then
    btk=${BTK_BALLANCE_BIN:-btk}
    command -v "$btk" >/dev/null || { echo "Native btk CLI not found: $btk" >&2; exit 1; }
    profdata=${LLVM_PROFDATA:-llvm-profdata}
    if ! command -v "$profdata" >/dev/null && command -v xcrun >/dev/null; then
        profdata=$(xcrun --find llvm-profdata)
    fi
    command -v "$profdata" >/dev/null || { echo "llvm-profdata not found" >&2; exit 1; }
    build_cli "$train" -DNMO_PGO_PROFILE= "-DNMO_PGO_GENERATE_DIR=$train/profiles"
    # Use a fresh profile directory per run so old counters and search files
    # cannot affect a retrain. %m merges counters from repeated CLI launches.
    work=$(mktemp -d "$train/training.XXXXXXXX")
    # Use the newly built shared library and the matching source data even
    # when there is another nmo installed in the caller's environment.
    unset NMO_LIBRARY
    export NMO_DATA_DIR="$src/data"
    for level in 3 6; do
        workers=1
        if (( level == 6 )); then workers=4; fi
        log="$work/$level.log"
        status=0
        LLVM_PROFILE_FILE="$work/%m.profraw" "$btk" tas solve "$level" \
            --nmo "$train/cli/nmo" --game "$game" --sector 1 --last 1 \
            --workers "$workers" --tries 1100 --quick --no-replay --seeds 1 \
            --sector-beam 1 --backend pool --work "$work/level-$level" \
            >"$log" 2>&1 || status=$?
        # A bounded search that exhausted its trials still trained the engine.
        if (( status != 0 )) && ! { (( status == 1 )) && grep -q 'no way in .* tries' "$log"; }; then
            cat "$log" >&2
            exit "$status"
        fi
    done
    profile="$train/tas.profdata"
    "$profdata" merge -o "$profile" "$work"/*.profraw
fi

build_cli "$release" -DNMO_PGO_GENERATE_DIR= "-DNMO_PGO_PROFILE=$profile"
printf 'Optimized nmo: %s\n' "$release/cli/nmo"
