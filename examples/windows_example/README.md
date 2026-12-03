# Windows example

Flash an ESP chip from a Windows PC over a COM port, using the native Win32
serial API (no POSIX layer, no Python).

Two connections are supported:

- **USB-to-UART adapter** (CP2102, CH340, FT232, …) with the usual
  auto-reset circuit. Reset and boot-mode entry are driven through the
  **DTR/RTS** lines, like esptool's classic reset.
- **USB JTAG Serial** (ESP32-C3/S3/C6/H2/P4 native USB). The port is
  recognised from its USB VID/PID (`303A:1001`) and the USB JTAG Serial reset
  sequence is used instead. The device re-enumerates after the reset; the
  flasher waits for the COM port to come back.

## Prerequisites

- CMake ≥ 3.22
- Visual Studio 2022 (MSVC) with the "Desktop development with C++" workload
- An ESP chip connected over USB, showing up as a COM port in Device Manager

## Build

From a Developer Command Prompt (or any shell where CMake can find a
compiler):

```
cd examples\windows_example
cmake -B build
cmake --build build --config Release
```

No firmware files need to be present at build time — binaries are passed as
command-line arguments at run time.

## Run

```
build\Release\windows_flasher.exe [OPTIONS] <addr1> <file1> [<addr2> <file2> ...]

Options:
  -p, --port <device>   Serial device (default: COM3)
  -b, --baud <rate>     Baud rate     (default: 115200)
  -n, --no-stub         Use ROM bootloader instead of stub (stub is default)
  -h, --help
```

Addresses can be decimal or hexadecimal (with `0x` prefix). COM ports above
`COM9` work as-is; the port adds the `\\.\` prefix itself.

### USB-to-UART adapter

```
windows_flasher.exe -p COM4 -b 115200 ^
    0x1000  bootloader.bin ^
    0x8000  partition-table.bin ^
    0x10000 app.bin
```

### USB JTAG Serial

```
windows_flasher.exe -p COM10 ^
    0x0     bootloader.bin ^
    0x8000  partition-table.bin ^
    0x10000 app.bin
```

## Notes

- With the Windows `usbser.sys` driver, line state changes only take effect
  while RTS is asserted, so the port always sets RTS after DTR. This matches
  what esptool does on Windows.
- Only one program can hold a COM port open. Close serial monitors (including
  `idf.py monitor`) before flashing.
