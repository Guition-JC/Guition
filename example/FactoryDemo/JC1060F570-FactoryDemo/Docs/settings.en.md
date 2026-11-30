# Device settings and time

[中文](settings.md) | [Documentation index](README.en.md)

Open **Settings** from the desktop to adjust display, sound, connectivity, time and standby. Persistent settings are restored on subsequent starts. If an operation fails, follow the message on the page and check the associated hardware or network.

## Common settings

- **Display and sound**: adjust backlight, volume, mute and spectrum grid display. On JC1060F570C and JC8048F550, the status bar and power panel show the battery level as a bar. The status bar has separate switches for the charging icon and percentage. Both default to on and retain their settings across restarts. The level bar stays visible when the percentage is hidden.
- **Language and connectivity**: select the Chinese or English interface and turn Bluetooth on or off.
- **Fonts**: select the built-in font, or put `.ttf` files in `fonts/` at the SD card root and select one on the page. The built-in font is used if loading fails.
- **Weather**: choose the fields shown in the status bar. Configure the provider, city and key on the weather web page after connecting to a network; see [Network connections and web services](network.en.md).
- **Automatic standby**: choose off, 30 seconds, 1 minute, 2 minutes or 5 minutes. Standby can show a clock, photos or video; select the media and photo interval in settings.

## Battery estimate

Tap the battery icon or percentage to open the power panel. On JC1060F570C, **B estimate / supply** shows the estimated B terminal voltage and detected supply. Capacity is interpolated from corrected GPIO57 readings over 1.26–1.57 V on battery (measured at full brightness) or 1.30–1.63 V on external power. An unknown supply uses the battery calibration.

The panel also shows the GPIO57 ADC reading before board gain correction and the corrected BAT+ terminal voltage. Both are available on battery power. Keep the backlight and supply stable when comparing these values with a meter at GPIO57 and the battery terminals. `CONFIG_BATTERY_ADC_GAIN_PERMILLE` sets the pin voltage gain in parts per thousand. JC1060F570C uses 933. A value of 1000 selects unity gain. Two measured GPIO57 and BAT+ pairs were 1.56 V and 3.92 V, and 1.46 V and 3.66 V. Based on these readings, `CONFIG_BATTERY_CELL_MV_PER_PIN_V` is 2510, or 2510 mV at BAT+ per volt at the gain-corrected GPIO57 input.

JC8048F550 reads GPIO57 through a nominal 100 kΩ resistor from BAT+ and 68 kΩ to GND. The default conversion is 2471 mV/V. The battery estimation component's open-circuit voltage curve approximates capacity from the converted voltage. Use `CONFIG_BATTERY_JC8048F550_ADC_GAIN_PERMILLE` and `CONFIG_BATTERY_JC8048F550_CELL_MV_PER_PIN_V` to calibrate this board.

Standby holds the last displayed level. Sampling resumes after the restored backlight has been stable for 20 seconds, and the display moves toward the estimate by at most one percentage point per update.

## Time and time zone

The settings page can select the internal clock or the onboard RTC as the time source. If the RTC is unavailable, the page reports it and retains the internal clock. In the clock app, long-press to open clock settings, adjust the time zone and view synchronization and RTC status.

Network time synchronization requires Wi-Fi or Ethernet and access to an SNTP service:

1. Confirm that the device has an IP address.
2. Choose the immediate synchronization action in the time section of Settings.
3. Check synchronization status in clock settings. On failure, check network access, DNS and the SNTP service, then retry.

The current build uses `pool.ntp.org` as its SNTP server; the setting can be inspected in `sdkconfig`. After successful synchronization the program coordinates RTC time according to RTC status. Timekeeping while power is removed depends on the onboard RTC and its power supply.
