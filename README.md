<div align="center">

<img src="assets/sprite.png" width="120" alt="Velocitty logo">

# Velocitty

Simple fast terminal emulator for Windows and Linux.

[![Release](https://img.shields.io/github/v/release/valvesky/velocitty?style=flat-square)](https://github.com/valvesky/velocitty/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/valvesky/velocitty/total?style=flat-square)](https://github.com/valvesky/velocitty/releases)
[![License](https://img.shields.io/github/license/valvesky/velocitty?style=flat-square)](LICENSE)

</div>

## Features
- Fast.
- Low memory consuption.
- Graphics (kitty protocol)
- Tabs (Windows)
- Settings window (Windows)
- CPU Rendered.

## Anti-Features
- No multiplexing.
- No support for old CPUs.
- No GPU libraries (faster startup)

## Installing

> [!NOTE]
> The Windows files are unsigned, a warning may be displayed.
> Choose **More info**, then **Run anyway**.

Get the [latest release](https://github.com/valvesky/velocitty/releases/latest).

- **Windows (10 or later):** run the `-setup.exe` file, or unpack the `.zip` and keep its files together.
- **Linux:** unpack the `.tar.gz` for your CPU, then run this in its directory:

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

## Keybinds

| Keys | Action | Linux | Windows |
| --- | --- | :-: | :-: |
| `Ctrl+Shift+C` | Copy the selection | X | X |
| `Ctrl+Shift+V`, `Shift+Insert` | Paste | X | X |
| `Ctrl+Shift+T` | New tab with the default shell |   | X |
| `Ctrl+Shift+Space` | Pick a shell for a new tab |   | X |
| `Ctrl+Shift+W` | Close the tab |   | X |
| `Ctrl+Tab` | Next tab |   | X |
| `Ctrl+Shift+Tab` | Previous tab |   | X |
| `Ctrl+Alt+1` to `Ctrl+Alt+8` | Go to that tab |   | X |
| `Ctrl+Alt+9` | Go to the last tab |   | X |
| `Ctrl+,` | Settings |   | X |

## Benchmarks

```sh
./build bench
./velocitty-bench
./velocitty-bench parse --save=before
./velocitty-bench parse --compare=before
```

Results are compared in processor cycles, as clock speeds vary too much on a laptop.
For a change in startup time, launch the old and the new build in turns:

```sh
./velocitty-bench startup --against=path/to/old/velocitty
```

`velocitty-bench +terminal-stream --data=FILE` works like `ghostty-bench`, and
`velocitty-bench +generate WORKLOAD` writes the output to feed other terminals.

To time whole terminals, run `velocitty-bench +terminal` inside one, or let it launch several in turns:

```sh
./velocitty-bench +versus "velocitty=./velocitty -e" "xterm=xterm -e"
```

The [benchmarking page](docs/benchmarking_categories.html) explains every category.

## Contributing

Follow [style guide](STYLE.md)

## License
- [MIT License](LICENSE)
