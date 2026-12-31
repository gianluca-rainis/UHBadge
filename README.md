# UHBadge
![Hardware License](https://img.shields.io/github/license/gianluca-rainis/UHBadge)
![Software License](https://img.shields.io/badge/license-MIT_License-grey?color=%23939393)
![GitHub Release](https://img.shields.io/github/v/release/gianluca-rainis/UHBadge?logo=github&color=orange)
![GitHub Repo stars](https://img.shields.io/github/stars/gianluca-rainis/UHBadge)
![GitHub watchers](https://img.shields.io/github/watchers/gianluca-rainis/UHBadge)
[![View PCB](images/pcbViewBadge.svg)](https://kicanvas.org/?repo=https://github.com/gianluca-rainis/UHBadge/blob/main/PCB)

![UHBadge Logo](/images/UHBadge.png)

**Universal Hacker Badge** - The ultimate badge for hackers.

UHBadge is an open source electronic badge to wear at conferences, hackathons and meetups.
It shows who you are on an e-ink display, shares your links with a tap via NFC, and exchanges contacts with the other badges via Bluetooth.

It is built around the RP2350 microcontroller, and everything needed to make your own is in this repository: schematic, PCB, bill of materials, 3D model and firmware.

![UHBadge Picture](/images/UHBadgePicture.png)

## Contents
- [Features](#features)
- [Project status](#project-status)
- [Hardware](#hardware)
- [Use the badge](#use-the-badge)
- [Develop the firmware](#develop-the-firmware)
- [Project structure](#project-structure)
- [PCB manufacturing](#pcb-manufacturing)
- [Author](#author)
- [License](#license)
- [AI Disclaimer](#ai-disclaimer)

## Features
- **Badge:** name, picture and other texts on a 2.9" e-ink display, which keeps the image without using power.
- **Contacts:** a QR code and a list of links, each of which can be sent to a phone via NFC. The NFC message is deleted after 3 minutes and at every start.
- **Contact exchange:** when two badges get close, both owners are asked if they want to exchange their contacts via Bluetooth. The received ones are saved on the microSD card.
- **WiFi:** network scan, saved networks and automatic connection.
- **microSD card:** all the data is in JSON files that can be edited from a computer. The microSD card can be inserted and removed while the badge is on.
- **Serial console:** every setting can be changed via USB-C, without removing the microSD card.
- **Crash protection:** if a part of the badge makes it restart repeatedly, that part is left off and the rest keeps working.

## Project status
The current board is the **v1.0.0**.

The firmware is under development:
- The GitHub screens (profile, statistics and trophies) are still placeholders.
- In the apps menu, all the apps open the settings screen for now.

The board has some known problems, which will be fixed in the v2.0.0.
The complete list is in [TODO.md](TODO.md).

## Hardware
- **Size**: 70mm x 117.6mm
- **Layers**: 2
- **Supply Voltage**: 3v3

### Pinout
| GPIO | Connected to |
|---|---|
| 0, 1 | Expansion pads, used by the serial console as `UART TX` and `UART RX` |
| 2, 3 | Expansion pads |
| 4, 5 | microSD `CLK`, `CMD` |
| 6, 7, 8, 9 | Up, Down, Left, Right buttons |
| 10, 11, 12 | NFC `SDA`, `SCL`, `GPO` |
| 13, 14, 15, 16, 17, 18 | Display `BUSY`, `RST`, `D/C`, `CS`, `SCL`, `SDA` |
| 19, 20, 21, 22 | microSD `DAT0`, `DAT1`, `DAT2`, `DAT3` |
| 23, 24, 25, 29 | Radio module power on (`WL_ON` + `BT_ON`), data (`DI` + `DO` + `nIRQ`), `CS`, `SCLK` |
| 26, 27 | Expansion pads, also analog inputs (ADC0, ADC1) |
| 28 | Confirm button |

The bottom of the board also has the pads for 3.3V, GND and the SWD debugger (`SWDIO`, `SWCLK`).

### Schematic
![UHBadge Schematics](/images/UHBadgeSchematics.png)

### PCB
![UHBadge PCB Image](/images/UHBadgePCB.png)

### 3D Render
![UHBadge Render Front](/images/UHBadge3DFront.png)
![UHBadge Render Back](/images/UHBadge3DBack.png)

## Use the badge
### Prepare the microSD card
Format the card as **FAT32** (exFAT is not supported) and insert it.
The badge creates the files it needs, without modifying the existing ones:

| File | Content |
|---|---|
| `UHBadge-main/badge.json` | Texts and picture of the main screen |
| `UHBadge-main/contacts.json` | QR code and links of the contacts screen |
| `UHBadge-main/contactsExchange.json` | Contact given to the other badges |
| `UHBadge-main/settings.json` | Whether WiFi and Bluetooth are on. Created at the first change |
| `UHBadge-wifi/networks.json` | Saved WiFi networks. The passwords are not encrypted |
| `UHBadge-contacts/` | Contacts received from the other badges, one file each |

There is an example of these files in [`firmware/sd-example-files/`](firmware/sd-example-files/).

The picture must be converted with the script in the same folder, copied to the card and set in the `image` field of `badge.json`:
```bash
pip3 install Pillow
python3 firmware/sd-example-files/badgeImageConverter.py picture.jpg pic.raw
```

### Screens
From the main screen, each direction opens a different one:

| Button | Screen |
|---|---|
| Up | Settings: WiFi and Bluetooth |
| Down | Contacts. **Right** or **Confirm** sends the selected link via NFC, **Left** deletes it |
| Left | Apps menu |
| Right | GitHub |

The contact exchange screen opens by itself when another badge is close, if both have the Bluetooth on: **Confirm** accepts, **Left** refuses.

### Serial console
Connect the badge to a computer with a USB-C cable and open its serial port with any terminal.

Type `help` for all the commands. Some examples:
```
status                              state of the badge
set firstName Ada                   change a field of the badge
wifi add "My Network" password      save a WiFi network
wifi auto on My Network             connect to it automatically
bt on                               turn on the Bluetooth
exchange set email ada@example.com  change the contact given to the other badges
contacts list                       contacts received from the other badges
nfc url example.com                 send a link via NFC
```

The console is also available on the GPIO0 (TX) and GPIO1 (RX) pads at 115200 baud, with a 3.3V USB-serial adapter.

## Develop the firmware
The firmware is written in C with the [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk).

### 1. Install the tools
You need Git, CMake, Python 3, a C/C++ compiler for your computer and the Arm GNU Toolchain.

macOS, with [Homebrew](https://brew.sh):
```bash
xcode-select --install
brew install cmake
brew install --cask gcc-arm-embedded
```

Debian and Ubuntu:
```bash
sudo apt install git cmake python3 build-essential gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib
```

### 2. Download the code
The Pico SDK is not included in the repository: it must be in `firmware/pico-sdk`. The firmware is developed with the version **2.3.1**.
```bash
git clone https://github.com/gianluca-rainis/UHBadge.git
cd UHBadge/firmware

git clone --branch 2.3.1 https://github.com/raspberrypi/pico-sdk.git
git -C pico-sdk submodule update --init
```

### 3. Build
From the directory of the repo:
```bash
cd firmware

cmake -S . -B build         
cmake --build build -j$(sysctl -n hw.ncpu)
```

The first build needs an internet connection and takes longer, because the SDK downloads and builds `picotool`.

You'll find the `UHBadge.uf2` file in the `firmware/build` directory.

### 4. Upload it to the badge
1. Connect the badge to the computer with a USB-C cable.
2. Hold **BOOT**, press and release **RUN**, then release **BOOT**. A drive called `RP2350` appears on the computer.
3. Copy `UHBadge.uf2` to the drive. The badge restarts with the new firmware.

Then open the [serial console](#serial-console) and type `status` to check that everything has started.

### Good to know
- **Never block the loop.** If the firmware stops for more than 8 seconds, the watchdog restarts the badge. Long operations must be split into steps, with a function called at every loop, like `wifiPoll()`.
- **To add a source file**, add it also to the list in `firmware/CMakeLists.txt`.
- **To add a console command**, write its function in `tools/console.c` and add it to the `commands` array: `help` shows it automatically.
- **To add a screen**, add it to `ScreenId` in `ui/ui.h`, then handle its drawing and its buttons in `ui/ui.c`.
- **To use GPIO0 and GPIO1 for something else**, turn off the UART console in `firmware/CMakeLists.txt` with `pico_enable_stdio_uart(UHBadge 0)`. The USB console keeps working.

## Project structure
```
UHBadge/
├── CAD/                      # 3D model
├── firmware/                 # The RP2350 firmware
│   ├── boards/               # Pins of the radio module
│   ├── build/                # Build directory, with the compiled firmware
│   ├── lib/                  # External libraries
│   ├── sd-example-files/     # Example of the microSD content and picture converter
│   ├── tools/                # Drivers, data and console
│   └── ui/                   # Display and screens
├── gerber/                   # PCB manufacturing files (Gerber format)
├── images/                   # Documentation images
├── PCB/                      # KiCad project: schematic, PCB and custom footprints
├── production/               # Files for the manufacturer and the released firmware
├── BOM.csv                   # Bill Of Materials
├── LICENSE-CERN-OHL-S.md     # CERN-OHL-S License
├── LICENSE-MIT.md            # MIT License
├── README.md                 # This file
└── TODO.md                   # Known problems and next improvements
```

The PCB is designed with **KiCad 10**, the code and the documentation are written with **Visual Studio Code**.

## PCB manufacturing
The Gerber files are available in the [`gerber/`](gerber/) directory. The [`production/`](production/) directory contains the same files in a single zip, and the positions of the components for the assembly.

## Author
The author of the whole project is: 
**Gianluca Rainis** - [gianluca-rainis](https://github.com/gianluca-rainis) on GitHub.

## License
### Hardware design files (schematics, PCB, BOM):
Licensed under [CERN-OHL-S v2.0](LICENSE-CERN-OHL-S.md)

### Software, firmware and documentation:
Licensed under the [MIT License](LICENSE-MIT.md)

## AI Disclaimer
**No AI was used in the conception, design, or engineering of the hardware.**
Every circuit and every design decision are the original work of the author.

*AI tools* were used as **writing assistants** for parts of the firmware, to help write technical drivers and low-level functions.
**All content has been reviewed, verified, and edited by the author.**
