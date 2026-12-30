#!/usr/bin/env bash
set -euo pipefail

if (( $# < 3 || $# > 4 )); then
  echo "Usage: $0 SOURCE_DIR EXECUTABLE database|standalone [TIMEOUT]" >&2
  exit 2
fi

source_dir=$1
build_dir="$PWD/build/$source_dir"
executable="$build_dir/$2"
limit=${4:-30s}

case "$3" in
  database)
    command=(cmake "-DEXAMPLE=$executable" -P test/run_example.cmake)
    ;;
  standalone)
    command=("$executable")
    ;;
  *)
    echo "Unknown execution mode: $3" >&2
    exit 2
    ;;
esac

cmake -S "$source_dir" -B "$build_dir" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$RUNNER_TEMP/taopq"
cmake --build "$build_dir"
timeout "$limit" "${command[@]}"
