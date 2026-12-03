//! The benchmark with every obsolescence proof timed (`-Dbench-profile`).
const bench = @import("bench.zig");
pub const main = bench.main;
pub const obsolescence_profiler = bench.ObsolescenceProfiler;
