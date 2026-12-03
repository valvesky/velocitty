//! ESC (not CSI/OSC/DCS/APC) sequences: charset, cursor save, index, RIS.

const Vt = @import("vt.zig").VtState;

pub fn dispatch(vt: *Vt, bytes: []const u8) void {
    if (bytes.len < 2 or bytes[0] != 0x1b) return;
    switch (bytes[1]) {
        'D' => vt.index(),
        'E' => {
            vt.carriageReturn();
            vt.index();
        },
        'H' => vt.setTab(),
        'M' => vt.reverseIndex(),
        'N' => vt.charsets.single = 2, // SS2
        'O' => vt.charsets.single = 3, // SS3
        '7' => vt.saveCursor(),
        '8' => vt.restoreCursor(),
        'c' => vt.reset(),
        'n' => vt.charsets.gl = 2, // LS2
        'o' => vt.charsets.gl = 3, // LS3
        '=' => vt.flags.app_keypad = true,
        '>' => vt.flags.app_keypad = false,
        '(', ')', '*', '+' => if (bytes.len >= 3) {
            vt.charsets.g[bytes[1] - '('] = .of(bytes[2]);
        },
        '#' => if (bytes.len >= 3 and bytes[2] == '8') vt.decaln(),
        else => {},
    }
}
