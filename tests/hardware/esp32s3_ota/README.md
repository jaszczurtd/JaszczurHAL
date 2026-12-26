# ESP32-S3 OTA hardware test

`tests/hardware/esp32s3_ota` validates raw ESP-IDF application OTA on the
`waveshare-esp32-s3-zero` profile: discovery, AUTH2, the rejections of faulty
uploads, trial boot, a refused upload during the trial, rollback of an
unconfirmed image, confirmation, and the return to the first image. The board
needs its native USB cable and a WiFi network; the host needs the `jh` tool
prepared by `./runmefirst.sh` and must accept the OTA callback on TCP/8266 and
discovery replies on UDP/8266 (see the firewall section of
[OTAWorkflow.md](../../../doc/en/OTAWorkflow.md)).

The verifier finds the board and installs image B and the final image A with
the OTA client of `jh ota discover` and `jh ota upload`, which VS Code also
uses. The faulty uploads need control over each protocol step, so the verifier
takes these steps itself.

The firmware joins the network as `jh-ota-esp32s3`, starts the OTA service on
UDP/8266 and answers single-byte commands on the debug serial port: `S`
prints a `JH_ESP32_OTA` status line (image, address, boot mode, versions,
OTA errors), `C` confirms the running image and `R` restarts the board. The
`IMAGE_B` variant differs only in the image name it reports.

The verifier checks:

- image A runs stable and answers unicast discovery with its slot size;
- a wrong password, an AUTH2 answer replayed against a new nonce, an answer
  from another UDP source and a pre-AUTH2 answer are rejected or ignored;
- a filesystem image (command 100) is refused;
- an upload that the host ends after authentication is given up at once, not
  after the receive timeout: the board answers a discovery again within 2 s;
- an image whose MD5 differs from the announcement, data that is not an ESP
  application and an announcement larger than the slot are refused, a transfer
  stopped halfway is given up as quickly, and image A keeps running;
- image B is accepted and boots as a trial; an upload during the trial is
  refused; a restart without confirmation rolls back to A;
- image B again, confirmed, stays after a restart;
- image A uploaded and confirmed: the board ends where it started.

## Settings

Create `ota_test_config.h` next to `app.cpp`. Git ignores it:

```c
#pragma once
#define JH_OTA_TEST_SSID "network-name"
#define JH_OTA_TEST_WIFI_PASSWORD "network-password"
#define JH_OTA_TEST_PASSWORD "ota-password"
```

The verifier reads the OTA password from this file.

## Build, flash and verify

Each image builds into its own directory, so both stay available:

```bash
scripts/jh esp build --root . \
  --project tests/hardware/esp32s3_ota --assembly esp32s3-zero \
  --name jh_esp32_ota --output .build/esp-idf/image-a
scripts/jh esp build --root . \
  --project tests/hardware/esp32s3_ota --assembly esp32s3-zero \
  --name jh_esp32_ota --variant IMAGE_B --output .build/esp-idf/image-b

scripts/jh esp flash --root . \
  --project tests/hardware/esp32s3_ota --assembly esp32s3-zero \
  --name jh_esp32_ota --output .build/esp-idf/image-a \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_SERIAL-if00

scripts/jh fixture verify esp32s3_ota --root . \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_SERIAL-if00
```

`--output` is relative to the project. The serial flash writes the partition
table, the OTA data and image A, so the board starts from slot 0. The verifier
reads both builds from these directories; `--image-a` and `--image-b` name
others. It names each check on stderr when the check ends, and its report
gives the detail of every check. A failed check fails the run, which goes on
as long as the next checks do not need the failed step. `--json` prints the
report as JSON.

## Hardware coverage

The test passes on the Waveshare ESP32-S3-Zero. A power cut during the
transfer or right after the boot partition switch is not part of it; that
needs a controlled power switch.
