#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build-host-tests/accessories
cc -std=c11 -Wall -Wextra -Werror -Itests/accessories/stubs -DCONFIG_ESP_BOARD_DEV_LED_STRIP_SUPPORT=1 -DCONFIG_ESP_BOARD_DEV_KNOB_SUPPORT=1 tests/accessories/test_accessories.c -o build-host-tests/accessories/test_accessories
build-host-tests/accessories/test_accessories
cc -std=c11 -Wall -Wextra -Werror -Itests/accessories/stubs tests/accessories/test_disabled.c -o build-host-tests/accessories/test_disabled
build-host-tests/accessories/test_disabled
