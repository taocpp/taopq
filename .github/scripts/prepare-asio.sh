#!/usr/bin/env bash
set -euo pipefail

root="${RUNNER_TEMP:?}/asio"
mkdir -p "$root/archives"
cd "$root"

fetch_archive() {
  local url=$1 checksum=$2
  local archive="archives/${url##*/}"
  if [[ ! -f $archive ]]; then
    curl -fsSL --retry 3 --remove-on-error "$url" -o "$archive"
  fi
  printf '%s  %s\n' "$checksum" "$archive" | sha256sum -c -
}

fetch_archive https://codeload.github.com/chriskohlhoff/asio/tar.gz/refs/tags/asio-1-27-0 \
  b31c63867daaba0e460ee2c85dc508a52c81db0a7318e0d2147f444b26f80ed7
fetch_archive https://archives.boost.io/release/1.82.0/source/boost_1_82_0.tar.bz2 \
  a6e1ab9b0860e6a2881dd7b21fe9f737a095e5f33a3a874afc6a345228597ee6
fetch_archive https://archives.boost.io/release/1.92.0/source/boost_1_92_0.tar.bz2 \
  5c1d40cb8e19adbf740a4ec2da35b3e58f3f5804b1dce44deb53df72193cbc6c

mkdir -p standalone boost-min boost-both
tar -xf archives/asio-1-27-0 -C standalone --strip-components=3 asio-asio-1-27-0/asio/include
tar -xf archives/boost_1_82_0.tar.bz2 -C boost-min --strip-components=1 boost_1_82_0/boost
tar -xf archives/boost_1_92_0.tar.bz2 -C boost-both --strip-components=1 boost_1_92_0/boost
