#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build-host-tests/knob-driver
compile() {
    cc -std=c11 -Wall -Wextra -Werror -Wno-pointer-to-int-cast -Itests/knob_driver/stubs -Imanaged_components/espressif__knob/include "$@" tests/knob_driver/test_knob_driver.c -o build-host-tests/knob-driver/test_knob_driver
}
if [[ "${1:-}" == --factory-on-quadrature ]]; then
    # Diagnostic reproduction: the stock decoder must miss independent contacts.
    compile
    build-host-tests/knob-driver/test_knob_driver --directional-pulses
else
    compile
    build-host-tests/knob-driver/test_knob_driver
    for board in JC3636K718 JC3636K518 JC3636F118 JC3636F318; do
        echo "Checking $board directional pulses"
        compile "-DCONFIG_ESP_BOARD_${board}=1"
        build-host-tests/knob-driver/test_knob_driver --directional-pulses
    done
fi
