# Keyboard input

PS/2 and Bluetooth share one controller and TRS-80 matrix implementation.
The Bluetooth HTTP API implements the controls in `html/main.ts`. The
`trs-io-pp` defaults enable a Bluedroid host for Classic HID and BLE HID over
GATT. Other board configurations leave the Bluetooth controls hidden.

## Classes and ownership

| Class | Files | Responsibility |
| --- | --- | --- |
| `Keyboard` | `keyboard.h/.cpp` | Abstract device interface: initialize, poll, select layout, submit held physical keys and explicit repeats |
| `Ps2Keyboard` | `ps2_keyboard.h/.cpp` | Own FabGL PS/2 controller, preserve scan-code identity, forward native typematic events |
| `BluetoothKeyboard` | `bt_keyboard.h`, `bt.cpp` | Own Bluetooth pairing, scanning, reconnect task, callbacks and transport state |
| `KeyboardController` | `keyboard_controller.h/.cpp` | Combine devices, detect shortcuts, queue configuration characters, repeat and block keys held on UI exit |
| `TrsKeyboardMatrix` | `trs_keyboard_matrix.h/.cpp` | Map named virtual keys to TRS rows, apply Shift overrides and send changed rows |
| `HidKeyMapper` | `bt_layout.h/.cpp` | Translate decoded HID usages through FabGL layouts and track Caps/Num Lock |
| `BluetoothHttpApi` | `bt_http.h/.cpp` | Parse requests and serialize status snapshots without owning radio state |

`keyb.cpp` owns application-lifetime device instances, wires the controller
to `spi_send_keyb()` and the RTOS clock, and implements the existing free
functions in `include/keyb.h`. Existing application callers need no changes.
The Bluetooth implementation object is allocated in `begin()`, after
NVS and PSRAM initialization. Its task and registered callbacks live for the
application lifetime. There is one host; GAP/GATT callback registration
requires a single instance pointer because those APIs have no context argument.

Each input update is a snapshot mapping physical IDs to translated virtual
keys. PS/2 uses scan codes, including the extended-key prefix; Bluetooth uses
HID usages. A held key changing case or layout therefore keeps its identity.
The controller handles native and synthesized repeat through a device
capability, without depending on the transport type. The matrix combines
both devices, so releasing or disconnecting one cannot release the other's keys.

The controller serializes updates from the PS/2 poller and Bluetooth callback
with its own mutex. It returns pending actions to `check_keyb()`, which calls
reset/configuration code outside that lock. The injected matrix writer runs
under the controller lock and must not re-enter it. Bluetooth callbacks own
the device mutex before submitting input; the controller never calls back
into a device. HTTP uses typed commands and copied status values, and performs
JSON serialization and network output after the Bluetooth mutex is released.

`init_bt()` has C linkage. Call it after settings (NVS), SPI, and the FPGA
have been initialized. The application startup already does this. Bluetooth
operations run on a separate task so that scanning and pairing do not block
the web server.

## Web protocol

| Method | Path | JSON request |
| --- | --- | --- |
| GET | `/bt/status` | No body |
| POST | `/bt/scan` | `{}` |
| POST | `/bt/pair` | `{"addr":"01:23:45:67:89:ab"}` from the latest scan |
| POST | `/bt/unpair` | `{}` |

Every successful request returns the same status object:

```json
{
  "available": true,
  "paired": false,
  "connected": false,
  "name": "",
  "activity": 0,
  "passkey": 0,
  "message": "Select a keyboard to pair",
  "found": [{"addr":"01:23:45:67:89:ab","name":"Keyboard","rssi":-40}]
}
```

Activity is `0` for idle, `1` for scanning, and `2` for pairing. `passkey`
is the code to type on the keyboard followed by Enter, or zero when no code
is pending. Results are sorted by decreasing RSSI. Operational errors use
`message` in a 200 response, allowing the client to continue polling.
Incorrect HTTP methods return 405. Builds without Bluetooth omit the routes.

The selected address, transport, BLE address type, and name survive reboot
in NVS; Bluedroid stores the bond keys. The host retries a disconnected
keyboard every ten seconds. Unpair removes the selection and Bluetooth bond.

Keyboard input reports are decoded using their HID report descriptors,
including compact reports without a reserved byte, larger key arrays, and
keyboard bitmaps. Additional trailing bytes are ignored; truncated and
rollover reports retain the previous held-key state. Keys from distinct
report IDs and maps are combined. Consumer-control reports are ignored.
The configured FabGL layout is honored. Both keyboards share the
existing TRS-80 mapping and `spi_send_keyb()` output. Disconnecting Bluetooth
releases its keys while preserving keys held on PS/2.

Both keyboards share Ctrl-Alt-Del reset and F5 configuration handling. Reset
fires once per chord; F5 opens the UI only in supported video modes. Either
keyboard can navigate and type in that UI without a PS/2 keyboard attached.
Bluetooth input supports held-key repeat and Caps Lock there. While the UI
is active its keystrokes are kept out of the FPGA keyboard matrix. Ordinary keys held
when leaving the UI must be released before they reach the emulated machine.

## Host verification

Run the keyboard routing, configuration and HTTP tests with:

```sh
python3 components/keyb/tests/run_keyb_test.py
```

The harness compiles the production controller, matrix, PS/2 adapter, HID
decoder, HID layout mapper, HTTP handler, and FabGL layout/ASCII conversion.
It replaces the radio endpoint, PS/2 hardware, SPI, clock and HTTP transport
with fakes, and runs with AddressSanitizer and UndefinedBehaviorSanitizer.
It checks shortcuts with either keyboard or both, native/synthesized repeat,
timer wraparound, configuration entry/exit, unavailable devices, physical-key
identity across modifier changes, extended PS/2 keys, and the HTTP contract.
The real TRS-LIB menu, keyboard callback and screen renderer are also compiled
and exercised in 64- and 80-column modes. Tests hold Down without releasing it
and verify that selection and FPGA screen writes change before key-up or repeat.
Configuration redraws use synchronous polling SPI transfers under one lock
per range, avoiding an interrupt and task wakeup for each character byte.
The SPI packet and locking test compiles the actual `main/spi.cpp` with fake
driver endpoints. It checks address byte order, all display data, range
locking and error cleanup:

```sh
python3 components/keyb/tests/run_spi_display_test.py
```

The Bluetooth stack itself still requires verification on the ESP32 with a
physical keyboard.

The descriptor decoder has a host test that needs no ESP32 or Bluetooth stack:

```sh
c++ -std=c++17 -Wall -Wextra -Werror components/keyb/bt_hid.cpp \
  components/keyb/tests/bt_hid_test.cpp -o /tmp/bt_hid_test
/tmp/bt_hid_test
```

## Build and partition layout

Bluetooth keyboard support is included in the standard PocketTRS build.
`BOARD` defaults to `trs-io-pp`; no separate build target or directory is needed:

```sh
make build
```

ESP-IDF retains existing settings in `build/sdkconfig`. If that file predates
the Bluetooth defaults, back it up and regenerate it once:

```sh
mv build/sdkconfig build/sdkconfig.before-bt
make build
```

Reapply any custom build settings from the backup as needed.

The dual-mode firmware exceeds the original 1.5 MiB application slots.
`partitions-pp.csv` supplies two 2.25 MiB OTA slots within the 16 MiB flash.
Size optimization and disabling optional Wi-Fi IRAM optimizations make room
for the Bluetooth stack. Bluetooth host allocations prefer PSRAM.

Devices using the original 1.5 MiB slot layout require a full flash, including
the new partition table and filesystem images. Back up stored files first:
the new layout moves both OTA and filesystem partitions. An app-only OTA
update cannot perform this migration. MiniTRS shares `partitions-pp.csv` and
therefore also uses the larger slots.
