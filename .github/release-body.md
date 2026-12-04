CrossInk with **OPDS library sync**: download every book in an OPDS catalog that is not already on the device, in one go. Ported from KOReader's [Library Sync plugin](https://github.com/komadorirobin/library-sync.koplugin). See [Syncing missing books](https://github.com/HannahTheSpanner/crossink-library-sync/blob/main/docs/user-guide.md#syncing-missing-books).

## Which file for which device

| Device | File |
| --- | --- |
| Xteink X3 and X4 | `firmware-x3-x4.bin` |
| Xteink X4 Classic | `firmware-x4-classic.bin` |
| Xteink X4 Pro | `firmware-x4-pro.bin` |
| Seeed reTerminal Sticky | `firmware-sticky.bin` |
| BOOX Picco | `firmware-picco.bin` |
| EEGO Reader A4 | `firmware-eego_a4.bin`. `firmware-eego_a4-full.bin` only for a reader not running CrossInk yet, with esptool |
| Metalio E-Ink 4 | `firmware-metalio-eink4.bin`. `firmware-metalio-eink4-full.bin` only for a reader not running CrossInk yet, with esptool |

`EB-Garamond-SD-font.zip` is the EB Garamond reader font for the X3 and X4, which have no room for it built in. Unzip it and copy the `EB Garamond` folder to `/.fonts/` on the SD card. The other devices already have it built in.

## Install

**Xteink and Sticky**

1. Copy the matching `.bin` file to the SD card.
2. On the device, open **Settings > System > SD Card Firmware Update** and select the file.

USB flashing with `esptool` is described in [docs/installation.md](https://github.com/HannahTheSpanner/crossink-library-sync/blob/main/docs/installation.md).

**BOOX Picco**

`firmware-picco.bin` is an application image for the Picco's `app` slot (offset `0xE0000`), not a full flash image. Install it only with a USB installer that explicitly supports the BOOX Picco, and never erase the device or write a factory image: the Picco's recovery software must stay intact. CrossInk's Wi-Fi and SD-card updates are not available on the Picco. See [docs/picco.md](https://github.com/HannahTheSpanner/crossink-library-sync/blob/main/docs/picco.md).

**EEGO Reader A4 and Metalio E-Ink 4**

On a reader that is not running CrossInk yet, write the `-full.bin` image over USB with esptool: `esptool --chip esp32s3 --port <port> write-flash 0x0 firmware-<device>-full.bin`. It replaces the bootloader and partition table too, so back up the stock firmware first if you may want it back. After that, SD Card Firmware Update works with the plain `.bin`.

The `-full.bin` files are whole-flash images for esptool only. SD Card Firmware Update and installers that take an application file reject them, because the file starts with the bootloader and its header declares a much smaller size than the file.

- **EEGO Reader A4:** this is CrossInk's own `eego_a4` build with this fork's changes, so an A4 already running CrossInk v2.0.0 or later can take `firmware-eego_a4.bin` from the SD card. An A4 running `v2.0.0-library-sync.1` or `.2` of this fork cannot, because those builds used a different board name: write the full image once. See [docs/eego-a4.md](https://github.com/HannahTheSpanner/crossink-library-sync/blob/main/docs/eego-a4.md).
- **Metalio E-Ink 4:** its board support comes from the FreeInk SDK, which marks it as not yet validated on hardware, and this fork has not been run on one. See [docs/metalio-eink4.md](https://github.com/HannahTheSpanner/crossink-library-sync/blob/main/docs/metalio-eink4.md).

Installing an official CrossInk update over the air replaces this fork.
