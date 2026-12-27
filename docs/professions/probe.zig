const std = @import("std");
const workshop = @import("workshop");
pub fn main() !void {
    var args = try std.process.argsWithAllocator(std.heap.page_allocator);
    defer args.deinit();
    _ = args.next();
    const character = try std.fmt.parseInt(u64, args.next().?, 10);
    const now = try std.fmt.parseInt(i64, args.next().?, 10);
    var req: [14]u8 = undefined;
    _ = try std.fmt.hexToBytes(&req, args.next().?);
    if (req[0] != 0xe6) return error.BadOpcode;
    var ack: [39]u8 = undefined;
    try workshop.serve(character, &req, &ack, now);
    try std.fs.File.stdout().writeAll(&std.fmt.bytesToHex(ack, .lower));
}
