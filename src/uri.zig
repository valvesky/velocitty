//! What a link target may be (RFC 3986): the characters URL detection
//! takes and opening accepts, and the length kept and opened.

/// The longest target kept or opened.
pub const max_len = 8192;

/// An RFC 3986 URI character (unreserved, reserved or `%`).
pub fn isByte(b: u8) bool {
    if (b >= '0' and b <= '9' or b >= 'a' and b <= 'z' or b >= 'A' and b <= 'Z') return true;
    for ("-._~:/?#[]@!$&'()*+,;=%") |c| if (b == c) return true;
    return false;
}
