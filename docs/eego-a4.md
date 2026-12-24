---
title: EEGO Reader A4
nav_order: 17
---

# EEGO Reader A4

Since v2.0.0, CrossInk builds for the EEGO Reader A4 (sold as the EEGOREAD A4)
itself, and from `v2.0.0-library-sync.3` this fork uses that build in place of
its own earlier port. Everything about the reader's hardware, controls and
checks is in CrossInk's guide:
[EEGO A4 Hardware and Validation](./development/eego-a4-hardware.md).

What this fork adds on the A4 is the same as on every other reader: Sync
Missing Books, the OPDS fixes and the EB Garamond font. It also publishes one
extra file, described below. This fork's A4 build has not been run on an A4.

## Ghosting and Calibrate Display Voltage

CrossInk v2.1.0 carries the A4 display work from CrossPoint 2.1.0: a newer
display driver (page turns driven closer to the stock firmware's waveform)
and **Settings > System > Advanced > Calibrate Display Voltage**, which
measures the panel's common voltage (VCOM) and keeps the result. Until a
calibration has run, the driver uses the stock value. This fork's builds from
`v2.1.0-library-sync.1` on include both, so the separate A4 display test
branch this fork had for CrossInk v2.0.0 is no longer needed.

## Installing

Each release of this fork has two files for the A4. Which one to use depends
on what the reader is running now:

| The A4 is running | File | How |
| --- | --- | --- |
| CrossInk v2.0.0 or later, official or this fork's | `firmware-eego_a4.bin` | SD Card Firmware Update |
| The stock firmware | `firmware-eego_a4-full.bin` | esptool over USB |
| `v2.0.0-library-sync.1` or `.2` of this fork | `firmware-eego_a4-full.bin` | esptool over USB |

`firmware-eego_a4.bin` is the application on its own, which is all CrossInk
publishes for the A4. `firmware-eego_a4-full.bin` is a whole-flash image:
bootloader, partition table and application in one file, written at offset
`0x0`. Only esptool, or another tool that writes a raw file at an offset, can
install it. SD Card Firmware Update and installers that take an application
file reject it: the file starts with the bootloader, whose header declares
about 19 KB, so they report an invalid file or a size that does not match.

**From the stock firmware.** Back up the stock firmware first with
`esptool read-flash` if you may want it back, then write the full image over
the USB-C port with [esptool](https://docs.espressif.com/projects/esptool/):

```sh
esptool --chip esp32s3 --port <port> --baud 921600 write-flash 0x0 firmware-eego_a4-full.bin
```

**From CrossInk v2.0.0 or later.** Copy `firmware-eego_a4.bin` to the SD card
and use **Settings > System > SD Card Firmware Update**.

**From `v2.0.0-library-sync.1` or `.2` of this fork.** Those builds named the
board `eego-a4`; CrossInk and CrossPoint name it `eego_a4`. The SD-card updater
refuses an image made for a different board name, so the older build will not
accept the new file. Write `firmware-eego_a4-full.bin` once with the esptool
command above. The full image also clears what the reader keeps in its own
flash and not on the SD card, such as the Screen Calibration allowances, so
set those again afterwards. Books, settings and reading positions on the SD
card are not touched.

Later releases then install from the SD card. **Check for Updates** on the A4
now finds CrossInk's own releases, and installing one replaces this fork with
upstream CrossInk, as it does on the Xteink readers.
