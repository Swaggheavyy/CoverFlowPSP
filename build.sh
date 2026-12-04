#!/bin/bash
# Builds EBOOT.PBP with the pspdev toolchain (Linux / WSL).
# Usage: ./build.sh            (expects the SDK in ~/pspdev, or $PSPDEV)
set -e
cd "$(dirname "$0")"
export PSPDEV="${PSPDEV:-$HOME/pspdev}"
export PATH="$PSPDEV/bin:$PATH"
make "$@"
