// main.zig — entry-point shim for the C test suites. The C suite defines
// usfx_test_main() and returns the number of failed tests; the process exit
// code carries the low 8 bits, capped by the C suite at 255.
//
// SPDX-License-Identifier: MIT

extern fn usfx_test_main() c_int;

pub fn main() u8 {
    const failures: u32 = @bitCast(usfx_test_main());
    return @truncate(failures);
}
