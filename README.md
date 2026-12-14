# A Baochip-1x based keychain for N64

This project was developed for the [Dabao Hackathon](https://crossbar-inc.com/pages/dabao-hackathon) organized by Crossbar. I am thankful for this hackathon, it was the kick I needed to finally give a proper chance to those poor Dabao boards sitting on my desk. Comping from Pi Pico's PIO world, I was eager to try the baochip 4-core BIO, and let me tell you it's a real delight to work with.

The project in itself is silly: the Dabao boards are programmed to listen to the N64 over Joybus, the proprietary protocol for controller ports. The boards respond to custom commands to offer a cipher/decipher service to the N64, keeping a secret AES key on-board.

The N64 ROM is really just a coins "collectathon" mini-game where each player bets a couple coins, which they withdrew from their encrypted-at-rest wallet. Player's balance, as well as character customization, are saved to SRAM after being ciphered by the Dabao. Players need to plug their Dabao keychain in the controller port any time they need to read/write SRAM.

Credits to [Armstrong Subero](https://github.com/ArmstrongSubero) for the [Dabao SDK](https://github.com/ArmstrongSubero/dabao-sdk).

# Demo

[![Gameplay Video](https://i9.ytimg.com/vi/eWoegbco6p8/sd2.jpg?sqp=COTUgdkG-oaymwEoCIAFEOAD8quKqQMcGADwAQH4Ad4DgALQBYoCDAgAEAEYZSBbKE8wDw==&rs=AOn4CLA1D-aMWckiHpbJgznPYwtvp-aQ5w)](https://www.youtube.com/shorts/eWoegbco6p8 "Dabao N64 keychain - Demo - Dabao Hackathon")

# Wiring

The N64 controller data pin is expected to be wired to PB2.


## Build instructions

Build the N64 rom:

```
cd n64
make
```

Build and flash the Dabao firmware:

```
bao_flash.sh build
bao_flash.sh flash <port> --persistent
```

## Requirements

- **Python 3:** Required for UF2 signing and serial flashing
- **pyserial:** `pip install pyserial`
- **pure25519:** `pip install pure25519`
- **USB-serial adapter:** PB14 (TX), PB13 (RX), 115200 baud for serial output

### Toolchain Setup

Download xpack riscv-none-elf-gcc 15.2.0 from:
https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases

Extract it into the SDK root so the folder structure looks like:

```
dabao_sdk/
  xpack-riscv-none-elf-gcc-15.2.0-1/
    bin/
      riscv-none-elf-gcc
      ...
  bao_flash.bat
  ...
```

The build script finds it automatically. Alternatively, add the toolchain's `bin/` folder to your system PATH.


Building the N64 rom requires libdragon and tiny3d. Environment variables `N64_INST` must point to libdragon toolchain and `T3D_INST` to tiny3d.
