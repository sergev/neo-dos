#!/bin/zsh
# Builds Neo-DOS and starts it.
set -eu
cd -- "$(dirname -- "$0")"
exec make run
