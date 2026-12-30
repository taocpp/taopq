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

# Exercise each example's startup and shutdown without contacting a server.
if [[ $source_dir == integration/* ]]; then
  status=0
  diagnostic=$(TAOPQ_CONNECTION_STRING=invalid_connection_option=1 timeout 5s "$executable" 2>&1 >/dev/null) || status=$?
  if [[ $status != 1 || $diagnostic != *invalid_connection_option* ]]; then
    echo "Expected $2 to reject invalid_connection_option on stderr (exit 1), got exit $status" >&2
    echo "$diagnostic" >&2
    exit 1
  fi
fi
