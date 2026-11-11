#!/bin/sh
set -e
cd "$(dirname "$0")/.."
make -j"$(nproc)" "$@"
