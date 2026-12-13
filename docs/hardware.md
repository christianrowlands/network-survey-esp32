# Hardware guide

What you need to build an NS Scout, how the supported boards are
wired, and how to add a GPS receiver and a battery.

## Status

Only the **Espressif ESP32-C5-DevKitC-1** has been tested on hardware so far.
The other boards build from this repository, but their pin maps come from the
vendors' documentation and have not been checked on a real board. Treat them
as unverified: if the LED, button or battery reading does not behave as
described, the pin settings below are the first thing to check. Reports and
fixes are welcome (see `CONTRIBUTING.md`).

## Choosing a board

| Board | Chip | Bands | Flash / PSRAM | Battery input | Status |
|---|---|---|---|---|---|
| Espressif ESP32-C5-DevKitC-1 (N8R8) | ESP32-C5 | 2.4 and 5 GHz | 8 MB / 8 MB | No | Tested |
| Seeed Studio XIAO ESP32-C5 | ESP32-C5 | 2.4 and 5 GHz | 8 MB / 8 MB | Yes | Unverified |
| LILYGO T-Display C5 (N16R8) | ESP32-C5 | 2.4 and 5 GHz | 16 MB / 8 MB | Yes | Builds; display UI in development |
| Espressif ESP32-C6-DevKitC-1 | ESP32-C6 | 2.4 GHz | 8 MB / none | No | Unverified |
| Espressif ESP32-S3-DevKitC-1 | ESP32-S3 | 2.4 GHz | 8 MB / not used | No | Unverified |
| Espressif ESP32-C3-DevKitM-1 | ESP32-C3 | 2.4 GHz | 4 MB / none | No | Unverified |

- **Pick an ESP32-C5** if you can. It is the only chip here that receives on
  5 GHz, where most modern access points do their work. The C6, S3 and C3
  hear 2.4 GHz only.
- **XIAO ESP32-C5** is the small board meant for a pocket unit: it has a
  LiPo charger and battery input, and an external antenna connector.
- **LILYGO T-Display C5** has a 1.9 inch screen in place of a status LED,
  a LiPo charger with a battery fuel gauge, an external antenna connector,
  and a Qwiic connector for a GPS module.
- **DevKits** are easy to find and good for a desk or a car with USB power.
- PSRAM gives the board larger buffers. It is optional; boards without it
  use internal RAM.
- Other ESP32-C5, C6, S3 or C3 boards work too with a custom board
  configuration (see [Custom boards](#custom-boards)).

The app uses up to four boards at once. With several boards it splits the channels between them, so each board hops fewer channels and
misses less.

## Pin maps

These are the defaults in the "NS Scout" Kconfig menu
(`firmware/components/board/Kconfig`). Each board's
`firmware/boards/<board>.defaults` selects its entry.

| Board | BOOT button | Status LED | Battery sense | GPS RX (default) |
|---|---|---|---|---|
| ESP32-C5-DevKitC-1 | GPIO28 | Addressable RGB, GPIO27 | none | none |
| XIAO ESP32-C5 | GPIO28 | Yellow, GPIO27, on when low | ADC GPIO6, enable GPIO26, divider x2 | D7 (GPIO12), detect at boot |
| T-Display C5 | GPIO28 | none, the screen replaces it | AXP2602 fuel gauge, I2C 0x62 | GPIO12 on the Qwiic UART connector, detect at boot |
| ESP32-C6-DevKitC-1 | GPIO9 | Addressable RGB, GPIO8 | none | none |
| ESP32-S3-DevKitC-1 | GPIO0 | Addressable RGB, GPIO48 (v1.0) or GPIO38 (v1.1) | none | none |
| ESP32-C3-DevKitM-1 | GPIO9 | Addressable RGB, GPIO8 | none | none |

Verified on hardware: the ESP32-C5-DevKitC-1 row only. Everything else in
this table is unverified.

Notes:

- The BOOT button is a strapping pin on every board. Holding it while the
  board powers up or resets starts the chip's download mode instead of the
  firmware. The firmware's button actions (pairing window, deleting bonds)
  start after power-up; see `firmware/README.md`.
- GPIO27 on the C5 boards is a strapping pin as well. It is fine as an LED
  output, but do not add strong external pull resistors to it.
- ESP32-S3-DevKitC-1 v1.1 boards have the LED on GPIO38. Build with
  `CONFIG_NS_BOARD_LED_GPIO_NUM=38` for those.
- On the ESP32-C5-DevKitC-1 the serial console uses GPIO11 (TX) and GPIO12
  (RX). Do not wire a GPS to them.
- The XIAO build puts the console on the USB port so that the header's UART
  pins (D6 and D7, GPIO11 and GPIO12) stay free for a GPS module.
- The T-Display C5 build does the same: its console is on the USB port, and
  UART0 (GPIO11 and GPIO12) goes to the Qwiic UART connector for a GPS module.

### LILYGO T-Display C5 pins

The T-Display C5 uses the ESP32-C5-WROOM-1U-N16R8 module (16 MB flash, 8 MB
PSRAM). Its other parts are wired to fixed pins:

| Function | GPIO | Notes |
|---|---|---|
| LCD MOSI | GPIO9 | ST7789, 1.9 inch, 170 x 320, SPI |
| LCD SCLK | GPIO7 | |
| LCD CS | GPIO26 | |
| LCD DC | GPIO8 | |
| LCD reset | GPIO23 | |
| LCD backlight | GPIO25 | Enable input of the AW9364 backlight driver |
| I2C SDA | GPIO2 | Shared by the AXP2602 fuel gauge (address 0x62) and the Qwiic I2C connector |
| I2C SCL | GPIO3 | Same bus as SDA |
| BOOT button | GPIO28 | Front of the board, right of the USB-C port with the screen facing you and USB at the bottom |
| IO0 button | GPIO0 | Second user button, labeled IO0, with a 10 kOhm pull-up; also the power button (an LP GPIO, so it can wake the chip from deep sleep) |
| GPS RX | GPIO12 | UART0 RX on the Qwiic UART connector: wire the module's TX here |
| UART0 TX | GPIO11 | On the Qwiic UART connector; the board only listens, so it stays unused |

The reset button is the push button on the long side edge. These pins come
from the vendor's documentation and are not yet verified with this firmware.

## GPS receiver (optional)

The phone's location is normally used for every record. A GPS receiver on the
board is useful when the board is mounted away from the phone (a roof box, a
backpack) or when the phone's fix is poor. In the app, Settings > Location
chooses between them:

- **Phone** (default): records use the phone's location. The board GPS fills
  in when the phone's fix is missing, older than 10 seconds or worse than
  50 m.
- **Board GPS**: records use the board GPS when it has a fix, and the phone
  otherwise.

**Modules.** Any GPS or GNSS receiver that sends NMEA 0183 at 9600 baud works,
as long as it outputs GGA and RMC sentences (any talker ID, so GPS-only and
multi-constellation receivers are both fine). Most low-cost modules do this
out of the box, for example ones based on u-blox NEO-6M or NEO-M8N, or
Quectel L76K. Pick a 3.3 V module, or one with its own regulator.

**Wiring.** The board only listens, so three wires are enough:

| GPS module | Board |
|---|---|
| TX | The GPS RX GPIO (XIAO ESP32-C5: D7, GPIO12; T-Display C5: GPIO12 on the Qwiic UART connector) |
| VCC | 3V3 (or 5V if the module needs it and has a regulator) |
| GND | GND |

Leave the module's RX pin unconnected.

**Configuration.** The XIAO and T-Display C5 builds look for a GPS at boot by
default. On the other boards, build with the GPS options set:

| Option | Meaning |
|---|---|
| `CONFIG_NS_BOARD_GPS_NONE` / `_FITTED` / `_AUTO` | No GPS, always fitted, or detect at boot |
| `CONFIG_NS_BOARD_GPS_RX_GPIO` | The GPIO wired to the module's TX |
| `CONFIG_NS_BOARD_GPS_BAUD` | Baud rate, 9600 by default |
| `CONFIG_NS_BOARD_GPS_DETECT_S` | With detect: seconds to wait for valid NMEA after boot, 10 by default |

Choose a free GPIO that is not a strapping pin and not the console UART. With
"detect at boot", the board turns the GPS off and frees the pin when no valid
NMEA sentence arrives in time, so the same image works with and without a
module.

A board with a GPS sets the "has GPS" flag in its advertising and reports it
to the app, which shows it on the board's page. Fixes go to the phone about once a
second while surveying.

The GPS code has been tested with synthetic NMEA only, not yet with a real
module. The XIAO's D7 default is from the vendor pinout and is unverified.

## Battery

The XIAO ESP32-C5 has a LiPo charger: solder a single-cell 3.7 V LiPo to its
battery pads and it charges from USB. The firmware reads the battery voltage
through a divider on GPIO6 (enabled by driving GPIO26 high while measuring)
and reports it in the board's status. The app turns the voltage into a
percentage with a typical LiPo curve (4.20 V is 100%, 3.80 V about 50%,
3.30 V is 0%) and warns when it gets low. These pins come from the vendor's
documentation and are not yet verified on hardware.

The LILYGO T-Display C5 has a 2-pin JST 1.25 mm battery connector for a
single-cell 3.7 V LiPo, and a TP4065 charger that charges it from USB at about
270 mA. An AXP2602 fuel gauge on the I2C bus (address 0x62) measures the
battery, and the firmware reports it in the board's status. These details come
from the vendor's documentation and are not yet verified on hardware.

The DevKits have no battery input. Power them from a USB power bank or a car
USB port. They then report no battery level, which the app shows as "No
battery info".

For a custom board with a battery divider, set `CONFIG_NS_BOARD_BATTERY_GPIO`
(an ADC pin), `CONFIG_NS_BOARD_BATTERY_ENABLE_GPIO` (or -1) and
`CONFIG_NS_BOARD_BATTERY_DIVIDER` (battery voltage divided by the voltage at
the pin).

### T-Display C5 power

Every number in this section is an estimate from the datasheets (ESP32-C5,
the panel's 60 mA backlight rating) or a guess, unless it says measured.
None is measured yet; the list at the end says what to measure.

| While running | Battery current (estimate) |
|---|---|
| Surveying, 2.4 and 5 GHz, screen dark | 95 to 135 mA (Wi-Fi RX 87 mA at 2.4 GHz, 110 mA at 5 GHz, plus CPU and BLE) |
| Idle, BLE advertising or connected, screen dark | 25 to 45 mA (no light sleep yet) |
| Backlight at full scale (step 16) | 60 to 80 mA, assuming linear AW9364 steps |
| Backlight at step 12 (the lit screen) | 45 to 60 mA |
| Backlight at step 2 (dimmed on USB) | 7.5 to 10 mA, free on USB |
| Panel awake versus asleep | 2 to 8 mA |
| Optional heartbeat, single flash every 10 s | 0.33 to 0.5 mA average |
| Optional heartbeat, single flash every 5 s | 0.65 to 1.0 mA average |
| Optional heartbeat, double flash every 5 s | 1.3 to 2.2 mA average |

So a lit screen roughly doubles the idle draw. On battery the screen goes
dark after 20 s and, by default, stays fully dark until a button press; the
optional heartbeat (`CONFIG_NS_DISPLAY_HEARTBEAT=y`) adds 0.5 to 2 % to the
draw. On USB it stays on, dimmed (`firmware/README.md`, "Screen").

The firmware's battery time left divides the remaining charge (gauge percent
of `CONFIG_NS_BOARD_BATTERY_MAH`, 1100 mAh) by the 5 minute average gauge
current. With `CONFIG_NS_DISPLAY_LOG_CURRENT=y` the firmware logs the gauge's
60 s average current with the screen state and backlight step, which gives a
coarse second reading next to a meter.

#### Soft-off

Holding IO0 turns the T-Display C5 off into the ESP32-C5's deep sleep, and
holding it again turns it on (`firmware/README.md`, "Turning it off and
on"). This is not a true off: some parts stay powered from the battery.

| Part | Draw while off | Source |
|---|---|---|
| ESP32-C5 deep sleep, LP memory on | 12 uA | ESP32-C5 datasheet, Table 6-9 |
| SY8089 3.3 V buck, quiescent | 40 to 60 uA | estimate |
| AXP2602 fuel gauge | 10 to 60 uA | estimate |
| ST7789 panel in sleep | 5 to 30 uA | estimate |
| Flash and PSRAM | about 0 (VDD_SPI powers down in deep sleep) | estimate |
| AW9364 backlight driver, disabled | under 1 uA | estimate |
| TP4065 charger, battery-side leak | 1 to 3 uA | estimate |
| IO0 pull-up | 0 at rest, 330 uA only while pressed | Ohm's law |

That is about 70 to 250 uA in total, 5 to 19 months on an 1100 mAh cell
before self-discharge, or roughly 4 to 12 months in practice. These are
estimates: measure with a uA meter in the battery lead (the fuel gauge cannot
resolve this; its step is 0.25 mA and no firmware runs while off).

- **GPS modules stay powered.** The Qwiic connector's 3.3 V is always on, and
  a typical NMEA module draws 20 to 45 mA: a board left off with a GPS
  attached is flat in 1 to 2 days. Unplug the GPS to store the board.
- **The firmware turns off at 5 % battery** so the cell is not deeply
  discharged while the board sits off.
- **Charging while off.** Plugging in USB-C does not turn the board on, but
  the battery charges. The charger's red CHG LED is the only sign of it.
- **For shipping and storage** a slide switch in the battery lead is the only
  true off (rate it at 1 A or more). With it open the battery does not charge.
- **On USB or on battery.** The board has no USB detect pin. The firmware
  treats an average fuel gauge current below -10 mA over the last two reads
  as on battery and anything else as on USB (charging, or USB with a full
  cell); the board draws 25 mA or more from its battery. The screen,
  automatic off and battery time left use this.
- The display's backlight enable (GPIO25) and reset (GPIO23) are held through
  deep sleep so the backlight stays dark. GPIO25 is a strapping pin, but the
  strapping pins latch only at a chip reset, not at a deep-sleep wake.

#### Measurements still to do

Use an inline meter on the battery lead (a uA to A meter such as a PPK2):

1. Backlight current at AW9364 steps 1, 2, 4, 8, 12 and 16, and the panel
   awake versus asleep. This replaces the linear-step assumption above.
2. Baseline draw with the screen dark: idle advertising, idle connected,
   surveying 2.4 GHz only, surveying 2.4 and 5 GHz.
3. Soft-off draw: the whole board in deep sleep, with and without the
   AXP2602 sleep bit; check that the backlight stays dark and that the panel
   shows no garbage on wake.
4. The heartbeat: the 5 minute average with it on and off in each state, and
   whether it is visible in sun, shade and a dark car at steps 4, 8 and 12.
5. On USB or on battery: the gauge current while charging, after the charge
   ends with USB still in, and on battery idle and surveying, to confirm the
   -10 mA rule separates them.
6. A GPS module's draw from 3.3 V while the board is off.

Then replace the estimates here with the measured numbers.

## Antennas

- The DevKits use the PCB antenna on their module. Keep the antenna end of
  the board clear of metal, cables and the battery.
- The XIAO ESP32-C5 has a U.FL connector for an external antenna. Always
  attach the antenna that came with the board (or another 2.4/5 GHz antenna)
  before surveying. Reception is much weaker without it.
- The LILYGO T-Display C5's ESP32-C5-WROOM-1U module has a U.FL connector and
  no PCB antenna, so it needs an external 2.4/5 GHz antenna attached too.
- The same antenna serves Wi-Fi and Bluetooth: the board's link to the phone
  depends on it too.
- Signal levels depend on the antenna and its placement. When you compare
  surveys, use the same board, antenna and mounting.

## Enclosure

- Use plastic. A metal case blocks the radio.
- Keep the antenna (or the PCB antenna end) away from the battery and any
  metal parts, and close to the case wall.
- Make the status LED (or the T-Display C5's screen) visible, through a light
  pipe or a clear window. It shows pairing, surveying and update states.
- Keep the BOOT button reachable, for example with a small hole and a
  plunger. It is needed to pair a new phone and to delete pairings.
- Keep the USB port reachable for charging and for the first install.
  Updates after that go over Bluetooth.
- The board draws little power and needs no ventilation, but avoid sealing a
  charging LiPo in a closed case in direct sun.
- Add a label with the board's short name (`NS-XXXX`, shown by the web
  installer and in the app), so you can tell boards apart.

## Custom boards

Any ESP32-C5, C6, S3 or C3 board can run the firmware:

1. Copy the closest `firmware/boards/<board>.defaults` to a new file.
2. Set `CONFIG_NS_BOARD_CUSTOM=y` and the pins in the "NS Scout"
   menu: BOOT button, LED type and GPIO, battery sense and GPS.
3. Build it as described in `firmware/README.md`.

A custom board reports the model "Custom board" (`BOARD_MODEL_OTHER`). The app
cannot offer official updates for it, because a release has no image for an
unknown model, so update it with "Install firmware from file" in the iPhone app
or reflash it over USB. The Android app has no install from file. To add a board to the supported list, see "Adding a
board" in `docs/releasing.md` and `flasher/README.md`.
