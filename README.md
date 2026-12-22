<div align="center">

<img src="assets/chevron.svg" width="128" alt="Velocitty logo">

# Velocitty

Simple fast terminal emulator for Windows and Linux.

[![Release](https://img.shields.io/github/v/release/valvesky/velocitty?style=flat-square)](https://github.com/valvesky/velocitty/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/valvesky/velocitty/total?style=flat-square)](https://github.com/valvesky/velocitty/releases)
[![License](https://img.shields.io/github/license/valvesky/velocitty?style=flat-square)](LICENSE)

</div>

## Features
- Graphics (kitty protocol)

## Anti-Features
- No multiplexing.
- No support for old CPUs.

## Installing

Get the [latest release](https://github.com/valvesky/velocitty/releases/latest).

**Windows** (10 1903 or later): run the `-setup.exe`, or unpack the `.zip` and keep its files together.

> [!NOTE]
> The Windows files are unsigned, so SmartScreen may warn. Choose **More info**, then **Run anyway**.

**Linux** (glibc 2.34 or later, with fontconfig): unpack the `.tar.gz` for your CPU, then run this in its directory:

```sh
sudo make install
```

x86-64 needs a CPU with AVX2. ARM64 is supported on Linux.

### From source

Needs GCC, and the X11 headers on Linux (`libx11-dev`).

```sh
gcc -O2 -o build build.c
./build release
```

## Contributing

Follow [style guide](STYLE.md)

## License
- [MIT License](LICENSE)
