# Fishery

A digital fish collection for ESP32 and ST7789 SPI displays. The Fishery macOS app runs virtual aquariums, manages collections, and connects to physical boards over USB-UART.

## Run the Mac app

Open [.build/Fishery.app](.build/Fishery.app) or build it with `./scripts/app.sh`. You need macOS 14 or later and Xcode. Use **+** to add a virtual or physical aquarium. The first virtual aquarium starts with six fish.

The aquarium has a sand bed, bubbles rising from the bottom, and smaller bubbles released by the fish.

Tap **OK** in the aquarium to open **Collection**, then use **Left** and **Right** to browse the fish in a loop. Tap **OK** again to open the selected fish's actions. Use **Left** and **Right** to highlight **Delete** or **Favorite**, then tap **OK** to apply it. Remove a fish from favorites before deleting it. Hold **OK** to go back from the actions to the carousel, then to the aquarium. Hold **OK** in the aquarium to open the main menu with **Collection**, **Settings**, **Device**, and **Decor**. The device's **Settings** menu switches between English and Russian. Press **OK** to save the language. **Device** shows the firmware version, flash storage, and the device UUID.

Open **Decor** from the main menu to browse nine animated, outline decorations with their available counts. Choose a decoration with **OK**, then use **Left** and **Right** to select one of 11 positions on the sand. Tap **OK** to place, replace, or remove the selected decoration. Hold **OK** to go back without applying the preview. New aquariums start with three copies of each decoration. Existing snapshots retain their decoration counts and start with three tall kelp plants.

In the Mac preview, the on-screen buttons work like the device buttons. The arrow keys move the selection, Return selects, and Escape acts like holding OK.

Use **Settings** to rename a device or choose its display. Virtual profiles support additional ST7789 sizes, ST7735, ILI9341, and monochrome SSD1306. Physical profiles use the three ST7789 firmware builds.

In **USB & Flash**, a virtual profile uses its own file at `~/Library/Application Support/Fishery/<UUID>.flash`. The top-left pane reads and writes snapshots. The lower-left serial console shows logs and accepts commands. The right pane lets you add fish, edit their design, dimensions, colors, and favorite status, or remove them from the snapshot. Use the **Decor** tab in the same pane to view installed and available copies, change totals, or return placed copies to the collection. Click **Apply to snapshot** after editing a fish. Click **Write…** to save the draft. The aquarium displays the saved snapshot. The app writes the file atomically. Physical profiles connect over USB-UART.

## Wire the ST7789

The firmware targets a classic ESP32 DevKit with 4 MB of flash. Use this pinout for a 3.3 V display module with a CS line.

| ST7789 | ESP32 |
|---|---|
| GND | GND |
| VCC | 3V3 |
| SCL / SCK | GPIO18 |
| SDA / MOSI | GPIO23 |
| CS | GPIO5 |
| DC | GPIO16 |
| RST | GPIO17 |
| BL / BLK | GPIO21 if the pin is a backlight control input |

If your module powers its backlight LEDs separately, follow the module's documentation. Display pins are in [firmware/main/main.c](firmware/main/main.c). The `panels` table in [Sources/FishCore/fish.c](Sources/FishCore/fish.c) contains offsets and orientation. Offsets can vary between modules of the same size. The driver initializes RGB color order, inversion, and a 24 MHz SPI clock.

The physical buttons connect GPIO25 (Left), GPIO26 (OK), and GPIO27 (Right) to ground. They use internal pull-ups. The 550 ms hold threshold, debounce, display overrides, serial speed, and battery configuration are in the commented settings block near the top of [firmware/main/main.c](firmware/main/main.c).

### Optional battery indicator

Set `FISH_BATTERY` to `1` in the firmware settings or build with the CMake option `-D FISH_BATTERY=ON`. The indicator appears in the aquarium's top-left corner once a calibrated ADC reading is available. The default 1S configuration measures GPIO34 (ADC1 channel 6) through a 47 kΩ + 47 kΩ divider. Connect the grounds and use the divider between the cell and the ADC pin. Set the resistor values and empty/full cell voltages to match your hardware. The percentage is a voltage-based estimate. [Espressif ADC oneshot and calibration documentation](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32/api-reference/peripherals/adc_oneshot.html)

For a separate battery-enabled build, after activating ESP-IDF:

```sh
out="$PWD/.build/firmware-240-battery"
idf.py -B "$out" -D "SDKCONFIG=$out/sdkconfig" -D IDF_TARGET=esp32 \
  -D FISH_PANEL=0 -D FISH_BATTERY=ON build
```

Virtual aquariums in Fishery and QEMU display 100% by default. Physical battery measurement uses the ESP32 ADC.

## Move fish between aquariums

Click **Play** beside a device to open its aquarium in a separate window. Bring two virtual displays side by side. The portal spans the shared part of their water edges. Fish that reach the opening continue through at their usual speed and at the closest height that fits. The passage stays open while the windows are adjacent.

To move a specific fish, open its actions and select **Transport** while another aquarium is alongside. Only that fish is shown during the crossing. The source returns to its collection and the destination restores its previous screen.

For an ESP32 pair, use the serial console at 115200 baud. Keep both displays in the aquarium view.

1. Send `LINK RIGHT 40` on the left device and `LINK LEFT 40` on the right. The number gives the opening's height as a percentage measured from the top of each display. Use different percentages if the panels are vertically offset.
2. Send `SEND 1` on the source to move the first fish. Wait for `FISH <record>` after it swims out.
3. Send `RECEIVE <record>` on the destination. After it replies `OK RECEIVED`, send `RELEASE <record>` on the source.

The source retains the fish in flash until `RELEASE`. Use `UNLINK` to close the opening and restore a pending departure on the source. If the destination already confirmed receipt, complete the transfer with `RELEASE` before unlinking.

On the source, **Transport** can start the departure in place of `SEND`. On the destination, use `RECEIVE <record> FAST` for the solo arrival.

## Device information and Wi-Fi updates

The **Device** screen shows the running firmware version, occupied and available space in the Fishery NVS partition, and the full device UUID. The UUID is generated from ESP32 hardware randomness on first boot and is read-only. Normal firmware updates preserve it. Erasing the Fishery partition or the entire chip removes it.

To save Wi-Fi credentials, connect over USB and send `WIFI <SSID>|<password>` in the serial console. Use an empty password for an open network. The Mac app masks credentials in its log. The ESP32 stores them in its local NVS. On **Device**, press **OK** to check for a newer GitHub release. When the screen shows **Install update**, press **OK** again to install it. The device verifies HTTPS, writes the inactive slot, and restarts. Rollback remains available until the new firmware finishes startup.

A board running the original partition table needs one normal USB flash with the new bootloader, partition table, and application. The Fishery NVS partition still starts at `0x110000`. Use the usual flash command without erasing the chip.

The updater selects the latest release asset by display profile (`fishery-240.bin`, `fishery-135.bin`, or `fishery-172.bin`). Battery-enabled builds look for a matching `-battery.bin` asset. Publish each asset from the matching ESP-IDF build and set its version in `CMakeLists.txt` before building.

## Build and flash the firmware

Fishery uses ESP-IDF 5.5.3. After [installing ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32/get-started/index.html), activate its environment and build a profile.

```sh
. /path/to/esp-idf/export.sh
./scripts/build-firmware.sh 240
# Other panels: ./scripts/build-firmware.sh 135 or 172
```

In Fishery, select the matching display in **Settings**, open **USB & Flash**, select the USB-UART port, and click **Flash ESP32…**. Fishery uses `esptool` from the build environment. You can also flash from a terminal.

```sh
idf.py -B .build/firmware-240 -D SDKCONFIG="$PWD/.build/firmware-240/sdkconfig" \
  -p /dev/cu.usbserial-XXXX flash
```

For a board that already has Fishery installed, click **Connect**, then **Read**. You can view and edit its collection in the snapshot editor. Before writing, the app checks that the original snapshot still matches the board's collection so changes from another session are preserved.

The collection lives in a dedicated NVS partition named `fishery` at address `0x110000`. A regular firmware flash writes the bootloader, partition table, and application while preserving this partition. Erasing the entire chip deletes the collection. The firmware creates a sample collection when it first boots with an empty partition. It stores the snapshot as a single blob and returns `OK SAVED` after `nvs_commit`. If reading fails, the firmware reports the error and preserves the partition contents.

### Snapshot format and commands

A snapshot starts with `FISH1` followed by zero to 32 records of 25 characters each, with no separators. Each record contains 24 lowercase hexadecimal characters and a favorite flag of `0` or `1`. The 12-byte fish code stores the version, design, length, body depth, two appearance fields, a two-byte name index, and a four-byte swim path seed. Multibyte fields are big-endian. Both versions use the same table of 1,000 names. See [names.inc](Sources/FishCore/names.inc).

- For v1 fish, the appearance fields set the body and tail colors. Saved v1 fish keep their original appearance.
- For v2 fish, the fields select one of eight palettes for the species and one of 32 variations in fin shape, tail shape, and markings. There are 16 silhouettes, drawn as colored outlines with markings and transparent interiors. The palette picker also offers hand-picked Gold, Platinum, Ruby, Sapphire, and Amethyst gradients, plus RGB Hue Cycle and RGB Gradient. Hue Cycle applies one shifting HSV hue across the whole fish. Gradient runs through the same color wheel from tail to head. Both animate continuously. Special finishes give off brief, occasional sparks and are selected manually. The outlines and palettes are in [designs.inc](Sources/FishCore/designs.inc). In the editor, use **+** to add a random fish or a six-species sampler. The dice button regenerates a selected fish's design while keeping its name, favorite status, and swim path.

The stylized design details draw on [NOAA's Atlantic cod reference](https://www.fisheries.noaa.gov/species/atlantic-cod) and [MBARI's deep-sea anglerfish reference](https://www.mbari.org/animal/deep-sea-anglerfish/).

USB-UART runs at 115200 baud with 8N1 framing. End each command with a newline.

| Command | Response or action |
|---|---|
| `INFO` | Protocol version, display dimensions, and NVS status |
| `DEVICE` | Running firmware version, read-only UUID, used and available NVS bytes |
| `WIFI <SSID>\|<password>` | Save Wi-Fi credentials for firmware updates |
| `GET` | Current snapshot |
| `KEY LEFT`, `KEY OK`, `KEY RIGHT` | Move left, select, or move right in the current screen |
| `KEY HOLD` | Open the main menu or go back |
| `UI` | Current screen, language, selection, and battery reading |
| `HELP` | List of commands |
| `PUT <previous snapshot> <new snapshot>` | `OK SAVED` after writing, or `ERR STALE` if the collection has changed |

## Run ESP32 in QEMU

Use [Espressif QEMU](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/tools/qemu.html) to run the firmware with emulated flash. The `qemu` profile draws the same 240×240 frames to Espressif's virtual RGB framebuffer. The physical board sends ST7789 commands over SPI.

```sh
./scripts/build-firmware.sh qemu
QEMU_ESP32=/path/to/qemu-system-xtensa ./scripts/qemu.sh
```

The launcher reuses `.build/aquarium-qemu.flash` across runs. It updates the application at address `0x10000` and preserves NVS. Set `FISHERY_QEMU_FLASH` to use a separate image. Enter `INFO` or `GET` in the QEMU terminal. Set `ESPTOOL=/path/to/esptool` to run the scripts without activating the ESP-IDF environment.

```sh
./scripts/check-core.sh
QEMU_ESP32=/path/to/qemu-system-xtensa python3 ./scripts/check_qemu.py
```

The QEMU test creates a temporary flash image, verifies menu navigation and favorite protection, checks that invalid and stale writes are rejected, and boots from the same image to confirm that the collection and language persisted. It saves a test frame to `.build/aquarium-qemu.ppm`.
