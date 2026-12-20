#!/usr/bin/env bash
set -euo pipefail

export PKG_CONFIG_PATH="$1${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
version=$(sed -n 's/^#define TAO_PQ_VERSION "\(.*\)"/\1/p' include/tao/pq/version.hpp)
pkg-config --print-errors --exact-version="$version" taopq
pkg-config --print-requires taopq | grep -w libpq
pkg-config --static --libs taopq | grep -e '-ltaopq .*-lpq'

flags=$(pkg-config --cflags --libs taopq)
"${CXX:-c++}" -std=c++23 test/installation/main.cpp $flags -o "$2/pkg-config-consumer"
"$2/pkg-config-consumer"
