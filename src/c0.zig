//! C0 controls (0x00..0x1F) and DEL.

const Vt = @import("vt.zig").VtState;

pub fn dispatch(vt: *Vt, byte: u8) void {
    // Every control ends the open grapheme cluster.
    vt.join.ok = false;
    switch (byte) {
        0x08 => vt.backspace(),
        0x09 => vt.tab(),
        // terminfo cud1/ind is LF: down, same column. NEL (ESC E / C1 0x85) is CR+LF.
        // Cooked shells get column 0 because the PTY slave has OPOST|ONLCR,
        // so the kernel turns their NL into CR NL before we see it.
        0x0A, 0x0B, 0x0C => vt.index(),
        0x0D => vt.carriageReturn(),
        0x0E => vt.charsets.gl = 1, // SO
        0x0F => vt.charsets.gl = 0, // SI
        else => {},
    }
}
