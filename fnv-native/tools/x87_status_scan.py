#!/usr/bin/env python3
"""Whole-program check: does any code read the x87 condition codes (c0/c2/c3) that it did not set itself since its
entry or its last call? If none does, the condition codes are dead across every call and return, so a native
replacement need not reproduce the ones it leaves (docs/PORT_PLAN.md §2.3; the x87 analogue of fnv-web-recomp's
tools/flags_scan.py for EFLAGS).

In the lifted shards:
- reads are fnstsw: FSW_AT(...) / FSW();
- writes are FCOM(...) and fxam (all three bits) and fprem (c2 only);
- a call (RCALL*), entering the function, and a tail jump continuing elsewhere count as "set by someone else".

Every path from each function entry and from after every call is followed through gotos and both arms of conditional
jumps. A read reached with any of the three bits not set on that path is reported.

usage: x87_status_scan.py [--shards ../fnv-web-recomp/out/recomp]  -> prints the reads found (exit 1 if any)"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FUNC = re.compile(r'^(?:static inline )?void (f|fl|fo)_([0-9a-f]{8})\(FnvCpu& s_\)\n\{\n(.*?)^\}\n', re.M | re.S)
ALL = 7


def scan_function(body):
    lines = [l.split('  // ')[0].strip() for l in body.split('\n')]
    addrs = [(re.search(r'//\s*([0-9a-f]{8}) ', l) or [None, ''])[1] for l in body.split('\n')]
    keep = [(l, a) for l, a in zip(lines, addrs) if l]
    lines = [l for l, _ in keep]
    addrs = [a for _, a in keep]
    labels = {m.group(1): i for i, l in enumerate(lines) for m in [re.match(r'^(L_[0-9a-f]{8}):$', l)] if m}
    found = []
    # starts: the entry, and the line after every call (all with nothing known)
    starts = [0] + [i + 1 for i, l in enumerate(lines) if re.search(r'\bRCALL(K|I|IK)?\(', l)]
    seen = set()
    stack = [(i, 0) for i in starts]
    while stack:
        i, known = stack.pop()
        while i < len(lines):
            if (i, known) in seen:
                break
            seen.add((i, known))
            l = lines[i]
            reads = bool(re.search(r'\bFSW_AT\(|\bFSW\(\)', l))
            if reads and known != ALL:
                found.append((addrs[i] or 'line %d' % i, l[:100]))
                known = ALL                           # report once per path
            if re.search(r'\bFCOM\(', l) or ('s.c0 = 0; s.c2 = 0; s.c3 = 0' in l):
                known = ALL
            elif re.search(r'fmod\(ST\(0\), ST\(1\)\); s\.c2 = 0', l):
                known |= 2
            if re.search(r'\bRCALL(K|I|IK)?\(', l) or re.search(r'\b(RETURN|RJMP|TAILCALL|fnv_trap)\b', l):
                break                                 # after a call: its own start; leaving: done
            m = re.match(r'^if \(.*\) goto (L_[0-9a-f]{8});$', l)
            if m:
                stack.append((labels.get(m.group(1), len(lines)), known))
                i += 1
                continue
            m = re.match(r'^goto (L_[0-9a-f]{8});$', l)
            if m:
                i = labels.get(m.group(1), len(lines))
                continue
            i += 1
    return found


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--shards', default=str(ROOT.parent / 'fnv-web-recomp/out/recomp'))
    a = ap.parse_args()
    nfun = nread = 0
    bad = []
    seen_fns = set()
    for p in sorted(Path(a.shards).glob('recomp_[0-9][0-9].cpp')):
        for m in FUNC.finditer(p.read_text(errors='replace')):
            if m.group(1) == 'fl' or m.group(2) in seen_fns:
                continue                              # leaf copies are the same text as their originals
            seen_fns.add(m.group(2))
            nfun += 1
            body = m.group(3)
            nread += len(re.findall(r'\bFSW_AT\(|\bFSW\(\)', body))
            for where, line in scan_function(body):
                bad.append('%s_%s at %s: %s' % (m.group(1), m.group(2), where, line))
    print('%d functions, %d status-word reads; %d read condition codes the function did not set since its entry or '
          'its last call' % (nfun, nread, len(bad)))
    for b in bad[:60]:
        print('  ' + b)
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
