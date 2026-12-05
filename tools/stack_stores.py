#!/usr/bin/env python3
"""Mark the guest's own-stack memory accesses in a recompiled shard (tools/recomp.py runs this last, on each shard).

A build with x86 store order (fnv_recomp.h FNV_TSO_STORES) makes every guest store a release store, because the game's
spinlocks release with plain stores. A thread's own stack needs no ordering, and it is most of the stores (PUSH alone
is over half). This rewrites those accesses to the MS8..MSD macros, which are always plain:
  - every access addressed from esp ((uint32_t)(0u + s.esp ...)),
  - in a function that sets up a standard frame (PUSH(s.ebp); s.ebp = (uint32_t)(s.esp);) and never points ebp
    anywhere else, every access at a negative ebp offset (its locals).
PUSH/POP use MS32 in fnv_recomp.h. Without FNV_TSO_STORES the MS and M macros are the same, so this changes nothing
there. Idempotent.

usage: stack_stores.py <shard.cpp>...   (rewrites in place; prints the counts)"""
import re
import sys

ESP = re.compile(r'\bM(8|16|32|64|F|D)\(\(uint32_t\)\(0u \+ s\.esp\b')
EBP = re.compile(r'\bM(8|16|32|64|F|D)\(\(uint32_t\)\(0u \+ s\.ebp - ')
FUNC = re.compile(r'^(?:static inline )?void (?:f|fl)_[0-9a-f]{8}\(FnvCpu& s_?\)\n\{', re.M)
EBP_SET = re.compile(r'\bs\.ebp = ([^;]*);')
FRAME = re.compile(r'\A[^\n]*\n\{\n(?:[^\n]*\n){0,12}?\s*PUSH\(s\.ebp\);[^\n]*\n\s*s\.ebp = \(uint32_t\)\(s\.esp\);')
EBP_OK = {'(uint32_t)(s.esp)', '(uint32_t)(POP())'}


def mark(src):
    """Returns (new source, esp accesses marked, ebp accesses marked, frame functions)."""
    src, n_esp = ESP.subn(r'MS\1((uint32_t)(0u + s.esp', src)
    starts = [m.start() for m in FUNC.finditer(src)] + [len(src)]
    out = [src[:starts[0]]]
    n_ebp = frames = 0
    for a, b in zip(starts, starts[1:]):
        fn = src[a:b]
        if FRAME.match(fn) and all(v.strip() in EBP_OK for v in EBP_SET.findall(fn)):
            fn, k = EBP.subn(r'MS\1((uint32_t)(0u + s.ebp - ', fn)
            n_ebp += k
            frames += 1
        out.append(fn)
    return ''.join(out), n_esp, n_ebp, frames


def main():
    tot = [0, 0, 0]
    for p in sys.argv[1:]:
        with open(p) as f:
            src = f.read()
        new, e, b, fr = mark(src)
        if new != src:
            with open(p, 'w') as f:
                f.write(new)
        tot = [tot[0] + e, tot[1] + b, tot[2] + fr]
    print('stack stores: %d esp accesses, %d ebp-local accesses in %d frame functions' % tuple(tot))


if __name__ == '__main__':
    main()
