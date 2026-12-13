# A Baochip-1x based keychain for N64

TODO

Credits to [Armstrong Subero](https://github.com/ArmstrongSubero) for the [Dabao SDK](https://github.com/ArmstrongSubero/dabao-sdk).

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
