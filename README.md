# Inx

Reimagined. Improved. Simplified.

Inx Pro is a community firmware for several ESP32-S3 e-paper readers. It supports Seeed Studio's reTerminal Sticky, Xteink X4 Pro, Murphy M4, BOOX/Onyx Picco, and LilyGo T5 S3 E-Paper Pro / Pro Lite. It is focused on a cleaner reading experience, better EPUB support, native image rendering, SD-card fonts, and practical device tools.

*This project was a fork of CrossPoint and is no longer pulling changes from it*

---

![](./docs/images/cover.png)

## What You Can Do

- Read **EPUB**, **XTC / XTCH**, **TXT**, and **MD** files.
- Browse books from **Recent**, **Library**, **Settings**, **File Transfer**, and **Statistics** tabs.
- Use EPUB features such as bookmarks, annotations, dictionary lookup, go-to-percent, table of contents, footnotes, per-book settings, and KOReader sync.
- Render **JPEG**, **PNG**, and **BMP** images directly.
- Use **1-bit** or **2-bit** image rendering.
- Cache rendered images and system data for faster repeat loads.
- Use custom sleep screens, recent-book sleep screens, transparent cover sleep screens, or date/time sleep screens on supported devices.
- Install reader fonts from the SD card instead of baking large fonts into firmware.
- Connect to Wi-Fi, Calibre, OPDS catalogs, KOReader sync, and the local web file manager.
- Tune reader layout, buttons, fonts, status bar, refresh behavior, image quality, and display options.

## Supported Devices

| Device | PlatformIO environment | Status |
| --- | --- | --- |
| Seeed reTerminal Sticky | `sticky` | Supported |
| Xteink X4 Pro | `x4pro` | Supported |
| Murphy M4 | `murphy_m4` | Supported |
| BOOX / Onyx Picco | `picco` | Supported |
| BOOX / Onyx Picco recovery layout | `picco-recovery` | Recovery image |
| LilyGo T5 S3 E-Paper Pro / Pro Lite | `t5s3` | Experimental |

## Main Features

### Reader

- EPUB paging with saved progress.
- EPUB layout support for tables, drop caps, borders, images, lists, blockquotes, superscript/subscript, and common CSS spacing/alignment.
- EPUB text annotation and highlight support.
- EPUB dictionary lookup using StarDict dictionaries stored on the SD card.
- EPUB bookmarks.
- Go to a specific percentage in an EPUB.
- Table of contents, bookmark, annotation, and footnote navigation from the in-book menu.
- EPUB menu tools for deleting cache/progress, deleting a book, generating full data, and regenerating thumbnails.
- Per-book reader settings and reader presets.
- Reading statistics.
- KOReader sync support.
- TXT / MD reader.
- XTC / XTCH reader with chapter selection.
- Auto page turn support for EPUB and XTC reading.

### Images

- Native JPEG rendering.
- Native PNG rendering.
- BMP rendering.
- 1-bit and 2-bit image modes.
- Low, medium, and high image quality options for reader images.
- Low, medium, and high sleep image quality options.
- Display cache for faster repeated image draws.
- Improved image scaling and dithering.
- Cover, thumbnail, and sleep-screen rendering options.
- Thumbnail generation for EPUB and XTC books.

### Library

- Recent books page.
- Folder-based library browser.
- Flat all-books view.
- Cover shelf view for EPUB and XTC books.
- Tag view when the library index is enabled.
- Favorites.
- Sort options by title, group/folder, reading state, and tag.
- Optional indexed library mode for faster browsing and tag management.
- List and grid library modes.

### Display

- Text anti-aliasing.
- Configurable refresh frequency.
- Optional half refresh when opening main tabs.
- Sleep screen modes:
  - Dark
  - Light
  - Custom image
  - Recent book
  - Transparent cover
  - None
  - Date/time on supported devices
- Custom sleep images from `/sleep/`, `/sleep.bmp`, `/sleep.jpg`, or `/sleep.jpeg`.

### Sync & Network

- Join Wi-Fi networks.
- Create a hotspot.
- Calibre File Transfer.
- Browse OPDS catalogs.
- Use KOReader sync.
- Upload files through the local web interface.

### Settings

Settings are split into simple **System** and **Reader** panels.

System settings include:

- Sleep screen.
- Sleep image picker.
- Recent page mode.
- Library mode.
- Button layout.
- Power button behavior.
- Time to sleep.
- Library indexing.
- Library custom sort.
- Cache clearing.
- Thumbnail generation.
- KOReader, OPDS, Calibre, and OTA update tools.
- About page with device memory information.

Reader settings include:

- Font family and size.
- SD-card font families.
- Line height and word spacing.
- Screen margins.
- Paragraph alignment.
- CSS indentation.
- Reading orientation.
- Hyphenation.
- Bionic Reading.
- Page navigation mapping.
- Long-press chapter or page skipping.
- Auto page turn.
- Text anti-aliasing.
- Image grayscale / 2-bit rendering.
- Smart refresh on image-heavy pages.
- Status bar layout.

## Web Interface

The local web interface includes:

- **Dashboard**: device status, IP address, Wi-Fi strength, memory, uptime, and quick links.
- **Files**: browse folders, upload files, create folders, delete files, upload cover art to `/sleep`, and set folder thumbnails.
- **Epub**: drag-and-drop EPUB imports, folder creation, JPEG optimization, optional packaged device thumbnails, and import progress.
- **Tags**: create reusable tags and assign them to indexed books.
- **Fonts**: build SD-card font packs from TTF/OTF files and upload them to `/fonts`.
- **Settings**: edit system settings, reader settings, Wi-Fi networks, KOReader settings, and OPDS servers.

## Desktop EPUB Thumbnails

`scripts/generate_epub_thumbnails.py` embeds a sharp `META-INF/thumbnail.jpg` in an EPUB. The reader copies this
225×340 maximum thumbnail instead of decoding and resizing the cover on the device.

It requires Python 3 and Pillow once:

```sh
python3 -m pip install Pillow
```

macOS: double-click `scripts/generate_epub_thumbnails.command` and drag an EPUB or books folder into the prompt.
Windows: run `scripts/generate_epub_thumbnails.bat` and drag an EPUB or books folder into the prompt.

By default the tool creates `Book.thumbnail.epub` beside each original. To replace originals atomically, use:

```sh
python3 scripts/generate_epub_thumbnails.py /path/to/books --recursive --in-place
```

## Dictionary

Inx supports EPUB dictionary lookup with StarDict dictionaries stored on the SD card.

The device Store can download the Oxford English dictionary directly. The ZIP is downloaded to
the SD card and extracted there in bounded chunks; the roughly 124 MB uncompressed dictionary is
not included in firmware and is not loaded into RAM as one buffer.

You can download a ready-to-use dictionary pack here:

[Download dictionary pack](https://drive.google.com/file/d/1N7aUdO93xyO8Cvgr_u2sX5-dJ_a-piCK/view?usp=sharing)

To install a dictionary:

1. Download and extract the dictionary pack.
2. Copy the extracted dictionary folder to `/dictionaries/` on the SD card.
3. Make sure the dictionary folder directly contains `.ifo`, `.idx`, and `.dict` files.
4. On the device, open **Sync/Device Management page -> Choose dictionary** and select the dictionary.

Example SD-card layout:

```text
/dictionaries/
  English/
    dictionary.ifo
    dictionary.idx
    dictionary.dict
```

Only uncompressed `.dict` files are supported. Compressed `.dict.dz` dictionaries are not supported/must be uncompressed.

## Fonts

Inx includes the built-in **Libron** reader font.

You can also install fonts on the SD card:

```text
/fonts/
  MyFont/
    Regular.ttf
    Bold.ttf
    Italic.ttf
    BoldItalic.ttf
  ```

The reader loads TTF/OTF files from SD and rasterizes them on demand. Regular is required; bold, italic, and bold italic are optional.

The device **Settings -> Reader -> Font Manager** lists one ZIP per font family from the [`inx-store`](https://github.com/obijuankenobiii/inx-store) repository. Select a family to download it; the TTF/OTF files are extracted into `/fonts/<family>/` and become available in Reader presets. Packs are limited to 5 MB.

## Custom Sleep Images

Put sleep images on the SD card:

```text
/sleep/
  image1.bmp
  image2.jpg
  image3.png

/sleep.bmp
/sleep.jpg
/sleep.jpeg
/sleep.png
```

You can choose a fixed sleep image from settings, or let the device pick one randomly.

## Cache

Inx uses SD-card cache files to save RAM and speed up repeated work.

Main cache locations:

```text
/.metadata/       EPUB metadata, layout, progress, stats, annotations
/.metadata/xtc/   XTC / XTCH metadata and progress
/.system/cache/   Display and image cache
/.system/         Settings, TXT cache, and system data
/fonts/           SD-card reader fonts
/dictionaries/    StarDict dictionaries for EPUB lookup
/sleep/           Custom sleep images
```

You can clear cache from **Settings -> Actions -> Delete Cache**.

Deleting `/.metadata` will force EPUB layout data to be rebuilt.

## Installing

### Build prerequisites

- PlatformIO Core (`pio`) or VS Code with PlatformIO.
- A USB data cable or the appropriate programming dock/adapter for the device.
- The repository cloned with its submodules:

```sh
git clone --recursive https://github.com/obijuankenobiii/inx-pro
cd inx-pro
```

If the repository was cloned without submodules:

```sh
git submodule update --init --recursive
```

### Seeed reTerminal Sticky

The Sticky is flashed through its USB-C UART bridge. Build and upload the Sticky target:

```sh
pio run -e sticky
pio run -e sticky -t upload
```

If PlatformIO does not select the port automatically, specify it explicitly:

```sh
pio run -e sticky -t upload --upload-port /dev/cu.usbserial-XXXX
```

The Sticky monitor uses the same serial connection:

```sh
pio device monitor -e sticky
```

### Xteink X4 Pro

The X4 Pro is programmed through its pogo-pin dock or exposed programming adapter. It uses the native USB-Serial-JTAG port, commonly shown as `/dev/cu.usbmodemXXXX` on macOS.

Build the X4 Pro target:

```sh
pio run -e x4pro
```

For a first install or when replacing the complete firmware, use the full-image target. It writes the bootloader, partitions, OTA metadata, and application together:

```sh
pio run -e x4pro -t flashall --upload-port /dev/cu.usbmodemXXXX
```

For normal application uploads, use:

```sh
pio run -e x4pro -t upload --upload-port /dev/cu.usbmodemXXXX
```

The merged factory image is also written to:

```text
.pio/build/x4pro/firmware.factory.bin
```

The X4 Pro may briefly disappear and re-enumerate during reset. If the port changes, run `pio device list` and use the newly enumerated port.

### LilyGo T5 S3 E-Paper Pro / Pro Lite (experimental)

Support for the 4.7" 960×540 T5 S3 is new. It has been tested on the Pro Lite; the Pro (with LoRa and GPS) has not
been tried yet. Expect layout rough edges, since the UI was designed for 800×480.

The board's USB-C port is the ESP32-S3's native USB-Serial-JTAG, commonly `/dev/ttyACM0` on Linux or
`/dev/cu.usbmodemXXXX` on macOS. Back up the stock firmware before the first flash:

```sh
esptool.py --chip esp32s3 --port /dev/ttyACM0 read_flash 0 0x1000000 t5s3-stock.bin
```

Then build and flash:

```sh
pio run -e t5s3
pio run -e t5s3 -t upload --upload-port /dev/ttyACM0
```

If the upload cannot connect, hold **BOOT**, tap **RST**, release **BOOT** and retry. To restore the stock firmware,
write the backup back with `esptool.py --chip esp32s3 --port /dev/ttyACM0 write_flash 0 t5s3-stock.bin`.

On the device, **BOOT** is the power button (hold to sleep, press to wake), the second user button is mapped to
**Down**, and the touch key below the screen is **Back**. Everything else is touch.

### Firmware installation links

Use the appropriate external installation page for the device.

- [BOOX / Onyx Picco firmware and recovery images](https://www.booxtiles.com/firmware)
- [Seeed reTerminal Sticky official firmware](https://www.seeedstudio.com/sticky/playground/official-firmware/)
- [Xteink X4 Pro, Murphy M4, and LilyGo T5 S3 installation](https://crosspointreader.com/install)

Use the target's `firmware.bin` release asset.

Tagged GitHub releases publish images for the supported targets:

```text
sticky.bin                    <- Sticky application image
sticky-merged.bin            <- Sticky complete factory image
x4pro.bin                     <- X4 Pro application image
murphy_m4.bin                <- Murphy M4 application image
picco.bin                     <- Picco application image
picco-recovery.bin           <- Picco recovery-layout application image
picco-recovery-merged.bin    <- Picco recovery-layout complete image
t5s3.bin                      <- LilyGo T5 S3 application image
```

For Picco, if you broke your device's partition, use the recovery-compatible firmware image [available upon request].

To return the Sticky to official firmware, use the recovery or boot-partition instructions in Seeed's [reTerminal Sticky documentation](https://www.seeedstudio.com/sticky/docs/).

## Development

### Requirements

- PlatformIO Core (`pio`) or VS Code with PlatformIO.
- Python 3.8 or newer.
- USB-C cable.
- SDL2 for simulator builds.

### Build

```sh
pio run -e sticky
# or
pio run -e x4pro
# or
pio run -e t5s3
```

### Flash

```sh
pio run -e sticky -t upload
# or
pio run -e x4pro -t flashall --upload-port /dev/cu.usbmodemXXXX
```

### Web Assets

The firmware embeds the HTML and JS from `src/network/html` and `data/js`.

```sh
python3 scripts/build_html.py
```

`pio run` also regenerates these files before compiling.

### Simulator

Inx includes two native simulator targets based on the CrossPoint simulator.

For the full SDL/device UI simulator:

```sh
CROSSPOINT_SIM_SD=./fs_ pio run -e simulator -t run_simulator
```

For dashboard-only testing:

```sh
CROSSPOINT_SIM_SD=./fs_ pio run -e simulator_web -t run_simulator
```

For repeatable reader checks, `CROSSPOINT_SIM_OPEN_BOOK=/books/example.m4b` opens a file after boot. The simulator uses the real MP4 parser and AAC decoder; audio advances without a hardware speaker. `CROSSPOINT_SIM_OPEN_LIBRARY=/books` builds a missing library index and opens the thumbnail view. These options apply only to native simulator builds.

The simulator stores its SD-card data in the folder passed through `CROSSPOINT_SIM_SD`. The firmware web server is exposed at `http://127.0.0.1:8080/` when the simulated device starts a hotspot or local network server.

On macOS, SDL2 is required:

```sh
brew install sdl2
```

For more simulator details, see the [CrossPoint simulator project](https://github.com/crosspoint-reader/crosspoint-simulator).

### Serial Debugging

Install the monitor dependencies:

```sh
python3 -m pip install pyserial colorama matplotlib
```

Run the monitor:

```sh
# Linux
python3 scripts/debugging_monitor.py

# macOS example
python3 scripts/debugging_monitor.py /dev/cu.usbmodem2101
```

## Contributing

Contributions are welcome.

1. Fork the repository.
2. Create a branch.
3. Make your changes.
4. Open a pull request.
