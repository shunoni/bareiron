# bareiron
Minimalist Minecraft server for memory-restrictive embedded systems.

The goal of this project is to enable hosting Minecraft servers on very weak devices, such as the ESP32. The project's priorities are, in order: **memory usage**, **performance**, and **features**. Because of this, compliance with vanilla Minecraft is not guaranteed, nor is it a goal of the project.

- Minecraft version: `1.21.8`
- Protocol version: `772`

> [!WARNING]
> Currently, only the vanilla client is officially supported. Issues have been reported when using Fabric or similar.

> [!NOTE]
> This fork adds support for joining through client-side protocol translators such as [ViaFabricPlus](https://github.com/ViaVersion/ViaFabricPlus) and [ViaProxy](https://github.com/ViaVersion/ViaProxy), so newer clients (tested up to 26.4.1) can play by selecting `1.21.7-1.21.8` as the target version. The server now drives the configuration phase like the vanilla server does instead of waiting for the client's Client Information packet, and play-state packets are no longer sent to clients that are still in configuration.

## Quick start
For PC x86_64 platforms, grab the [latest build binary](https://github.com/p2r3/bareiron/releases/download/latest/bareiron.exe) and run it. The file is a [Cosmopolitan polyglot](https://github.com/jart/cosmopolitan), which means it'll run on Windows, Linux, and possibly Mac, despite the file extension. Note that the server's default settings cannot be reconfigured without compiling from source.

For microcontrollers, see the section on **compilation** below.

## Compilation
Before compiling, you'll need to dump registry data from a vanilla Minecraft server. On Linux, this can be done automatically using the `extract_registries.sh` script. Otherwise, the manual process is as follows: create a folder called `notchian` here, and put a Minecraft server JAR in it. Then, follow [this guide](https://minecraft.wiki/w/Minecraft_Wiki:Projects/wiki.vg_merge/Data_Generators) to dump all of the registries (use the _second_ command with the `--all` flag). Finally, run `build_registries.js` with either [bun](https://bun.sh/), [node](https://nodejs.org/en/download), or [deno](https://docs.deno.com/runtime/getting_started/installation/).

- To compile on Linux, install `gcc` and run `./build.sh`.
- For compiling on Windows, there are a few options:
  - To compile a native Windows binary: install [MSYS2](https://www.msys2.org/) and open the "MSYS2 MINGW64" shell. From there, run `pacman -Sy mingw-w64-x86_64-gcc`, navigate to this project's directory, and run `./build.sh`.
  - To compile a native 32-bit binary (compatible with Windows 95/98, but why would you ever want that), use the same steps above, except with `pacman -Sy mingw-w64-cross-gcc` and `./build.sh --9x`.
  - To compile a MSYS2-linked binary: install [MSYS2](https://www.msys2.org/), and open the "MSYS2 MSYS" shell. From there, install `gcc` (run `pacman -Sy gcc`), navigate to this project's directory and run `./build.sh`. 
  - To compile and run a Linux binary from Windows: install WSL, and from there install `gcc` and run `./build.sh` in this project's directory.
- To target an ESP variant, set up a PlatformIO project (select the ESP-IDF framework, **not Arduino**) and clone this repository on top of it. See **Configuration** below for further steps. For better performance, consider changing the clock speed and enabling compiler optimizations. If you don't know how to do this, there are plenty of resources online.
- For the original ESP32 (such as the WROOM-32D), there's also a plain ESP-IDF 5.5 project in `esp32`: run `idf.py -p PORT flash monitor` in that folder. WiFi details can be entered on the device (see below), or put in `include/wifi_credentials.h` beforehand (see `globals.h`). The server's address is printed once it's connected. Only 2.4 GHz networks work.

## Configuration
Configuring the server requires compiling it from its source code as described in the section above.

Most user-friendly configuration options are available in `include/globals.h`, including WiFi credentials for embedded setups. Some other details, like the MOTD or starting time of day, can be found in `src/globals.c`. For everything else, you'll have to dig through the code.

Here's a summary of some of the more important yet less trivial options for those who plan to use this on a real microcontroller with real players:

- Depending on the player count, the performance of the MCU, and the bandwidth of your network, player position broadcasting could potentially throttle your connection. If you find this to be the case, try commenting out `BROADCAST_ALL_MOVEMENT` and `SCALE_MOVEMENT_UPDATES_TO_PLAYER_COUNT`. This will tie movement to the tickrate. If this change makes movement too choppy, you can decrease `TIME_BETWEEN_TICKS` at the cost of more compute.
- If you experience crashes or instability related to chests or water, those features can be disabled with `ALLOW_CHESTS` and `DO_FLUID_FLOW`, respectively.
- If you find frequent repeated chunk generation to choke the server, increasing `VISITED_HISTORY` might help. There isn't _that_ much of a memory footprint for this - increasing it to `64` for example would only take up 240 extra bytes per allocated player.

## Non-volatile storage (optional)
This section applies to those who target ESP variants and wish to persist world data after a shutdown. *This is not necessary on PC platforms*, as world and player data is written to `world.bin` by default.

By default, ESP variants keep `world.bin` on an SD card, if there is one on startup. The card has to be formatted as FAT32 (it is never formatted by the server, and other files on it are left alone) and connected over SPI. The pins can be changed in `globals.h`, by default they are:

| Card module | ESP32 |
|---|---|
| CS | 17 |
| MOSI | 16 |
| SCK | 21 |
| MISO | 22 |

Without a card, the server runs as usual, but nothing is saved. Block changes are written as they are made, player data on an interval and when a player leaves. The size of `world.bin` depends on `MAX_BLOCK_CHANGES` and `MAX_PLAYERS`, so worlds can be moved between a PC and an ESP32 as long as those match.

To use internal flash instead, set up LittleFS, define `SYNC_WORLD_TO_DISK` and comment out `SYNC_WORLD_TO_SD_CARD` in `globals.h`. Since flash writes are typically slow and blocking, you'll likely want to uncomment `DISK_SYNC_BLOCKS_ON_INTERVAL`. Depending on the flash size of your board, you may also have to decrease `MAX_BLOCK_CHANGES`, so that the world data fits in your LittleFS partition.

Alternatively, if you can't set up a file system, you can dump and upload world data over TCP. This can be enabled by uncommenting `DEV_ENABLE_BEEF_DUMPS` in `globals.h`. *Note: this system implements no security or authentication.* With this option enabled, anyone with access to the server can upload arbitrary world data.

## Player list on a screen (optional)
On the original ESP32, the server's address and the names of everyone online are shown on an ILI9341 screen (320x240, SPI), if there is one. The pins and the brightness (low by default) can be changed in `globals.h`, by default they are: CS 15, DC 2, RESET 4, SDI (MOSI) 23, SCK 18, LED 32, and VCC on 3.3V. Comment out `SHOW_PLAYER_LIST` to use these pins for something else.

With this screen, WiFi can also be set up on the device itself, using a USB keyboard on a CH9350 module (all of its switches off; 5V and GND connected, TX to GPIO 34), or the arrow keys, Enter and Esc in a serial monitor. Without a known network, the setup opens on startup. To switch networks later, press Esc while it's connecting. The password is stored unencrypted in the ESP32's flash once it has worked, so erase the flash before giving the board to someone else.

## Contribution
- Create issues and discuss with the maintainer(s) before making pull requests. Even for small changes.
- Follow the existing code style. Ensure that your changes fit in with the surrounding code, even if you disagree with the style. Pull requests with inconsistent style will be nitpicked.
- Test your code before creating a pull request or requesting a review, regardless of how "simple" your change is. It's a basic form of respect towards the maintainer and reviewer.
- Development tooling and compilation improvements _are not welcome,_ unless you've worked with the codebase long enough to have noticed practical shortcomings in that area. Adding a single compiler flag is not a meaningful first contribution.
- For information on the Minecraft server protocol, [refer to the wiki](https://minecraft.wiki/w/Java_Edition_protocol/Packets). For everything else, use a [search engine](https://google.com).