#!/bin/zsh
# Builds Neo-DOS and starts it.
set -eu
cd -- "$(dirname -- "$0")"
python3 build.py
exec build/native-app/neo-dos
