//! Character sets: G0..G3, the one invoked into GL, and single shifts
//! (an ISO 2022 subset with ASCII and DEC Special Graphics).

pub const Charset = enum {
    ascii,
    dec_special,

    /// The set a designation's final byte names (`ESC ( 0`: DEC Special Graphics).
    pub fn of(final: u8) Charset {
        return if (final == '0') .dec_special else .ascii;
    }
};

pub const Charsets = struct {
    g: [4]Charset = @splat(.ascii),
    /// Which of `g` GL invokes (SI/SO, LS2/LS3).
    gl: u2 = 0,
    /// SS2/SS3: the set for the next printable character only.
    single: ?u2 = null,

    /// ASCII prints as itself: GL holds ASCII and no single shift is pending.
    pub fn plain(self: Charsets) bool {
        return self.single == null and self.g[self.gl] == .ascii;
    }

    /// The set GL invokes.
    pub fn active(self: Charsets) Charset {
        return self.g[self.gl];
    }

    /// The code point printing `cp` shows; uses up a single shift.
    pub fn map(self: *Charsets, cp: u21) u21 {
        if (cp < 0x20 or cp > 0x7e) return cp;
        const idx = self.single orelse self.gl;
        self.single = null;
        if (self.g[idx] != .dec_special) return cp;
        return mapDecSpecial(cp);
    }
};

fn mapDecSpecial(cp: u21) u21 {
    return switch (cp) {
        '`' => 0x25C6,
        'a' => 0x2592,
        'f' => 0x00B0,
        'g' => 0x00B1,
        'j' => 0x2518,
        'k' => 0x2510,
        'l' => 0x250C,
        'm' => 0x2514,
        'n' => 0x253C,
        'o' => 0x23BA,
        'p' => 0x23BB,
        'q' => 0x2500,
        'r' => 0x23BC,
        's' => 0x23BD,
        't' => 0x251C,
        'u' => 0x2524,
        'v' => 0x2534,
        'w' => 0x252C,
        'x' => 0x2502,
        'y' => 0x2264,
        'z' => 0x2265,
        '{' => 0x03C0,
        '|' => 0x2260,
        '}' => 0x00A3,
        '~' => 0x00B7,
        '_' => 0x00A0,
        else => cp,
    };
}
