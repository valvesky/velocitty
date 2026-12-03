# Changelog

What changed in each Velocitty release. The design pages in `docs/` explain
the larger changes.

## 1.3.1

Progress-bar redraws proven obsolete are skipped under input pressure,
links are clickable, and many terminal-correctness fixes. See
[docs/design-1.3.1.html](docs/design-1.3.1.html).

### Output handling

- Progress-bar redraws of 64 bytes or more are skipped when a later update covers them.
- Scrolling moves rows instead of copying cells.
- Escape sequences with more than 32 parameters no longer corrupt the last one.

### Links

- Plain-text `http://`, `https://` and `www.` URLs are detected and underlined, across soft-wrapped rows, without trailing punctuation. Only rows that changed are scanned again: a keystroke frame with 138 links on a 250x70 screen went from 32.8 us to 0.74 us.
- OSC 8 hyperlinks keep their target per cell.
- Ctrl+click (Ctrl+Shift+click while an application reports the mouse) opens the OSC 8 target, else the detected URL, with `xdg-open` on Linux. The hand pointer shows only over links a click would open: `http`, `https`, `ftp`, `mailto`, and `file://` on this host that exists and is not executable. A click on any other link selects text.

### Graphics

- Kitty graphics supports zlib-compressed images (`o=z`), and replies include both the image and placement ID.
- Kitty Unicode placeholders (`U=1` virtual placements). XTVERSION answers "ghostty" so Claude Code enables kitty graphics.
- Images are decoded with wuffs instead of stb_image: about twice as fast for PNG, and Apple CgBI PNGs and JPEGs missing their end marker now load.
- Images decode on worker threads when they first become visible; uploads read only the header, so a large image no longer stalls a frame.
- Images on screen are redrawn only when they change: typing next to a full-window image costs 0.05 ms per frame instead of 2.6 ms.
- Kitty commands that leave images unchanged no longer mark every line dirty.
- Sixel images are drawn at their own pixel size instead of being stretched to whole cells.
- A sixel geometry set with XTSMGRAPHICS is held to the larger of the grid and 2048 px, so an application can no longer make the decoder allocate gigabytes.
- PNG, JPEG and GIF images larger than the decoder takes (4096 px) are refused at upload with `EINVAL`, instead of being acknowledged and then dropped.

### Terminal correctness

- Saving and restoring the cursor (DECSC/DECRC) keeps the underline color and an indexed foreground color.
- A terminal reset (RIS) still sends replies already owed and a title set just before it, and restores the default pointer shape.
- DECRQSS reports the foreground, background and underline colors.
- The kitty keyboard protocol reports only the flags Velocitty implements (disambiguate, report all keys), so applications don't wait for events that never come.
- Rectangle fills (DECFRA, DECALN) keep the underline color; DECFRA accepts `~` and ignores characters above 255.
- DECRARA toggles any underline shape off, and back on as a single underline.
- Resetting the cursor color (OSC 112) repaints it right away.

### Fonts

- Fonts can be memory-mapped instead of copied.
- Exact bold and italic lookups find their face, and family names containing `-`, `:` or `,` reach fontconfig intact.
- Any fontconfig change (configuration, installed fonts, caches) reloads the fonts, without reloading the theme or resetting colors an application set.
- The font cache file format changed; the old cache is rebuilt once.

### Desktop

- The vici desktop's theme is read and followed live; inside a vici session it wins over Omarchy's.
- On Linux, the frame rate follows the monitor the window is on.
- Peak on Wayland loads the compose table and keymap lazily, for a faster start.
- Environment values longer than 255 bytes (e.g. `TERM`, `COLUMNS`) are no longer unset after the shell starts.

### Packaging, benchmarks and code

- AUR packages: `velocitty-bin` and `velocitty-git`.
- Opt-in startup stage trace (`VELOCITTY_STARTUP_TRACE`) and a first-key latency benchmark.
- The code base was restructured so each concern has one owner, and tests check behaviour through the terminal as an application drives it. The test build fails if a source or test file is left out.

## 1.3.0-hotfix2

Platform fixes for Windows and macOS on top of 1.3.0.

### Windows

- IME input (Chinese, Japanese, Korean) works: the message loop no longer skips the input-method windows, and the candidate window follows the cursor.
- CJK text renders: fonts stored in TrueType collections (`.ttc`, e.g. Microsoft YaHei, MS Gothic, SimSun) now load, localized family names are accepted, and Malgun Gothic is a fallback for Hangul.
- Ctrl+Backspace no longer also deletes the next character.
- Alt+letter no longer beeps; Alt+F4 and Alt+Space work.
- Dragging a selection outside the window no longer leaves it stuck.
- Precision touchpads scroll smoothly instead of a full step per tiny movement.
- Lower typing latency (1 ms timer resolution) and only changed rows are redrawn.

### macOS

- Text no longer fades while typing or when TUIs switch screens (Core Animation cross-fade disabled).
- Holding a key repeats instead of opening the accent popup.
- IME composition: Return and Backspace go to the input method while composing, and the candidate window follows the cursor.
- Colors are tagged sRGB, so themes look right on Display P3 screens.
- Output wakes the event loop immediately and frames follow the display refresh rate.

### Configuration

- Config and font errors are shown inside the window when there is no console, with the line and column of TOML errors.
- Default font size is 12 pt on Windows and macOS.
- `~/.config/velocitty/config.toml` (`%USERPROFILE%\.config\velocitty\config.toml` on Windows) is read when the platform config file does not exist.

## 1.3.0

A new input ring and pre-parser that skip painting output proven obsolete.
See [docs/design-1.3.html](docs/design-1.3.html).

### Performance and output handling

- Bounded, reusable parser metadata and shared CSI parsing.
- Direct stream-buffer reads and image-buffer handoff to reduce copying for large transfers.
- SIMD UTF-8 decoding and bulk text-printing paths.
- Reduced terminal cells to 8 bytes using shared, interned styles.
- Style-table compaction and renderer invalidation when style IDs change.

### Unicode and text

- Unicode 18 grapheme-break tables.
- Extended grapheme-cluster handling with mode 2027 support.
- Improved combining marks, variation selectors, emoji sequences, and cluster-width changes at line boundaries.
- Added combining-mark rendering and Hangul-jamo composition.
- Updated selection and copying to preserve complete grapheme clusters.
- Preserved clusters through insertion, deletion, erasure, and reflow.
- Preserved styled trailing spaces and active/saved cursor positions through wide-glyph reflow.

### Graphics

- Anchored kitty and sixel images to scrollback lines.
- Updated image placement handling for scrolling regions and history expiration.
- Deferred eligible image decoding until a placement becomes visible.
- Improved image-transfer ownership, cleanup, and retransmission handling.
- Added support for image strings larger than the input ring.
- Preserved anchors, blank-cell placements and the scrolled viewport through resize/reflow.
- Corrected natural/scaled cursor advancement, pending wrap and sixel double-scrolling.
- Retained named image data for re-placement after clears and lowercase deletion.
- Added bounded, decode-independent cache accounting and unplaced-first eviction.
- Refined visible/point/placement-ID deletion and cancellation of unfinished uploads.
- Kept anonymous/sixel image IDs distinct from existing named Kitty images, including ID wraparound.
- Bounded sixel RGB scaling and header counters, and corrected allocation-failure cleanup.

### Font loading

- Resolve the configured primary or system monospace font without hardcoded preferred paths.
- Load styled and fallback faces on demand, preserve fallback order, deduplicate data and cache failed lookups.
- Keep valid blank glyphs from triggering unnecessary fallback loads during ASCII warmup.
- Make rendering benchmarks follow application font selection and parser-only benchmarks font-free.
- Preserve selected font-collection members in primary loading, lazy fallback identity and rasterization.

### Correctness and input

- Hardened paste handling against escape/control injection; allocation failures no longer fall back to raw input.
- Fixed composed Unicode input under Kitty's all-keys reporting mode.
- Fixed no-button mouse-motion reporting and urxvt mouse-button encoding.
- Propagated resize allocation errors instead of silently publishing inconsistent dimensions.
- Reaped Linux notification child processes and protected notification arguments with `--`.
- Corrected raw C1-byte handling, reset behavior, and soft-wrap clearing during erasure.
- Preserved existing cells during tabulation and the live cursor content during height-only window shrinking.
- Retained rectangle-copy source cells during pressure parsing and honored updated extended palette entries.
- Corrected reverse-video repainting and selection highlights after framebuffer scroll reuse.

### Benchmarks and tests

- Added Ghostty-compatible headless `+terminal-stream` benchmarking.
- Added automated Ghostty throughput comparisons with raw samples and generated charts.
- Changed the chart to grouped horizontal bars with independent, zero-based linear scales.
- Added startup comparisons for Velocitty, foot, and Monstar.
- Expanded parsing, graphics, drain, firehose, and rendering benchmark workloads.
- Added configurable benchmark optimization and a `bench-install` target.
- Added differential firehose tests, split-input sweeps, seeded fuzzing, and Unicode/rendering regressions.
- Removed the obsolete standalone rendering/golden-test harness and older benchmark implementations.

### Packaging and documentation

- Consolidated icons, desktop metadata, and Windows resources under `assets/`.
- Updated icon generation to use the canonical SVG.
- Updated build, packaging, and installer asset paths.
- Added Linux package Makefile installation/uninstallation with PREFIX and DESTDIR support.
- Added design pages, benchmark imagery, storage diagrams and subsystem references.
- Updated README branding, feature descriptions, Linux installation instructions, and the man page.

## Earlier releases

See the tags `v1.2.1` and older and their GitHub releases.
