"""Compile real application sources with optional Board Manager headers unavailable.

Usage: python3 tests/test_optional_features.py build-s31-zh
Uses an existing ESP-IDF build's compiler and includes; never changes its sdkconfig.
"""
import json
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

def main():
    project = Path(__file__).resolve().parents[1]
    build = (project / (sys.argv[1] if len(sys.argv) > 1 else "build-s31-zh")).resolve()
    entries = json.loads((build / "compile_commands.json").read_text())
    config = (build / "config/sdkconfig.h").read_text()
    features = {
        "button": ("ESP_BOARD_DEV_BUTTON", "dev_button.h"),
        "gpio": ("ESP_BOARD_PERIPH_GPIO", "periph_gpio.h"),
        "sd": ("ESP_BOARD_DEV_FS_FAT", "dev_fs_fat.h"),
        "touch": ("ESP_BOARD_DEV_LCD_TOUCH", "dev_lcd_touch.h"),
        "backlight": ("ESP_BOARD_DEV_LEDC_CTRL", "dev_ledc_ctrl.h"),
        "codec": ("ESP_BOARD_DEV_AUDIO_CODEC", "dev_audio_codec.h"),
        "dac": ("ESP_BOARD_PERIPH_DAC", "periph_dac.h"),
        "led_strip": ("ESP_BOARD_DEV_LED_STRIP", "dev_led_strip.h"),
        "knob": ("ESP_BOARD_DEV_KNOB", "dev_knob.h"),
    }
    sources = {"app_main.c", "test_display.c", "test_storage.c", "test_audio.c", "test_accessories.c"}
    commands = [e for e in entries if Path(e["file"]).parent == project / "main"
                and Path(e["file"]).name in sources]
    assert len(commands) == len(sources), "Reconfigure the build before running this check"
    for scenario, disabled in [("baseline", []), *[(k, [k]) for k in features],
                               ("all_optional_disabled", list(features))]:
        with tempfile.TemporaryDirectory(prefix="guition-optional-") as directory:
            temp = Path(directory)
            altered = config
            for key in disabled:
                prefix, header = features[key]
                altered = re.sub(r"^#define CONFIG_" + prefix + r"\w*[^\n]*$", "", altered,
                                 flags=re.MULTILINE)
                (temp / header).write_text('#error "Disabled optional header was included"\n')
            (temp / "sdkconfig.h").write_text(altered)
            for entry in commands:
                args = shlex.split(entry["command"])
                clean = []
                skip = False
                for arg in args:
                    if skip:
                        skip = False
                        continue
                    if arg in ("-o", "-MF", "-MT", "-MQ"):
                        skip = True
                    elif arg not in ("-c", "-MD", "-MMD", "-MP"):
                        clean.append(arg)
                clean[1:1] = ["-I" + directory, "-fsyntax-only", "-Werror"]
                result = subprocess.run(clean, cwd=entry["directory"], capture_output=True, text=True)
                if result.returncode:
                    print(f"{scenario}: {Path(entry['file']).name}: FAIL", flush=True)
                    print(result.stderr)
                    sys.exit(result.returncode)
            print(f"{scenario}: five application sources PASS", flush=True)


if __name__ == "__main__":
    main()
