"""Compile the shipped Caldeira layout and deterministic strike tables for Zig."""
from pathlib import Path
import hashlib
import json
import sys
import caldera
import combat


def generate():
    plan = json.loads(caldera.PLAN.read_bytes())
    graph, marks, start = caldera.validate(plan)
    profiles = json.loads((caldera.ROOT / 'bosses.json').read_bytes())
    combat.validate_profiles(profiles)
    def cell(p):
        return p[1]*48+p[0]
    masks = [0]*2304
    for (x,z), neighbours in graph.items():
        for i,q in enumerate(((x+1,z),(x-1,z),(x,z+1),(x,z-1))):
            if q in neighbours:
                masks[cell((x,z))] |= 1 << i
    fights = combat.encounters(plan, marks, profiles)
    def array(v):
        return '.{ ' + ', '.join(map(str,v)) + ' }'
    strikes=[]
    for f in fights.values():
        if any(any(p.get('patterns', [])) for p in f['b']['phases']):
            raise ValueError('Timed masks require a different protocol')
        steps=[f".{{ .hp = {f['hp']}, .cost = 0 }}"]
        while f['hp']:
            cost,_ = combat.strike(f)
            steps.append(f".{{ .hp = {f['hp']}, .cost = {round(1000*cost)} }}")
            if len(steps)>255:
                raise ValueError('Too many strikes')
        strikes.append('&'+array(steps))
    exit_cell = next(cell(p) for p,m in marks.items() if m=='sortie')
    body = [
        f'pub const entrance = {cell(start)};',
        f'pub const exit = {exit_cell};',
        f'pub const seconds = {plan["time_limit_minutes"]*60};',
        f'pub const level = {plan["min_level"]};',
        f'pub const targets = [4]u16{array(map(cell, fights))[1:]};',
        'pub const Strike = struct { hp: u32, cost: u32 };',
        'pub const strikes = [4][]const Strike{\n    '+',\n    '.join(strikes)+',\n};',
        'pub const edges = [2304]u8{\n'+''.join('    '+', '.join(map(str,masks[n:n+48]))+',\n' for n in range(0,2304,48))+'};'
    ]
    content = '\n'.join(body)+'\n'
    fingerprint = hashlib.sha256(content.encode()).hexdigest()[:16]
    return ('// Generated with Broken Sky server/caldera/export_zig.py.\n'
            f'pub const fingerprint: u64 = 0x{fingerprint};\n'+content)


if __name__ == '__main__':
    Path(sys.argv[1]).write_bytes(generate().encode())
