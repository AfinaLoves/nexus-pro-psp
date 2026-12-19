#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p tests/build
if [[ -x /c/msys64/clang64/bin/clang.exe ]]; then
    export PATH="/c/msys64/clang64/bin:/usr/bin:$PATH"
fi
cc="${CC:-clang}"
flags=(-std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all)
run_test() {
    local name="$1"
    shift
    "$cc" "${flags[@]}" "tests/$name.c" "$@" -o "tests/build/$name"
    "tests/build/$name"
    echo "$name OK"
}
run_test audio_dsp_test -Isrc/plugins/audio src/plugins/audio/audio_dsp.c
run_test me_core_test -Isrc/plugins/me_core src/plugins/me_core/me_logic.c
run_test oc_math_test -Isrc/plugins/oc_bus src/plugins/oc_bus/oc_math.c
run_test audio_hooks_test -Itests/audio_mock -Isrc/plugins/audio -Isrc/plugins/me_core src/plugins/audio/audio_hooks.c src/plugins/audio/audio_dsp.c src/plugins/me_core/me_logic.c
run_test jp_test -DNEXUS_HOST_SIM src/i18n/i18n.c src/ui/renderer.c
run_test ram_budget_test
run_test pace_test
run_test barrier_test
run_test runtime_test -Isrc/plugins/hot_reload -Isrc/plugins/fps_unlock
ui_flags=(-DNEXUS_HOST_SIM -Itests/host -Isrc -Isrc/core -Isrc/ui
          -Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-global)
ui_sources=(src/ui/renderer.c src/ui/hud.c src/plugins/input_pro/input_pro.c
            src/plugins/graphs/graphs.c src/plugins/playtime/playtime.c)
run_test test_nexus_pro "${ui_flags[@]}" "${ui_sources[@]}" -lm
run_test profiles_test -DNEXUS_HOST_SIM -Itests/host -Isrc -Isrc/core -Isrc/plugins/oc_bus src/plugins/oc_bus/oc_math.c
run_test bridge_test "${ui_flags[@]}" "${ui_sources[@]}" \
    -Isrc/plugins/mod_loader -Isrc/plugins/hot_reload -Isrc/plugins/oc_bus \
    src/core/panels.c src/plugins/mod_loader/mod_loader.c src/core/config.c \
    src/ui/menu.c src/i18n/i18n.c tests/host/menu_devices.c

for mod in $(sed -n 's/^MODULES := waifufx //p' subplugins/Makefile); do
    "$cc" "${flags[@]}" "subplugins/$mod/unit_test.c" -lm -o "tests/build/$mod"
    "tests/build/$mod"
    echo "$mod OK"
done
