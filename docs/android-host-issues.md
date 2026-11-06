# Board issues found with Android hosts

Two firmware issues found while adding NS Scout support to Network Survey for
Android. Each is written so it can be filed as a GitHub issue as is. Network
Survey for Android works around both today (see
[`protocol.md`](protocol.md) section 15), so neither blocks Android, but the
board should fix them so every host works without the workarounds.

Both were seen with firmware 0.1.0 (protocol 1.0) on an ESP32-C5-DevKitC-1,
built with ESP-IDF v6.0.1, and an Android 16 phone.

---

## 1. Cap `OtaBeginResult.max_chunk_size` so an OTA write stays at or under 512 bytes

**Summary.** At an ATT MTU of 517 the board answers `OtaBegin` with
`max_chunk_size` 510. An OTA write is the 4-byte offset plus the chunk, so a
full chunk is a 514-byte write. ATT limits an attribute value to 512 bytes, and
Android refuses the write outright.

**Where.** `firmware/components/ota/ota.c`:

```c
// Largest OTA write: ATT_MTU 517 - 3.
#define WRITE_MAX 514
...
uint32_t max_chunk = (mtu > WRITE_MAX + 3 ? WRITE_MAX : mtu - 3) - OTA_SM_OFFSET_LEN;
```

At MTU 517, `mtu - 3` is 514 and `OTA_SM_OFFSET_LEN` is 4
(`firmware/components/ota/ota_sm.h`), so `max_chunk_size` is 510.
`docs/protocol.md` section 10 documents the same value ("Normally
`ATT_MTU - 3 - 4`").

**Evidence.** `OtaBegin` answered `OK` in 44 ms. The first chunk write then
threw `IllegalArgumentException` in Android's
`BluetoothGatt.writeCharacteristic`, which rejects any value longer than 512
bytes whatever the MTU. No image byte reached the board, nothing was written to
flash, and the board kept running 0.1.0.

**Impact.** Without a workaround, an Android host cannot send a firmware update
at MTU 517 or at any MTU above 515.

**App workaround.** Network Survey for Android caps every write at
`min(ATT_MTU - 3, 512)`, so it sends 508 image bytes per chunk and ignores the
larger `max_chunk_size`. With that cap a 1,235,712-byte image went through in
about 15 seconds, and the board restarted into it with no rollback.

**Proposed fix.**

- In `ota.c`, make `WRITE_MAX` 512 (the ATT maximum attribute length) instead
  of `MTU 517 - 3`, so `max_chunk_size` becomes `min(ATT_MTU - 3, 512) - 4`
  (508 at MTU 517). Chunks are unchanged at smaller MTUs.
- Update `docs/protocol.md` section 10 to give that formula.
- The board's resend rules (section 10, step 2) already accept a phone that
  changes its chunk size, so older apps keep working.

---

## 2. Confirm the phone's Service Changed indication instead of answering with an ATT Error Response

**Summary.** When Android's own GATT database changes, it sends every bonded
LE device a Service Changed indication on its next connection. The board
answers with an ATT Error Response instead of a Handle Value Confirmation.
Android pairs that Error Response with whatever request it has outstanding.
When that is the host's MTU request, the connection is stuck at MTU 23 on the
phone side while the board uses 517, and every reconnect fails the same way.

**Why the board answers with an error.** `firmware/sdkconfig.defaults` sets
`CONFIG_BT_NIMBLE_ROLE_CENTRAL=n`. In ESP-IDF v6.0.1:

- `components/bt/host/nimble/Kconfig.in`: `BT_NIMBLE_GATT_CLIENT` depends on
  `BT_NIMBLE_ROLE_CENTRAL`, so the GATT client is off.
- `components/bt/host/nimble/port/include/esp_nimble_cfg.h`: without
  `CONFIG_BT_NIMBLE_GATT_CLIENT`, `MYNEWT_VAL_BLE_GATTC` is 0.
- `components/bt/host/nimble/nimble/nimble/host/src/ble_att.c`: the
  `BLE_ATT_OP_INDICATE_REQ` (0x1D) entry of `ble_att_rx_dispatch` is inside
  `#if MYNEWT_VAL(BLE_GATTC)`. With no entry, `ble_att_rx_handle_unknown_request`
  answers the indication with Error Response `BLE_ATT_ERR_REQ_NOT_SUPPORTED`
  (0x06).

**Evidence.** HCI snoop log on the phone, one stuck connection attempt (every
attempt looked the same):

```
Sent  Read By Type Request, Appearance                      (Android, on connect)
Sent  Handle Value Indication, Handle 0x0003, 9300ffff      (Service Changed)
Rcvd  Read By Type Response
Rcvd  Error Response, Request Opcode 0x1d, Request Not Supported (0x06)
Sent  Exchange MTU Request, Client Rx MTU 517
Sent  Read By Type Request, Server Supported Features       (MTU taken as done)
Rcvd  Exchange MTU Response, Server Rx MTU 517              (ignored by Android)
Sent  Read Request, Handle 0x001d (Info)
Rcvd  Read Response, 55 bytes                               (dropped: PDU size 23)
```

Android reported the MTU request as failed (`onConfigureMTU` with MTU 23 and
status 6), logged "Ignore wrong response" for the board's MTU Response, dropped
the 55-byte Info Read Response ("invalid response pkt size: 55, PDU size: 23"),
and failed the read with status 133. Connections that got no indication went
straight to MTU 517.

**How it is triggered.** The phone's GATT database changes when a system
service removes and adds its GATT services, which happens on every Bluetooth
restart and when that service restarts. If the board connects before the
services are back, or that service restarts while the board is disconnected,
the phone marks the board and sends the indication on every later connection.

**Impact.** The board looks permanently unreachable: each attempt connects,
fails the Info read and drops within about 0.2 seconds. Android stops sending
the indication only after a confirmation, or once a link has stayed up for 30
seconds ("Service Changed notification timed out in 30 seconds, assuming
server-only remote"), so short failed attempts never clear it. Before the app
workaround, turning Bluetooth off and on again on the phone was what
recovered it.

**App workaround.** Network Survey for Android waits about 1 second after
connecting before its MTU request, so the board's Error Response lands on a
request Android makes on its own at connect, where it is harmless. If the MTU
request still gets an error answer, the app keeps the link up for 31 seconds so
Android clears its flag, then reconnects. With the workaround the stuck case
connected on the first attempt.

**Proposed fix.** Answer an incoming indication with a Handle Value
Confirmation. Options:

1. Enable `CONFIG_BT_NIMBLE_ROLE_CENTRAL=y` and `CONFIG_BT_NIMBLE_GATT_CLIENT=y`
   so `ble_att_svr_rx_indicate` handles 0x1D and sends the confirmation. The
   central role stays unused. Measure the flash and RAM cost on every board,
   the ESP32-C3 (4 MB of flash) in particular.
2. Or patch NimBLE so that, with the GATT client compiled out, it confirms
   (or silently drops) an incoming indication instead of sending an Error
   Response, and report the behavior to ESP-IDF and Apache NimBLE: an
   indication is not a request, so Request Not Supported is the wrong answer.

Option 1 needs no NimBLE change. Either way, test it by restarting Bluetooth on
an Android phone while the bonded board is in range, and check the snoop log
for a Handle Value Confirmation after the indication.
