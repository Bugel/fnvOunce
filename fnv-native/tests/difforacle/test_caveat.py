#!/usr/bin/env python3
"""Unit tests for the pass_nan_caveat conditions in tools/difforacle.py (caveat_conditions, bitview_consumers,
the auto-flip gate). usage: python3 -I tests/difforacle/test_caveat.py"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import difforacle as d  # noqa: E402

REG = [(12, [(0, 4, "f"), (4, 4, "f"), (8, 4, "f")])]   # one NiPoint3-shaped object
RAW = [(4, [(0, 4, "r")])]                               # a union leaf (float/int views)
RET = (0, [])
V = 8                                                     # vectors 0..3 tame, 4..7 adversarial
IN_A, IN_B = 0x7fc12345, 0xffd34567


def line(words, hashes=("h0", "h1")):
    return "v - " + "".join(struct.pack("<I", w).hex() for w in words) + " " + " ".join(hashes)


def outputs(i, wa, wb, hashes_b=("h0", "h1")):
    a = [line([0x3f800000] * 3)] * V + [""]
    b = list(a)
    a[i], b[i] = line(wa), line(wb, hashes_b)
    return a, b


def nans(i, *ws):
    return [set() for _ in range(i)] + [set(ws)] + [set() for _ in range(V - i - 1)]


def check(name, got, want):
    ok = (not got) == want
    print(("ok  " if ok else "FAIL") + f" {name}: {got or 'hold'}")
    return ok


def main():
    r = True
    # holds: input NaN vs input NaN, adversarial half
    a, b = outputs(5, [IN_A, 0x3f800000, 0x3f800000], [IN_B, 0x3f800000, 0x3f800000])
    r &= check("input/input NaN selection", d.caveat_conditions(a, b, [5], REG, RET, V, nans(5, IN_A, IN_B)), True)
    # holds: input NaN vs created default NaN (either side, either default sign)
    a, b = outputs(6, [IN_A, 0, 0], [0xffc00000, 0, 0])
    r &= check("input/default NaN", d.caveat_conditions(a, b, [6], REG, RET, V, nans(6, IN_A)), True)
    a, b = outputs(6, [0x7fc00000, 0, 0], [IN_A, 0, 0])
    r &= check("default/input NaN", d.caveat_conditions(a, b, [6], REG, RET, V, nans(6, IN_A)), True)
    # fails (a): a difference in the tame half
    a, b = outputs(2, [IN_A, 0, 0], [IN_B, 0, 0])
    r &= check("tame-half difference", d.caveat_conditions(a, b, [2], REG, RET, V, nans(2, IN_A, IN_B)), False)
    # fails (b): a finite value differs
    a, b = outputs(5, [0x3f800000, 0, 0], [0x3f800001, 0, 0])
    r &= check("finite value differs", d.caveat_conditions(a, b, [5], REG, RET, V, nans(5)), False)
    # fails (b): NaN vs non-NaN
    a, b = outputs(5, [IN_A, 0, 0], [0x3f800000, 0, 0])
    r &= check("NaN vs number", d.caveat_conditions(a, b, [5], REG, RET, V, nans(5, IN_A)), False)
    # holds under the user's bar (2026-11-28): NaN against NaN with any payload or sign; invented NaNs are the
    # mutation gate's job: default vs default (a sign difference on a created NaN)
    a, b = outputs(5, [0x7fc00000, 0, 0], [0xffc00000, 0, 0])
    r &= check("default/default sign", d.caveat_conditions(a, b, [5], REG, RET, V, nans(5, IN_A)), True)
    # holds (b): a NaN whose payload no input had; the mutation gate, not (b), catches wrong code
    a, b = outputs(5, [IN_A, 0, 0], [0x7fc0beef, 0, 0])
    r &= check("fabricated NaN payload", d.caveat_conditions(a, b, [5], REG, RET, V, nans(5, IN_A)), True)
    # holds (b): a sign-flipped input NaN
    a, b = outputs(5, [IN_A, 0, 0], [IN_A ^ 0x80000000, 0, 0])
    r &= check("sign-flipped input NaN", d.caveat_conditions(a, b, [5], REG, RET, V, nans(5, IN_A)), True)
    # fails (b): bytes around the object differ
    a, b = outputs(5, [IN_A, 0, 0], [IN_B, 0, 0], hashes_b=("hX", "h1"))
    r &= check("guard bytes differ", d.caveat_conditions(a, b, [5], REG, RET, V, nans(5, IN_A, IN_B)), False)
    # fails (b): a bit-view (union) leaf differs
    a = [("v - " + struct.pack("<I", 0x3f800000).hex() + " h0 h1")] * V + [""]
    b = list(a)
    a[5] = "v - " + struct.pack("<I", IN_A).hex() + " h0 h1"
    b[5] = "v - " + struct.pack("<I", IN_B).hex() + " h0 h1"
    r &= check("bit-view leaf", d.caveat_conditions(a, b, [5], RAW, RET, V, nans(5, IN_A, IN_B)), False)
    # (d): a real function with a known bit-view caller, and one without
    print("info bitview_consumers(NiBound::Update 0x00a7fdd0):", d.bitview_consumers(0x00a7fdd0)[:4])
    # the gates: the decomp proxy's stays off; the lifted oracle's is on (the user's decision, 2026-11-28)
    import liftoracle
    r &= check("decomp-proxy AUTO_CAVEAT off", [] if d.AUTO_CAVEAT is False else ["on"], True)
    r &= check("lifted AUTO_CAVEAT on", [] if liftoracle.AUTO_CAVEAT is True else ["off"], True)
    # (d) refined: a bit-view of the call's result counts; one elsewhere in the caller does not
    r &= check("result viewed as bits", [] if d.result_bitview("int k = *(int*)&r; r = F(a);", "F") is False else ["x"], False)
    r &= check("result viewed as bits (assigned)", [] if not d.result_bitview("float r = F(a); int k = *(int*)&r;", "F") else ["consumer"], False)
    r &= check("unrelated bit-view", [] if not d.result_bitview("int k = *(int*)&q; float r = F(a); g(r);", "F") else ["consumer"], True)
    print("all passed" if r else "FAILURES")
    sys.exit(0 if r else 1)


if __name__ == "__main__":
    main()
