#!/bin/sh
set -e
cd "$(dirname "$0")/.."
if [ "$1" = "--bios" ]; then
    make run-bios
else
    make run
fi
