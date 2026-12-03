//! What Velocitty tells applications it is: the TERM it sets for its
//! child (and answers XTGETTCAP TN with), TERM_PROGRAM, and its answers to
//! the device attribute and version queries.
pub const term = "xterm-256color";
pub const program = "velocitty";

/// DA1: a VT220 (62) with ANSI color (22) and rectangular editing (28).
pub const da1 = "\x1b[?62;22;28c";
/// DA2: terminal type 1 (VT220), firmware version 1.
pub const da2 = "\x1b[>1;000001;0c";
/// DA3 unit id: "FOOT" in hex, as inherited from foot.
pub const da3 = "\x1bP!|464f4f54\x1b\\";
/// XTVERSION answers "ghostty" on purpose: Claude Code enables kitty
/// graphics (Unicode placeholders) only for terminals named kitty or
/// ghostty, so Velocitty is identified by TERM_PROGRAM alone. Pinned by the
/// vt test "claude code image probe sees a kitty-graphics terminal".
pub const xtversion = "\x1bP>|ghostty\x1b\\";
