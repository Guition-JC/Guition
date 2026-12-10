# Guition Boards Function Tests

English | [简体中文](README.md)

This ESP-IDF example uses ESP Board Manager to test the display, touch input, audio, SD card, BOOT button, HSV LED strip, and rotary encoder. The menu shows the tests supported by the selected board configuration. The interface defaults to English. You can select Chinese in menuconfig.

## Environment

Use ESP-IDF 6.1.x. In Bash, replace the path below with your ESP-IDF installation directory.

```sh
source /path/to/esp-idf/export.sh
idf.py --version
```

You can also install ESP-IDF 6.1 with the [ESP-IDF Installation Manager (EIM)](https://docs.espressif.com/projects/idf-im-ui/en/latest/). In each new terminal, run the activation script for your installed version and shell. For Bash or Zsh, for example, run

```bash
source ~/.espressif/tools/activate_idf_v6.1.sh
```

For Fish, run

```fish
source ~/.espressif/tools/activate_idf_v6.1.fish
```

## Board selection and configuration

From the example directory, set the chip target so Component Manager can resolve the dependencies. Then run `idf.py bmgr -b <board_id>` to generate the board configuration. Once generation succeeds, check the options in menuconfig and build. For an ESP32-2432S028 with resistive touch, run

```sh
idf.py set-target esp32
idf.py bmgr -b esp32_2432s028
idf.py menuconfig
idf.py build
```

For other boards, use the chip target and identifier listed under [Supported Boards](../../README_EN.md#supported-boards). Back up any custom settings before running `set-target`, which regenerates the configuration.

Check the touch variant and SD card options in menuconfig. The example enables `CONFIG_GUITION_SD_ENABLED` by default for boards that provide an SD interface. The ESP32-2432S028 configuration defaults to no touch input. Select the resistive touch variant for the hardware in the example above. The generated configuration determines which tests are available.

Select **Guition board function tests → Interface language / 界面语言** and choose **English** (default) or **中文**. For a preview target such as ESP32-S31, add `--preview` after `idf.py` in each command, for example `idf.py --preview set-target esp32s31`.

The JC3248W535 uses two full-frame buffers in PSRAM. Each 320×480 RGB565 buffer requires 307,200 bytes.

## Flashing and running the tests

Connect the board and replace `PORT` with its serial port.

```sh
idf.py -p PORT flash monitor
```

The standard flash command writes the application, partition table, and SPIFFS audio image. The speaker test needs the audio file from that image. Press `Ctrl+]` to exit the serial monitor.

On a board with touch enabled, tap a test to start it. With touch disabled, the example runs the tests in sequence with a three-second pause between tests. If a test fails, the example displays the reason, continues to the next test, and retries on the next cycle. A touch initialization failure in a touch-enabled configuration displays an error.

| Test | Operation and expected behavior |
| --- | --- |
| Display colors | The screen shows red, green, blue, white, and black for one second each, then returns to the menu. |
| Touch | Each touch draws a white dot on a black screen at the raw coordinates reported by the driver, including edge coordinates. The screen keeps the last 200 points across all fingers. Dots also appear over labels and buttons. Press and hold **Hold: Clear** to erase the dots or **Hold: Back** to return. |
| Record and play back | Records five seconds of audio into PSRAM, then plays it back. An error appears if memory is insufficient or the output device is unavailable. |
| Speaker | Plays the built-in melody from SPIFFS for about five seconds. |
| SD card | Reads the card's root directory, attempting to mount the card once if needed. Shows the first five directories sorted by name and omits regular files. On failure, the test reports the error code or filesystem error. |
| BOOT button | The indicator tracks the GPIO level and displays its numeric value. High is bright green and low is dark gray. The first stable change completes the test. In touch mode the indicator remains live until you return. In automatic mode the test waits up to five seconds and shows **Not triggered** on timeout. |
| HSV LED strip | On K718 and F318 boards, use the sliders to set hue (0–359°), saturation (0–100%), and brightness (0–100%). The entire strip and each slider's fill and handle show the selected color. Brightness defaults to 20%. After five seconds the test shows completion and the sliders remain active until you leave. Exiting turns the strip off. In automatic mode the strip cycles through colors for five seconds, then turns off. |
| Rotary encoder | On K718, K518, F118, and F318 boards, turn the knob to move the on-screen marker. The screen shows the direction and cumulative step count since entering the test. By default, phase B counts as +1 and phase A as −1 on all four boards. If the direction is reversed, swap the phase A and B pin assignments or reverse the default direction in the board configuration. The first turn completes the test. In touch mode you can keep turning the knob until you leave. In automatic mode the test waits up to five seconds and shows **Not triggered** if the knob has not turned. |

Use **Stop and back** to cancel recording, playback, or the BOOT test. Cancelling a recording discards the partial audio and skips playback. The interface distinguishes **Cancelled** from **Test completed**. Completion means the procedure finished. Check the display and sound yourself to confirm the hardware works as expected.

The Chinese build includes glyphs for static interface text. Missing glyphs in directory names appear as placeholders on the screen, and the serial monitor shows the full names. For the font and audio sources, licenses, and regeneration instructions, see the [asset documentation](assets/README.md).

## Flash capacity and build checks

The partition table fits boards with at least 4 MB of flash. It provides one 3 MB factory application partition and one 512 KB SPIFFS audio partition, with no OTA slots. The build checks that the application fits. Build each language configuration separately to check its size. SPIFFS contains only audio. The font is compiled into the application.
