#!/usr/bin/env python3
"""Which of eax/ecx/edx a hooked function's callers can read after it returns (docs/PORT_PLAN.md §2.3). An adapter
needs to reproduce only those.

For every direct call site of each address in the recomp's lifted shards (RCALL*/RJMP), the code after the call is
followed through gotos and both sides of every conditional jump. A register is live at the site if, on some path, it
is read before it is written. These all count as reads, conservatively:
  - leaving the function (RETURN, a tail jump, a trap);
  - a further call (the callee might take it as an argument);
  - a line the scanner cannot classify.
With --exe, the exe's data sections are also searched for the address. A match means the function may be reached
through a pointer, whose callers cannot be scanned, so every register is reported live.

usage: dead_after_call.py [--shards ../fnv-web-recomp/out/recomp] [--exe ../game/FalloutNV.exe] ADDR...
prints per address: call sites, and for each register "dead" or "LIVE (site, path)"; exit 0 always."""
import argparse
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REGS = ('eax', 'ecx', 'edx')
FUNC = re.compile(r'^(?:static inline )?void (f|fl)_([0-9a-f]{8})\(FnvCpu& s_\)\n\{\n(.*?)^\}\n', re.M | re.S)


def parse_body(body):
    lines = [l.split('  // ')[0].strip() for l in body.split('\n')]
    lines = [l for l in lines if l]
    labels = {}
    for i, l in enumerate(lines):
        m = re.match(r'^(L_[0-9a-f]{8}):$', l)
        if m:
            labels[m.group(1)] = i
    return lines, labels


def classify(line, reg):
    """'w' written (and not read), 'r' read, None neither"""
    pat = r'\bs\.%s\b' % reg
    if not re.search(pat, line) and not re.search(r'\bSAHF\(|\bFSW_AT\(', line) if reg == 'eax' else not re.search(pat, line):
        return None
    m = re.match(r'^s\.%s = (.*);$' % reg, line)
    if m and not re.search(pat, m.group(1)):
        return 'w'
    # `{ ...; s.eax = (uint32_t)(r_); }` forms: a read if the register appears before the final assignment
    m = re.match(r'^\{(.*)s\.%s = \(uint32_t\)\(r_\); \}$' % reg, line)
    if m:
        return 'r' if re.search(pat, m.group(1)) else 'w'
    if reg == 'eax' and re.search(r'\bFSW_AT\(', line) and re.match(r'^s\.eax = \(s\.eax & 0xffff0000u\)', line):
        return 'r'                                  # fnstsw ax keeps the upper half
    return 'r'


def live_after(lines, labels, start, reg, budget=4000):
    """the first path on which reg is read before written, or None"""
    stack, seen = [(start, ())], set()
    while stack:
        i, path = stack.pop()
        while True:
            if i >= len(lines) or (i, reg) in seen:
                break
            seen.add((i, reg))
            budget -= 1
            if budget < 0:
                return 'scan budget exceeded'
            l = lines[i]
            if re.match(r'^L_[0-9a-f]{8}:$', l):
                i += 1
                continue
            m = re.match(r'^if \((.*)\) goto (L_[0-9a-f]{8});$', l)
            if m:
                if re.search(r'\bs\.%s\b' % reg, m.group(1)):
                    return 'condition at line %d' % i
                stack.append((labels.get(m.group(2), len(lines)), path + (i,)))
                i += 1
                continue
            m = re.match(r'^goto (L_[0-9a-f]{8});$', l)
            if m:
                i = labels.get(m.group(1), len(lines))
                continue
            if re.search(r'\bRETURN\(', l) and not re.search(r'\b(RJMP|TAILCALL|fnv_trap)\b', l):
                return 'RETURN'                      # the caller's callers decide (live_in_callers)
            if re.search(r'\b(RJMP|TAILCALL|fnv_trap)\b', l):
                return 'leaves the function: ' + l[:60]
            if re.search(r'\b(RCALL|RCALLK|RCALLI|RCALLIK)\(', l):
                return 'reaches another call: ' + l[:60]
            c = classify(l, reg)
            if c == 'w':
                break
            if c == 'r':
                return 'read: ' + l[:80]
            i += 1
    return None


class Program:
    """all lifted functions and their direct call sites, for following a register out through RETURN"""
    def __init__(self, shards, exe):
        self.sites, self.exe, self.refs = {}, exe, {}
        for p in sorted(Path(shards).glob('recomp_[0-9][0-9].cpp')):
            for m in FUNC.finditer(p.read_text(errors='replace')):
                if m.group(1) == 'fl':
                    continue
                lines, labels = parse_body(m.group(3))
                for i, l in enumerate(lines):
                    c = re.search(r'\b(RCALLK?|RJMP)\((?:f|fl)_([0-9a-f]{8})\b', l)
                    if c:
                        self.sites.setdefault(c.group(2), []).append((m.group(2), i, c.group(1), lines, labels))

    def data(self, addr):
        if addr not in self.refs:
            self.refs[addr] = data_refs(self.exe, int(addr, 16)) if Path(self.exe).exists() else ['(no exe)']
        return self.refs[addr]

    def live(self, addr, reg, depth=0, chain=()):
        """None if reg is dead after every return from addr, else why it may be read"""
        if depth > 5:
            return 'too deep: ' + ' <- '.join(chain)
        if self.data(addr):
            return '%s is referenced from data (%s)' % (addr, ', '.join(self.data(addr))) + (
                ' via ' + ' <- '.join(chain) if chain else '')
        for fn, i, kind, lines, labels in self.sites.get(addr, []):
            if kind == 'RJMP':
                r = self.live(fn, reg, depth + 1, chain + (fn + ' (tail jump)',))
            else:
                r = live_after(lines, labels, i + 1, reg)
                if r == 'RETURN':
                    r = self.live(fn, reg, depth + 1, chain + (fn,))
                elif r:
                    r = 'after the call in %s: %s' % (fn, r) + (' via ' + ' <- '.join(chain) if chain else '')
            if r:
                return r
        return None


def data_refs(exe, addr):
    d = Path(exe).read_bytes()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    nsec = struct.unpack_from('<H', d, pe + 6)[0]
    opt = struct.unpack_from('<H', d, pe + 20)[0]
    base = struct.unpack_from('<I', d, pe + 24 + 28)[0]
    o, hits = pe + 24 + opt, []
    needle = struct.pack('<I', addr)
    for _ in range(nsec):
        name = d[o:o + 8].rstrip(b'\0').decode(errors='replace')
        va, rs, ra, chars = struct.unpack_from('<I', d, o + 12)[0], *struct.unpack_from('<II', d, o + 16), \
            struct.unpack_from('<I', d, o + 36)[0]
        if not chars & 0x20:                         # not code: data sections (.rdata, .data)
            j = d.find(needle, ra, ra + rs)
            while j >= 0:
                if (j - ra) % 4 == 0:
                    hits.append('%s %08x' % (name, base + va + j - ra))
                j = d.find(needle, j + 1, ra + rs)
        o += 40
    return hits


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--shards', default=str(ROOT.parent / 'fnv-web-recomp/out/recomp'))
    ap.add_argument('--exe', default=str(ROOT.parent / 'game/FalloutNV.exe'))
    ap.add_argument('addrs', nargs='+')
    a = ap.parse_args()
    prog = Program(a.shards, a.exe)
    for w in sorted(x.lower().removeprefix('0x') for x in a.addrs):
        print('%s: %d direct call sites; data references: %s' % (w, len(prog.sites.get(w, [])),
                                                                 ', '.join(prog.data(w)) or 'none'))
        for reg in REGS:
            why = prog.live(w, reg)
            print('  %s: %s' % (reg, 'LIVE (' + why + ')' if why else 'dead'))


if __name__ == '__main__':
    main()
