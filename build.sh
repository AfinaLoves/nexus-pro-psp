#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
if [[ -x /c/pspdev/bin/psp-gcc.exe ]]; then
    export PSPDEV="C:/pspdev"
    export PATH="/c/pspdev/bin:/c/msys64/clang64/bin:/usr/bin:$PATH"
else
    export PSPDEV="${PSPDEV:-/usr/local/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
make "$@"
make -C subplugins "$@"
