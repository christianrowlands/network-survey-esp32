# NS Scout firmware

ESP-IDF firmware that turns an ESP32 board into a passive Wi-Fi and BLE
survey sensor for the Network Survey app. The board talks to the phone over
BLE as described in [`docs/protocol.md`](../docs/protocol.md).

## Supported boards

| Board id | Board | Chip | 5 GHz | Status LED | BOOT button | Flash | Tested on hardware |
|---|---|---|---|---|---|---|---|
| `esp32c5-devkitc1` | Espressif ESP32-C5-DevKitC-1 | ESP32-C5 | yes | RGB, GPIO27 | GPIO28 | 8 MB | yes |
| `xiao-esp32c5` | Seeed Studio XIAO ESP32-C5 | ESP32-C5 | yes | yellow, GPIO27 | GPIO28 | 8 MB | no, pins unverified |
| `lilygo-tdisplay-c5` | LILYGO T-Display C5 | ESP32-C5 | yes | none, the screen replaces it | GPIO28 | 16 MB | no, display UI in development |
| `esp32c6-devkitc1` | Espressif ESP32-C6-DevKitC-1 | ESP32-C6 | no | RGB, GPIO8 | GPIO9 | 8 MB | no, pins unverified |
| `esp32s3-devkitc1` | Espressif ESP32-S3-DevKitC-1 | ESP32-S3 | no | RGB, GPIO48 | GPIO0 | 8 MB | no, pins unverified |
| `esp32c3-devkitm1` | Espressif ESP32-C3-DevKitM-1 | ESP32-C3 | no | RGB, GPIO8 | GPIO9 | 4 MB | no, pins unverified |

All six build. Only the ESP32-C5-DevKitC-1 has been run on hardware; the
other pin maps (LED, button, the XIAO's battery and GPS pins) come from vendor
documentation. [`docs/hardware.md`](../docs/hardware.md) has the full pin maps,
GPS wiring, battery and enclosure notes.

Each board has a `boards/<board id>.defaults` file (target, flash size,
partition table, board choice). Pins and the board model live in the "Network
Survey board" Kconfig menu (`components/board/Kconfig`), so a custom board only
needs a new defaults file. ESP32-S3-DevKitC-1 v1.1 boards have the LED on
GPIO38: set `CONFIG_NS_BOARD_LED_GPIO_NUM=38`.

## Build

Install [ESP-IDF v6.0.1](https://docs.espressif.com/projects/esp-idf/en/v6.0.1/)
and activate it in your shell. Then, from the repository root:

```sh
scripts/build-all-targets.sh                     # every board
scripts/build-all-targets.sh esp32c5-devkitc1    # one board
```

Output goes to `dist/<board id>/`:

- `network-survey-board-<board id>.bin`: merged image, flash at offset 0.
- `network-survey-board-<board id>-app.bin`: app image for OTA updates.
- `manifest.json`: manifest for the web installer (ESP Web Tools format).

To work on one board with `idf.py` directly (from `firmware/`):

```sh
B=esp32c5-devkitc1
idf.py -B build/$B -DSDKCONFIG=build/$B/sdkconfig \
       -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;boards/$B.defaults" build
idf.py -B build/$B -p PORT flash monitor
```

## Flash a merged image

```sh
python -m esptool --chip esp32c5 -p PORT write-flash 0x0 \
    dist/esp32c5-devkitc1/network-survey-board-esp32c5-devkitc1.bin
```

Use the chip of your board (`esp32c5`, `esp32c6`, `esp32s3`, `esp32c3`).

## LED and button

| LED | Meaning |
|---|---|
| Short blue blink every 2 s | Idle, waiting for a phone |
| Solid blue | Phone connected |
| Green, 1 Hz | Surveying |
| Cyan, fast blink | Pairable: no bonds yet, or the pairing window is open |
| Magenta, 2.5 Hz | Firmware update |
| Red double blink | Error |
| White, rapid flash for 2 s | All bonds deleted |

On boards with a single-color LED the same on/off patterns are used.

| BOOT button | Action |
|---|---|
| Hold about 3 s | Open the 60 s pairing window |
| Press within 5 s after power-up and hold about 10 s | Delete all bonds |

The board keeps one bond by default: pairing a new phone in the window
replaces the old phone's bond. To allow more phones, raise
`CONFIG_BT_NIMBLE_MAX_BONDS` (and `CONFIG_BT_NIMBLE_MAX_CCCDS`, about 8 per
bond). Pairing rules are in `docs/protocol.md` section 3.

Holding BOOT while the board powers up or resets starts the chip's ROM
download mode instead of the firmware, so press it just after power-up.

## Screen (LILYGO T-Display C5)

The T-Display C5 has no status LED; its 170 x 320 screen shows the same
states in words, with the LED's colors. Hold the board with the screen facing
you and the USB-C connector at the bottom (`CONFIG_NS_DISPLAY_FLIP` turns it
180 degrees; the button hints follow). The hints along the bottom edge sit
above the buttons.

### When it is lit

- **Lit** for one timeout (20 s, `CONFIG_NS_DISPLAY_TIMEOUT_S`) after
  power-up, after any button press, and when the pairing window opens, a
  phone pairs, the bonds are deleted, a firmware update starts, something
  fails to start or the battery drops to 10 %. It stays lit while the pairing
  window is open, during an update with a phone connected and while a button
  is held. Connecting, disconnecting and starting or stopping a survey do not
  light it: Android connects only while it needs the Scout, so these happen
  often.
- **On battery**, after the timeout the screen goes fully dark; press a
  button to see the status. An optional heartbeat flash (below, off by
  default) shows that it is on.
- **On USB power**, after the timeout the Status page stays on, dimmed to
  `CONFIG_NS_DISPLAY_AMBIENT_BRIGHTNESS` (step 2 of 16; 0 makes it go dark
  instead). It never flashes. Plugging in while dark dims it up; unplugging
  while dimmed makes it dark.

A press on a dark or dimmed screen only lights it, on the Status page: that
press's release, and any hold after it, do nothing else.

### Buttons

| Button | Lit screen | Dark or dimmed screen |
|---|---|---|
| IO0 (left of USB-C), press | Next page | Light the screen |
| IO0, hold | From 0.5 s a panel fills; at 3 s the Scout turns off (next section) | Light the screen only |
| BOOT (right of USB-C), press | Screen off: dark on battery, fully dark on USB until the next button press, event or replug | Light the screen |
| BOOT, hold 3 s | Open the pairing window (as on the other boards; a panel shows the progress) | The same |
| BOOT, press within 5 s of start and hold 10 s | Delete all bonds | The same |

An IO0 press is a release within 0.5 s; a longer hold never turns the page.
While starting, both presses are ignored. During an update, IO0 presses are
ignored and a hold shows "Can't turn off during an update". While the
pairing window is open, BOOT's press does nothing (the window keeps the
screen on). While the automatic-off countdown shows, any press cancels it
and does nothing else.

### Pages

IO0 cycles Status, Survey (only while surveying) and This Scout.

| Status page | Shows |
|---|---|
| Starting | Firmware version; why it turned off last time; "You can let go" while the power-on hold is still down |
| Ready to pair | No phone yet, or the pairing window with its countdown, and what to tap in the app |
| No phone / Connected | Idle, with what to do next and a summary of the last survey |
| Surveying | Distinct access points, clients and Bluetooth devices with their rate per minute, when records last reached the phone, and a strip of the channels visited at 2.4 and 5 GHz |
| Phone away | Time left before the Scout stops the survey and how much is not sent yet. With an app that acknowledges records that is up to 4 hours (`CONFIG_NS_ORPHAN_MAX_MIN`), or sooner when the phone's location history runs out or storage fills; with older apps, 5 minutes |
| Updating | Percent of the image received; keep it powered and near the phone |
| Problem | Part of the Scout did not start, and how to restart it |

The Survey page shows frames per second with a 100 s history, records sent,
the share not sent yet, the phone's signal, GPS satellites and whether BLE is
scanned. This Scout lists the firmware version, paired phones, battery
voltage, the current drawn (a 5 minute average on battery) or charging,
battery time left and uptime. The battery percent at the top comes from the
board's AXP2602 fuel gauge, which also fills `BoardStatus.battery_mv`, so
both apps show the Scout's battery.

### Heartbeat

Off by default: on battery the screen stays fully dark until a button press
or an event, and a button press shows the status. With
`CONFIG_NS_DISPLAY_HEARTBEAT=y`, while the screen is dark on battery a 48 px
dot at the top end of the screen flashes for 100 ms (a double flash is on 100 ms, off 150 ms, on 100 ms). The
first matching row wins:

| State | Dot | Every |
|---|---|---|
| Problem | Red, double | 5 s |
| Surveying, phone away | Amber, double | 5 s |
| Surveying | Green | 5 s |
| Updating with no phone | Magenta | 5 s |
| Connected, idle | Blue | 10 s |
| No phone, or not paired | White | 10 s |

At 10 % battery or less the dot turns red and keeps its rhythm. There is no
flash on USB power (the screen stays dimmed instead), or while off. So no
flash for 10 s means off or flat. It costs about 0.3 to 2 mA on average
(estimate). `CONFIG_NS_DISPLAY_HEARTBEAT_BRIGHTNESS`, `_ACTIVE_S` and `_IDLE_S` set its
brightness and periods.

For power measurements, `CONFIG_NS_DISPLAY_LOG_CURRENT` logs the fuel
gauge's average battery current every 60 s with the screen state and
backlight step (it then reads the gauge every 2 s, also while dark).

### Code

The screen code is in `components/display`:

- `display_model*.c` decide what each page says, `display_format.c` and
  `display_stats.c` format values and keep the short histories (host tests in
  `test/host/display`; `make -C test/host/display render` draws every screen
  to PNG with the real view code).
- `screen_ctl.c` is the button map and the lit, dimmed and dark states with
  the turn-off flow (host tests in `test/host/screen_ctl`), and
  `heartbeat_model.c` picks the heartbeat (`test/host/heartbeat`).
- `display.c` runs the task, `display_sample.c` reads the board's state,
  `display_power.c` feeds the power policy, `display_view.c` draws with LVGL,
  `display_heartbeat.c` flashes the dot and `display_lcd.c` drives the panel
  and backlight.

Boards without a screen do not build LVGL.

## Turning it off and on (T-Display C5)

IO0 is also the power button. Off is a soft-off: the ESP32-C5 sleeps in deep
sleep and IO0 wakes it (`CONFIG_NS_POWER_OFF`, on by default for this board;
it needs a second button on an LP GPIO, GPIO0 to GPIO6, with an external
pull-up).

| Gesture | Result |
|---|---|
| Hold IO0 for 3 s, starting on a lit screen | Turns off. A press on a dark or dim screen only wakes it, so a pocket cannot turn it off. Letting go early cancels. |
| Hold IO0 for about 2 s while off | Turns on. The screen lights within about half a second with "Keep holding", then shows "Turning on". A shorter press shows "Off" and how to turn it on for 2 s, then goes back to sleep before any radio starts (`CONFIG_NS_POWER_ON_HOLD_MS`, 1.5 s from the wake). |
| Reset (pinhole), or connect the battery | Starts at once, no hold needed |
| Plug in USB-C while off | Nothing: USB power does not wake it (the battery charges) |

Turning off stops a survey, sends the records still buffered to a connected
phone for up to 3 s, tells the phone it is turning off (`BoardStatus.state`
`BOARD_STATE_OFF`), disconnects and then sleeps. "Turning off" shows for at
least 1.5 s (3 s when it turns off by itself), with a reminder to unplug the
GPS when one was seen. If a survey would lose unsent records (the phone is
away and part of the survey is not sent yet) the screen asks "Turn off?"
first: press IO0 again to turn off, press BOOT to cancel; it cancels by
itself after 10 s. It cannot turn off during a firmware update.

It also turns off by itself:

- after 30 minutes on battery not in use: no survey, no pairing window, no
  update, no button press and no command from a phone
  (`CONFIG_NS_AUTO_OFF_MIN`, 0 turns this off). A connected phone that sends
  nothing, such as an app left in the background, does not keep it on: the
  30 minutes count from the phone's last command, or from the disconnect. The
  screen shows a 60 s countdown first; any button or phone command cancels
  it, and a connected phone is told the Scout is turning off. When a survey
  has stopped (the phone's Stop, or the phone was away) and records the
  phone has not acknowledged are still stored, the Scout first waits up to
  2 hours from the stop (`CONFIG_NS_AUTO_OFF_HOLD_MIN`), advertising, so the
  phone can collect them (apps with acked delivery only; `docs/protocol.md`
  section 5). Boards without PSRAM decline acked delivery, so this never
  applies to them.
- when the battery reaches 5 % (`CONFIG_NS_POWER_CRITICAL_PERCENT`) or drops
  below 3.40 V, twice in a row, on battery. This protects the cell from deep
  discharge while it sits switched off.

The reason shows on the next Starting screen. A button that stays pressed
(in a bag) is treated as stuck after 8 s from a wake or 15 s into a hold:
the board then sleeps until it is let go instead of waking over and over.

Developers: the USB serial console disconnects when the board turns off,
and the serial port reappears when it turns on again. At each boot the
console prints the power trail (`components/power/power_trace.h`): the
reset reason, what woke the board, and the last 32 power events kept in NVS
(an alive note every 5 min, the automatic off countdown, each step of a
turn-off), so a board that would not turn back on shows how far it got. A
task that starves the idle task for 5 s restarts the board
(`CONFIG_ESP_TASK_WDT_PANIC`) instead of leaving it unreachable. Soft-off
draw and the GPS caveat are in `docs/hardware.md`.

## Crash dumps

A crash (a panic, or the task watchdog above) saves a dump of every task's
stack to the `coredump` partition, and the next boots log
`main: crash dump in flash: task <name> at PC <address>` until it is erased
or replaced by the next crash. To read it, plug in USB and run, with the
build folder (or the release's `network-survey-board-<board>-<version>.elf`)
of the firmware that crashed:

```sh
idf.py -B build/<board> -p <port> coredump-info
```

It prints the crashed task's backtrace with file and line, and every other
task's. Erase it afterward with
`esptool erase-region 0x620000 0x10000` (8 MB table; `0x3E0000` on 4 MB).
A dump takes about 9 KB of the 64 KB partition. The partition was added
after v0.1.0, at the end of the table: a board updated over the air keeps
its old table and runs the same, without dumps, until it is flashed over
USB.

## GPS (optional)

A GPS receiver that sends NMEA 0183 (GGA and RMC, any talker) at 9600 baud can
be wired to one GPIO: the receiver's TX to the board's GPS RX pin, plus power
and ground. The board only listens. Set it in the "NS Scout"
Kconfig menu:

| Option | Meaning |
|---|---|
| `CONFIG_NS_BOARD_GPS_NONE` / `_FITTED` / `_AUTO` | No GPS, always fitted, or detect at boot (default on the XIAO ESP32-C5) |
| `CONFIG_NS_BOARD_GPS_RX_GPIO` | GPIO for the receiver's TX line (XIAO ESP32-C5: D7, GPIO12) |
| `CONFIG_NS_BOARD_GPS_BAUD` | Baud rate, 9600 by default |
| `CONFIG_NS_BOARD_GPS_DETECT_S` | With detect: seconds to wait for valid NMEA after boot, 10 by default |

Wire only the receiver's TX line to the board. The board's UART0 TX pin
(GPIO11, D6 on the XIAO) still prints boot messages.

With detect, the board turns the GPS off (and frees the pin) if no sentence
with a valid checksum arrives in time. A fitted or detected GPS sets the has
GPS advertising flag and `BoardInfo.gps_present`; `BoardStatus.gps_state`
shows whether it has a fix, and `GpsFix` records go to the phone about once a
second while surveying. The XIAO build uses the USB port as its console so
the header's UART pins stay free for a GPS module. The GPS path was tested
with synthetic NMEA, not yet with a real receiver.

## BLE sniffing

With `Configure.ble` in a Wi-Fi role the board scans for BLE advertisements
20 ms of every 100 ms while it hops Wi-Fi channels; in `ROLE_BLE_SNIFFER` it
stops Wi-Fi reception and scans continuously. Scanning is passive and uses
extended scanning, so BLE 5 extended advertisements are seen too. Scanning
continues while a phone is connected (measured with an idle connection; the
effect of a phone streaming Records at full rate is not measured yet). The
interleave timing is in `components/ble_sniffer/include/ble_sniffer.h`.

Raw frame capture (`Configure.raw_frames`) sends frame bodies to the phone,
including other people's SSIDs and MAC addresses. Data frames, when enabled,
are cut after their MAC and LLC/SNAP headers (no payload), and EAPOL frames
are never captured, so no key handshake or PMKID leaves the board. It is off
by default and rate limited (docs/protocol.md section 9).

## Layout

| Path | Contents |
|---|---|
| `main/` | Startup and wiring between modules |
| `components/board/` | Board Kconfig, model, chip, battery input |
| `components/gatt_server/` | NimBLE peripheral, NS Board Service, advertising |
| `components/ui_io/` | Status LED patterns, BOOT and second button events |
| `components/power/` | Soft-off: wake check, shutdown, deep sleep, and the auto-off and battery policy |
| `components/display/` | T-Display C5 screen: pages, buttons, heartbeat, turning off |
| `components/ns_proto/` | Generated nanopb code for `proto/ns_board.proto` |
| `components/sniffer/`, `dot11_parser/`, `aggregator/`, `channel_planner/`, `link/`, `ota/`, `gps/`, `ble_sniffer/` | Survey pipeline modules |
| `partitions/` | Partition tables (two OTA slots and a crash dump) for 4 MB and 8 MB flash |

## Checks

```sh
scripts/check-passive.sh   # no 802.11 transmit, active scan or deauthentication code
make -C test/host          # host tests, no ESP-IDF needed
```

The board never transmits 802.11 frames. Wi-Fi capture is receive-only and
BLE scanning is passive.
