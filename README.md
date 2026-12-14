# Fishery

A digital fish collection for ESP32 and ST7789 SPI displays. The Fishery macOS app runs virtual aquariums, manages collections, and connects to physical boards over USB-UART.

## Run the Mac app

Open [.build/Fishery.app](.build/Fishery.app) or build it with `./scripts/app.sh`. You need macOS 14 or later and Xcode. Use **+** to add a virtual or physical aquarium. New aquariums start empty. Firmware updates preserve existing collections.

The aquarium keeps a black background. Daylight brings moving shafts of light and small reflections. Some fish rest in shifts from 21:00 to 06:00. Anglers, morays, jellyfish and Abyss Crowns stay active. Sea stars live on the bottom. Visitors from a cached friend catalog carry the owner's avatar name. They never enter your inventory or count toward your guide.

The Mac supplies local time automatically when the device advertises `CAP CLOCK`. Standalone ESP32 devices use SNTP with a UTC+3 default. Before sync, the clock runs from the last saved whole hour, starting at noon on first boot. The command `CLOCK <Unix seconds> <UTC offset in minutes>` sets a session override. Use `GUIDE` to see discoveries, best catch and night mode.

**Fish Guide** shows a silhouette for each undiscovered species. Browse with Left and Right. OK toggles discovered colors. Legacy v1 fish remain in Collection. Existing v2 residents unlock their species and color on upgrade. Only landed catches set weight records. Without an account the guide stays on the device. Joining an account merges discoveries and per-species maxima through the encrypted account channel. Friends never receive this page.

**Breed** is the heart in the fish actions. Pick another adult with Left or Right and press OK. A free slot is required. The offspring inherits one parent's species, a parental palette, average dimensions, the first parent's fin shape and the second parent's pattern, with a 1 in 16 chance of a pattern mutation. Young start at 40% scale and reach adult size in 48 hours. Existing fish keep their size. The high bit of the variant byte marks offspring. The last three seed bytes carry the birth hour, including across portals.

Fishing has calm water, rain, storms and fog. Weather updates during aiming every five minutes and stays fixed throughout a cast. Storms increase the pull. The Sun Dragon is exclusive to daytime and the Abyss Crown to night.

Tap **OK** in the aquarium to open **Collection**, then use **Left** and **Right** to browse the fish in a loop. Tap **OK** again to open the selected fish's actions. Use **Left** and **Right** to highlight **Delete** or **Favorite**, then tap **OK** to apply it. Remove a fish from favorites before deleting it. Hold **OK** to go back from the actions to the carousel, then to the aquarium. Hold **OK** in the aquarium to open the main menu.

- **Standard** opens with Fishing, Collection, Decor, Account, Settings, Firmware and Fish Guide.
- **Dev** opens with Serial Reader, Flash Reader, Firmware, Settings, Account, Collection, Decor, Fish Guide and Fishing. The two readers are available on both physical and virtual Dev devices.

In a vertical list, **Left** goes up and **Right** goes down. Hold **OK** to return. Every scrollable firmware view must show a scrollbar on the right for vertical scrolling or along the bottom for horizontal scrolling. Use the shared `scrollbar` helper in `Sources/FishCore/aquarium.c`. Hide the track when everything fits.

**Account** starts with **New account** and **Join account**. Creating a profile gives it a random fish avatar and name, derived from a UUIDv4. To join, select **Join account** on the new device and bring the two aquarium windows together in Fishery as for a portal. On the signed-in aquarium, select the check mark with an arrow and press **OK**. The cross is selected by default. Hold **OK** to cancel. A request expires after one minute. Use **Add friend** with another signed-in aquarium the same way. Approve a login only on a trusted device. It receives the account key and can approve further logins.

For Wi-Fi pairing, close any active portal and open **Account → Wi-Fi search** on both signed-in aquariums. Use Left and Right to select each other. Press OK on each device, compare the six digits on both screens, then press OK on both only if they match. Hold OK to cancel. Search lasts 90 seconds and confirmation lasts 60 seconds. Existing friends and the same account are excluded. The limit is six friends.

During search, devices broadcast their public account ID, nickname and ephemeral X25519 public key on the LAN. Confirmations bind both profiles to the key exchange. After success, the final confirmation repeats for up to ten seconds to tolerate packet loss. Neither account login credentials nor local aliases are sent in discovery packets.

Choose **Account → My name** to set a public nickname of up to 12 characters. Left and Right select a row, OK enters it, then Left and Right pick a character and OK inserts it. Hold OK to leave a row or cancel editing. The bottom controls switch English and Russian, insert a space, delete one character and save. Saving an empty name restores the generated avatar name. Changes sync through the encrypted account and friend channels.

Open a friend's collection and press OK to set a private alias on this device. Save an empty alias to show the friend's own name again. A Wi-Fi icon beside a friend means an authenticated message arrived directly from that friend's account over the local network within the last 30 seconds. Cached data, account relays and ESP-NOW alone do not turn it on. QEMU guests on one Mac can discover each other locally. Allow Fishery local network access in macOS for communication with other Macs or ESP32 boards. Access point isolation can hide peers even when both devices have internet access.

**My fish** combines the live tank and the latest snapshots of your other devices. Select a friend below **Add friend** to browse their fish. Use the arrows to browse and hold **OK** to go back. These lists are read-only. Each physical fish remains in one local collection. Changes and transfers may take several exchanges to appear everywhere.

While a portal is open, ESP-NOW carries encrypted snapshots in fragments. After separation, ESP32 boards on the same local Wi-Fi network use UDP broadcasts on port 37921. Client isolation or broadcast filtering can prevent updates. The Mac app relays guest broadcasts on this port and directly between its own QEMU guests. Account login still requires proximity. There is no cloud service or standalone distance sensor.

The firmware shares contacts and cached catalogs between devices on one account. A friend gets only that account's fish over a separate shared key. Catalogs use AES-GCM and per-device boot and revision numbers. Incomplete packets and outdated revisions are ignored. Each device supports six friends and ten remote tank snapshots. When the NVS partition runs low, the firmware drops the optional disk cache and keeps remote snapshots in RAM until reboot. The profile, friend keys and local inventory remain in NVS. Back up flash only to trusted storage.

With the ESP-IDF environment active and the qemu profile built, run `python3 scripts/check_social.py` to test three temporary guests, including denial, login, persistence, friendship, deletion and authenticated LAN updates. Run `python3 scripts/check_social.py --wifi` for Wi-Fi discovery, cancellation, confirmation and persistence.

**Settings** starts with English and Russian. Press **OK** to save the selected language. The remaining rows show the saved panel, offsets, SPI, GPIO, button modes, battery configuration and saved network count. These rows are read-only. Pending changes are marked until reboot.

**Firmware** lists the update action, edition, platform, SDK, build date and time, active screen, UART speed, running partition, NVS usage and UUID. **OK** triggers updates only on the first row.

**Serial Reader** keeps 64 wrapped rows of Fishery UART commands and responses in RAM. Each row starts with `<` for received data or `>` for sent data. **OK** pauses capture or resumes at the newest entry. Key controls and host network notifications are omitted. Wi-Fi credentials and pairing keys are masked. The reader monitors the application protocol after boot.

**Flash Reader** reads the Fishery snapshot from NVS on entry. Scroll through storage usage, fish previews and decoration counts. **OK** switches between this view and the FISH1 text used in the Mac editor. Reopen to refresh. The reader never writes the snapshot or displays the radio journal.

**Fishing** starts on a pier. Move the target with **Left** and **Right**, then press **OK** to cast. Distance changes between casts. Watch for bubbles, then press **OK** when the float dips. An early press reels in an empty line. Tap in the direction of the arrow to counter the fish while the reel turns automatically. The arrow turns white during a tug. Repeated taps refresh the tug. When the fish turns, the tug ends and taps in the old direction are ignored. Hold **OK** to release. Decorations come in without a fight.

The catch card shows mass in kilograms and the chance per cast for the species and finish together. The badge uses the unrounded chance. Values that would round to 0.00% appear as <0.01%. The basket keeps the catch and the red cross releases it.

| Rarity | Minimum chance | Frame |
| --- | ---: | --- |
| Common | 0.60% | Grey |
| Uncommon | 0.25% | Green |
| Rare | 0.10% | Blue |
| Special | 0.02% | Purple |
| Legendary | 0.005% | Gold |
| Supreme | Below 0.005% | Red |


The catch card shows the encounter probability per cast, including the species and colorway for fish. Weight is a visual estimate from the dimensions. Choose **Keep** or **Release** with the arrows and confirm with **OK**. Only Keep adds the fish or object to inventory. Landing a fish also saves its discovery and any new weight record, even on release. A full inventory cannot overwrite an existing catch.

Fish account for 80% of casts. The anglerfish has a weight of four in the species table. The moon jelly is more common at night. Across all species, Gold occurs on 0.128%, RGB Hue Cycle on 0.08% and RGB Gradient on 0.04%. Rarer combinations pull harder and take longer to reel in. Decorations account for the remaining 20%, including crystal at 0.1% of all casts.

Open **Decor** from the main menu to browse twelve animated pixel art decorations with their available counts. Choose a decoration with **OK**, then use **Left** and **Right** to select one of 11 positions on the sand. Tap **OK** to place, replace, or remove the selected decoration. Hold **OK** to go back without applying the preview. Each kind can have up to 99 copies including placed items.

In the Mac preview, the on-screen buttons work like the device buttons. The arrow keys move the selection, Return selects, and Escape acts like holding OK.

The Wi-Fi icon beside the battery indicates internet access. With the battery hidden, the icon appears in the top-left corner. The ESP32 checks for a 204 response from `http://connectivitycheck.gstatic.com/generate_204` every 30 seconds while connected. During ESP-NOW transfers the physical board disconnects from Wi-Fi and hides the icon. QEMU uses the Mac’s connectivity check over HTTPS. Blocking that endpoint can hide the icon even when other sites work.

Use **Settings** to read and edit the device's flash configuration. Right-click a device in the sidebar to rename its local profile, select the upload profile, open USB & Flash, restart a running QEMU guest, or remove the profile. Removing a profile keeps its flash data. Physical profiles use the three ST7789 firmware builds.

In **USB & Flash**, a virtual profile reads and writes snapshots through QEMU's serial port. A physical profile connects over USB-UART. The lower-left terminal shows both received text and sent commands in order. **Raw RX** and **Hex RX** show received bytes alone. **Activity** includes app messages and QEMU diagnostics. The console keeps the most recent 256 KiB. Passwords and pairing keys in sent commands are hidden by default. The eye button shows them locally. The right pane lets you add fish, edit their design, dimensions, colors, and favorite status, or remove them from the snapshot. Use the **Decor** tab in the same pane to view installed and available copies, change totals, or return placed copies to the collection. Click **Apply to snapshot** after editing a fish. Click **Write…** to save the draft. The aquarium displays the saved snapshot. The app writes the file atomically. Physical profiles connect over USB-UART.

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

For two or more QEMU profiles, press **Play** on each and move the native SDL windows side by side. Keep the edges within 24 points and at least 24 points of vertical overlap. The portal opens automatically along the shared height. Firmware advertising `CAP PORTAL_RANGE` receives the top and bottom positions in thousandths of each screen height, so sliding one window vertically adjusts both edges without reconnecting. With current firmware on both devices, a fish approaching the shared edge crosses automatically when both aquariums are open and the receiving device has room. The two sides agree on a height within the overlap before departure. Use **Transport** to send a specific fish manually. Separating, minimizing or closing a window unlinks the pair. Existing collections are preserved. Fish that cannot fit through the opening turn back. If two starter fish share a genome, the newcomer gets a distinct route seed. Repeated packets for one transfer are acknowledged once without creating extra fish.

Arrange a horizontal chain with one neighbor on either side. Each middle screen advertises `CAP CHAIN` and uses two independent peer addresses and keys. The Mac app sends `RADIO_MAIN` and `RADIO_NEXT` using the same arguments as `RADIO_LINK`. The latter port uses `PORTAL_OTHER` and QEMU packets `AIR T2` and `AIR R2`. Adjacent displays can differ in size. Each device commits one crossing at a time. Automatic crossings alternate which side gets the first opportunity. Manual transport and account pairing use the primary neighbor. Update all participants before transferring new species or offspring. Older releases cannot decode those records.

In a focused QEMU window, **←** and **→** move the selection. Tap **↓** for **OK** or hold it for 550 ms for **Hold**. Return and Escape still work.

The Mac app receives window positions from the QEMU title bar extension. It sends `RADIO_LINK` and `RADIO_UNLINK` over serial and forwards the virtual radio packets between paired guests as `AIR TX` and `AIR RX`. Each profile has a stable simulated peer address. Firmware handles the transfer and saves both collections. You can follow the exchange in **USB & Flash**.

For a physical ESP32 pair, connect both USB serial ports in Fishery. Use **Open aquarium preview** in each physical device's sidebar context menu to open both aquarium windows. Bring the windows side by side to open the portal. Fishery uses USB to exchange interface addresses, configure a short-lived encrypted ESP-NOW peer, and open or close the portal. The same automatic crossing works over ESP-NOW. Select **Transport** on either ESP32 to send a specific fish. The serial console can also trigger a departure with `SEND 1`.

The fish record and its confirmation travel directly between the boards on Wi-Fi channel 1, without an access point. The source sends the record as the fish approaches the shared edge, so both displays can draw their halves of the crossing at the same time. The receiving board saves the fish before acknowledging it. After confirmation, the source finishes drawing the tail from a temporary copy in RAM. The source keeps its copy until it receives that acknowledgment, and retries the same transfer if the portal is reopened with the same board. OTA checks and radio portals take turns using the Wi-Fi interface.

For manual setup, `RADIO` reports the station MAC. Send `RADIO_LINK RIGHT 40 <peer MAC> <shared key>` to the left device and `RADIO_LINK LEFT 40 <peer MAC> <shared key>` to the right device. The device addresses need 12 lowercase hex digits and the same random key needs 32 lowercase hex digits. Use `RADIO_UNLINK` to close the portal. The original manual serial-only transfer commands remain available for older workflows.

## Install a BIN from the Mac app

Select a device and open **Firmware**. Choose a local `.bin` or paste a public GitHub repository, tagged release, or direct BIN link. **Search GitHub** starts with the Fishery repository. Choose a release asset and download it before installing. Fishery displays the version stored in the ESP-IDF application descriptor of the selected BIN. For a merged flash image, it shows the version and offset of each application it finds. The app verifies the asset's SHA-256 digest when GitHub provides one.

Choose **Application** and enter its hexadecimal address from the firmware's partition table, or choose **Full flash image** to write from address zero. On a physical ESP32, select the USB port. The app writes with esptool without erasing the entire chip. A full image can overwrite data in its address range.

A virtual ESP32 stores its own 4 MiB QEMU flash. Select **Standard** or **Dev** in the Firmware tab, then choose a local build or download the matching application BIN. New and existing Fishery aquariums use the same application at `0x120000` for the first OTA slot. For a new profile the app supplies the bootloader, partition table and initial OTA data. Build a QEMU profile before running `scripts/app.sh` to bundle these files. Installing an application leaves NVS and the active slot selection intact. Use **Play** in the sidebar to open the native QEMU SDL window. Closing the window stops QEMU. The Mac build script packages a private copy of Espressif QEMU with three title bar buttons when it finds an SDL2 build (set `QEMU_ESP32` before building). Fishery sends button presses, settings and collection commands over UART. The terminal in **USB & Flash** also accepts `KEY LEFT`, `KEY OK`, `KEY RIGHT`, and `KEY HOLD`. Third-party firmware needs to target classic ESP32 and may depend on hardware QEMU does not emulate. The standard Fishery GitHub release BINs target physical displays. Virtual BINs are named `fishery-virtual-<display>.bin` and `fishery-virtual-<display>-dev.bin`. Older full images can still be imported manually. They replace the entire device, including the UUID. **USB & Flash** reads and writes the running QEMU guest over its serial connection.

## Board settings in flash

The firmware stores a versioned 19-byte board configuration and a separate compact, ordered list of up to four Wi-Fi networks in the Fishery NVS partition. Neither is included in a fish snapshot. Language changes are saved immediately. On first boot with this format, the firmware imports a previously saved language and Wi-Fi network.

Open **Settings** after connecting a physical ESP32 or starting QEMU. **Read from flash** loads the board configuration and Wi-Fi list. **Save to flash** writes hardware settings together, and **Restart device** applies them. Wi-Fi edits save immediately. Select a saved network to edit its name or password, reveal the password with the eye button, or move the network up in the priority order. Serial commands appear in **USB & Flash**. Current Fishery firmware is required.

In the USB serial console or the QEMU serial console, use `CONFIG` to read the saved configuration, current battery level, and the pending restart flag. Use the commands below to change settings.

| Command | Arguments |
|---|---|
| `CONFIG BATTERY 1 ADC 34 100` | On/off (1/0), mode (ADC or FIXED), ADC1 GPIO, fixed percentage. FIXED can use GPIO -1. |
| `CONFIG DISPLAY 0 18 23 5 16 17 21 24 0 0 8` | Profile (0/1/2), SCLK, MOSI, CS, DC, reset, backlight, SPI MHz, X/Y offsets, display flags. CS, reset and backlight can be -1. |
| `CONFIG KEYS 25 26 27 0` | Left/OK/Right GPIOs and packed button modes. A GPIO of -1 disables its button. |
| `CONFIG REBOOT` | Restart to apply saved changes. |
| `CONFIG RESET` | Stage default board settings. The network list and fish data stay in place. |

Display flag values are 1 for swapped axes, 2 for mirror X, 4 for mirror Y, 8 for inversion, 16 for BGR, and 32 for active-low backlight. Add the values you need. The ST7789 is an SPI display. Its CS pin selects the display. QEMU uses the saved panel profile and has no physical pins.

Button modes use two bits each, with Left first, OK next, and Right last. Mode 0 is active-low with an internal pull-up, 1 is active-high with an internal pull-down, 2 is active-low with external bias, and 3 is active-high with external bias. Pack them as `left + 4 × ok + 16 × right`.

ADC mode reads through the configured ADC1 pin using the board's existing divider and calibration. The last measured percentage is stored at most every 30 minutes and only after a change of at least five percentage points. QEMU uses the saved percentage as a simulated reading.

Use `WIFI ADD <SSID>|<password>` to add or replace an entry, `WIFI LIST` to see the order, `WIFI DEL <number>` to remove one, and `WIFI CLEAR` to empty the list. An empty password is allowed for open networks. The `WIFI LIST` output omits passwords. `WIFI READ` deliberately reads the saved credentials over the local serial connection for the editor and encodes the fields in hex. The raw serial response includes these encoded credentials. Firmware validates a complete settings write against the snapshot read by the app so a stale save cannot overwrite a newer configuration. The firmware connects in list order and tries the next entry after a disconnect or connection timeout. During an ESP-NOW portal the station disconnects and reconnects when the portal closes. QEMU stores the list without connecting to Wi-Fi.

## Firmware information and Wi-Fi updates

The **Firmware** screen shows the running firmware version, used and available storage, and the full device UUID. A built-in virtual aquarium shows saved snapshot bytes and the remaining room in the snapshot format. Its **Check GitHub** action checks for a release from the Mac. A physical board shows the statistics from its Fishery NVS partition. The UUID is generated from ESP32 hardware randomness on first boot and is read-only. Normal firmware updates preserve it. Erasing the Fishery partition or the entire chip removes it.

To save Wi-Fi credentials, connect over USB and send `WIFI ADD <SSID>|<password>` in the serial console. Use an empty password for an open network. The Mac app masks credentials in its log. The ESP32 stores them in its local NVS. On the first row of **Firmware**, press **OK** to check for a newer GitHub release. When the screen shows **Install update**, press **OK** again to install it. The device verifies HTTPS, writes the inactive slot, and restarts. Rollback remains available until the new firmware finishes startup.

A board running the original partition table needs one normal USB flash with the new bootloader, partition table, and application. The Fishery NVS partition still starts at `0x110000`. Use the usual flash command without erasing the chip.

The updater selects the latest matching physical image by display and edition, such as `fishery-240.bin` or `fishery-240-dev.bin`. It only accepts a newer version from the same edition. The saved battery settings stay in place when installing the matching standard asset. Publish each asset from the matching ESP-IDF build and set its version in `CMakeLists.txt` before building.

## Build and flash the firmware

Fishery uses ESP-IDF 5.5.3. After [installing ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32/get-started/index.html), activate its environment and build a profile.

```sh
. /path/to/esp-idf/export.sh
./scripts/build-firmware.sh 240
./scripts/build-firmware.sh 240-dev
./scripts/build-firmware.sh qemu-dev
# Also supported: 135, 172, qemu, qemu-135 and qemu-172, each with optional -dev.
# Build all 12 application BINs under .build/firmware-bin
./scripts/package-firmware.sh
```

In Fishery, select the matching **Upload profile** from the device's sidebar context menu and the USB-UART port in **USB & Flash**. Then choose **Use local Fishery build** and **Upload** in **Firmware**. Fishery uses `esptool` from the build environment. You can also flash from a terminal.

```sh
idf.py -B .build/firmware-240 -D SDKCONFIG="$PWD/.build/firmware-240/sdkconfig" \
  -p /dev/cu.usbserial-XXXX flash
```

For a board that already has Fishery installed, click **Connect**, then **Read**. You can view and edit its collection in the snapshot editor. Before writing, the app checks that the original snapshot still matches the board's collection so changes from another session are preserved.

Builds use ESP-IDF size optimization with assertions enabled. Profile and catalog blobs store only populated entries. The reader also accepts previous fixed-size blobs. The guide stores a color mask and maximum catch mass in four bytes per species. The device clock checkpoints hourly.

The collection lives in a dedicated NVS partition named `fishery` at address `0x110000`. A regular firmware flash writes the bootloader, partition table, and application while preserving this partition. Erasing the entire chip deletes the collection. The firmware creates an empty collection when it first boots with an empty partition. It stores the snapshot as a single blob and returns `OK SAVED` after `nvs_commit`. If reading fails, the firmware reports the error and preserves the partition contents.

### Snapshot format and commands

A snapshot starts with `FISH1` followed by zero to 32 records of 25 characters each, with no separators. Each record contains 24 lowercase hexadecimal characters and a favorite flag of `0` or `1`. The 12-byte fish code stores the version, design, length, body depth, two appearance fields, a two-byte name index, and a four-byte swim path seed. Multibyte fields are big-endian. Both versions use the same table of 1,000 names. See [names.inc](Sources/FishCore/names.inc).

- For v1 fish, the appearance fields set the body and tail colors. Saved v1 fish keep their original appearance.
- For v2 fish, the fields select one of eight palettes for the species and one of 64 variations in fin shape, tail shape, and markings. The 24 silhouettes use solid pixel art with animated fins, patterned scales, pale bellies and a glint in each eye. The palette picker also offers hand-picked Gold, Platinum, Ruby, Sapphire, and Amethyst finishes, plus RGB Hue Cycle and RGB Gradient. Metals catch a moving stepped reflection and gems have angular facets. Hue Cycle switches the whole sprite between eight five-tone palettes. RGB Gradient moves those palettes in diagonal bands along the body. Both retain the silhouette, markings and fin rays. Special finishes give off brief, occasional sparks and can be caught or selected manually. The silhouettes and palettes are in [designs.inc](Sources/FishCore/designs.inc). In the editor, use **+** to add a random fish or a six-species sampler. The dice button regenerates a selected fish's design while keeping its name, favorite status, and swim path.

The stylized design details draw on [NOAA's Atlantic cod reference](https://www.fisheries.noaa.gov/species/atlantic-cod) and [MBARI's deep-sea anglerfish reference](https://www.mbari.org/animal/deep-sea-anglerfish/).

The optional inventory suffix uses `:d3` for extended counts or the new items, followed by twelve two-digit decimal totals and eleven two-digit hexadecimal slot keys. The reader also supports `:d1`, `:d2` and the original implicit starter inventory. A new empty device explicitly saves zero counts.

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

The launcher reuses `.build/aquarium-qemu.flash` across runs. It updates the application at address `0x120000` and preserves NVS. Set `FISHERY_QEMU_FLASH` to use a separate image. Enter `INFO` or `GET` in the QEMU terminal. Set `ESPTOOL=/path/to/esptool` to run the scripts without activating the ESP-IDF environment.

```sh
./scripts/check-core.sh
cc -std=c17 -O2 -I Sources/FishCore/include scripts/bench_render.c Sources/FishCore/fish.c Sources/FishCore/aquarium.c -lm -o .build/bench-render
.build/bench-render
swiftc -O Sources/Fishery/SerialHistory.swift scripts/check_serial_history.swift -o .build/check-history
.build/check-history
QEMU_ESP32=/path/to/qemu-system-xtensa python3 ./scripts/check_qemu.py
QEMU_ESP32=/path/to/qemu-system-xtensa python3 ./scripts/check_qemu.py 240 --dev
QEMU_ESP32=/path/to/qemu-system-xtensa python3 ./scripts/check_portal.py
QEMU_ESP32=/path/to/qemu-system-xtensa python3 ./scripts/check_chain.py
```

The QEMU test creates a temporary flash image, verifies menu navigation and favorite protection, checks that invalid and stale writes are rejected, and boots from the same image to confirm that the collection and language persisted. It saves a test frame to `.build/aquarium-qemu.ppm`.


The render benchmark prints the display size, band height, fish count and mean CPU microseconds per frame. An optional output filename collects RGB565 samples for byte comparison. The LCD task shares one prepared school across consecutive bands, retaining a direct renderer for low-memory operation. Hardware with enough free internal memory draws into a second buffer during the previous SPI transfer. Static menus skip redraws once animations finish. Serial history batches UI invalidations for up to 80 ms while command parsing, radio forwarding and input remain immediate.
