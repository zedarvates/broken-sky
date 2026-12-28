//! Offline four-stream fixture. Synthetic clock/identities/ledger only; no server or database.
const std = @import("std");
const sim = @import("dawn");
const Ledger = struct {
    grants: u8 = 0,
    pub fn commit(self: *Ledger, _: [16]u8) !u8 {
        self.grants += 1;
        if (self.grants != 1) return error.DuplicateReward;
        return 20;
    }
};
pub fn main() !void {
    var r = sim.Run.init(.{ 101, 102, 103, 104 }, 0);
    var ledger: [4]Ledger = @splat(.{});
    var seq: [4]u32 = @splat(0);
    const input = std.fs.File.stdin();
    const output = std.fs.File.stdout();
    const read = std.mem.readInt;
    var request: [23]u8 = undefined;
    while (true) {
        const n = try input.readAll(&request);
        if (n == 0) break;
        if (n != request.len) return error.Truncated;
        const now = read(u32, request[0..4], .big);
        const wire = request[4..];
        const i = read(u32, wire[1..5], .big) - 1;
        const next = read(u32, wire[5..9], .big);
        const token = read(u64, wire[9..17], .big);
        const op = try std.meta.intToEnum(sim.Op, wire[17]);
        var response: [28 + sim.size]u8 = @splat(0);
        @memcpy(response[0..19], wire);
        if (wire[0] != 0xd7 or i >= 4 or next <= seq[i] or token != (if (op == .enter) @as(u64, 0) else 42)) {
            response[19] = 3;
        } else {
            seq[i] = next;
            r.act(i, op, wire[18], now);
            if (r.phase != .expired and r.ready & sim.Run.bit(i) != 0) {
                if (op == .use) {
                    const owner = sim.Identity{ .account = i + 1, .character = i + 1 };
                    const c = sim.Chest{ .owner = owner, .operation = @splat(@intCast(i + 1)) };
                    try c.collect(&r.players[i], r.phase, owner, &ledger[i]);
                }
                response[19] = 1;
                std.mem.writeInt(u64, response[20..28], 42, .big);
                sim.encode(&r, i, now, response[28..]);
            }
        }
        try output.writeAll(&response);
    }
}
