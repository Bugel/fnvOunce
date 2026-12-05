#!/usr/bin/env python3
"""Annotate data/ledger.json (written by tools/worklist.py, which knows nothing of these) with:
- autoport:   the auto-reproduce loop's verdict per sample function (data/autoport.json: rewriter run;
              data/autoport_ai.json: the Qwen run over the rewriter's escalations);
- liftoracle: the verdict against the recomp's lifted code (data/liftoracle.json, tools/liftoracle.py): the
              deployment target, the ground truth;
- difforacle: the decomp-rebuild oracle's verdict (a proxy since 2026-11-28; kept for comparison) (data/difforacle.json), e.g. pass, excluded,
              manual_nan, or pass_nan_caveat (a user-accepted exception from data/difforacle_caveats.json, with
              its caveat text in difforacle_caveat);
- grind:      the auto-port grinder's verdict on unported functions (data/grind/results.json; passing candidates are
              data/grind/<address>.cpp), e.g. pass:rewriter, no_slot, fail;
- oracle_proxy_risk: where the clang/SSE rebuild of the decomp may differ from the MSVC/x87 exe (double
              intermediates, NaN-sign-sensitive operations, generator-found artifacts): ground-truth against the
              lifted exe code later; a marker, not a block;
- hkvector4:  for functions whose body names hkVector4: stub or arithmetic (a body heuristic that errs toward
              arithmetic), and, for arithmetic, `blocked` until the generated oracle grades FTZ dual mode
              (loop/STATE.md, FP POLICY).
Deterministic; run after tools/worklist.py.  usage: python3 -I tools/ledger_annotate.py
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import difforacle  # noqa: E402

ARITH = re.compile(r"(?<![-+*/=!<>&|])[-+*/](?![-+*/=>])|_mm_|\b(?:set|add|sub|mul|dot|cross|normalize|length|lerp|"
                   r"setAdd|setSub|setMul|setCross|setNeg|setAbs|setMin|setMax|setInterpolate|horizontalAdd|"
                   r"dot3|dot4|setRotatedDir|setTransformedPos)\w*\s*\(", re.I)
BLOCKED = "hkVector4 arithmetic: needs the generated oracle's FTZ dual mode (loop/STATE.md, FP POLICY)"


def load(name):
    p = os.path.join(ROOT, "data", name)
    return json.load(open(p)) if os.path.isfile(p) and os.path.getsize(p) else {}


def main():
    path = os.path.join(ROOT, "data", "ledger.json")
    L = json.load(open(path))
    F = L["functions"]
    for a, r in (load("autoport.json").get("functions") or {}).items():
        if a in F:
            F[a]["autoport"] = r["verdict"]
    for a, r in (load("autoport_ai.json").get("functions") or {}).items():
        if a in F and r["verdict"].startswith("pass:ai"):
            F[a]["autoport"] = r["verdict"]
    for a, r in load("difforacle.json").items():
        if a in F:
            F[a]["difforacle"] = r["verdict"] + (":" + r["diff_kind"] if r.get("diff_kind") else "")
    for a, r in load("liftoracle.json").items():
        if a in F:                                         # the ground truth: the recomp's lifted code
            F[a]["liftoracle"] = r["verdict"] + (":" + r["diff_kind"] if r.get("diff_kind") else "")
    for a, c in (load("difforacle_caveats.json").get("lifted") or {}).items():
        if a in F:                                         # caveats granted against the lifted code
            F[a]["liftoracle_caveat"] = c["caveat"]
    for a, c in load("difforacle_caveats.json").items():
        if a.startswith("0x") and a in F:              # user-accepted exceptions: distinct from pass, reversible
            F[a]["difforacle"] = "pass_nan_caveat"
            F[a]["difforacle_caveat"] = c["caveat"]
    grind = load(os.path.join("grind", "results.json"))
    for a, r in grind.items():
        if a in F:
            F[a]["grind"] = r["verdict"]
    # guest-layout ports (tools/guestoracle.py against the lifted code; codegen in src/grind/guest/, hand ports in
    # src/guest/hand_*.cpp): verified = bit-exact on the shared arena and the mutation gate killed >= 1, no survivor
    guest = load(os.path.join("guest", "results.json"))
    ver_guest, ver_guest_hand, cav_guest = [], [], []
    for a, r in guest.items():
        if a not in F:
            continue
        g = r.get("gate") or {}
        ok = r.get("verdict") == "pass" and g.get("killed") and not g.get("survivors")
        F[a]["guest"] = (r.get("verdict") or "") + (":hand" if r.get("origin") == "hand" else ":codegen") + \
            ("" if ok or r.get("verdict") != "pass" else ":gate_open")
        if ok:
            (ver_guest_hand if r.get("origin") == "hand" else ver_guest).append(a)
        if r.get("verdict") == "pass_nan_caveat" and r.get("caveat") and g.get("killed") and not g.get("survivors") \
                and not g.get("admitted"):
            cav_guest.append(a)                            # granted under guards (a)-(d), recorded with the result
    idx = difforacle.fnv_index()
    # oracle_proxy_risk: where the standalone/generated oracle (decomp rebuilt by clang, SSE) may not be the exe
    # (MSVC, x87): double-precision intermediates (x87 precision control decides their rounding in the exe),
    # NaN-sign-sensitive operations, and the oracle-model artifacts the generator found. Ground truth for these is
    # the lifted exe code, not the clang rebuild. A marker, not a block.
    PROXY_DOUBLE = re.compile(r"\bdouble\b|(?<![\w.])\d+\.\d*(?:[eE][-+]?\d+)?(?![fF\w])|\b(?:sqrt|fabs|sin|cos|atan2?|acos|asin|pow|exp|log)\s*\(")
    PROXY_NANSIGN = re.compile(r"\bfabsf?\s*\(|(?:[=(,?:]|return)\s*-\s*[A-Za-z_(]|\?[^;:]*[-+][^;:]*:")
    ARTIFACT = {"0x00a58b00": "oracle-model artifact: clang rewrites ratio - root as ratio + select(-root) (xorps sign "
                              "mask at QLAlgorithm+0x203), flipping a NaN sign the MSVC/x87 exe (plain fsub) never "
                              "flips; the port's plain subtract likely matches the exe better than the oracle does",
                "0x00a59980": "oracle-model artifact through QLAlgorithm (see 0x00a58b00): NaN-sign differences the "
                              "MSVC/x87 exe does not have; the port may match the exe better than the oracle does"}
    for a, r in F.items():
        addr = int(a, 16)
        why = []
        if a in ARTIFACT:
            why.append(ARTIFACT[a])
        if addr in idx:
            text = difforacle.callee_text(addr) or ""
            body = re.sub(r"//.*", "", text.partition("{")[2])
            if re.search(r"\bfloat\b|\d\.\d*f\b", text) and PROXY_DOUBLE.search(body):
                why.append("double-precision intermediates in float code (x87 precision control in the exe)")
            if PROXY_NANSIGN.search(body) and re.search(r"\bfloat\b|\bdouble\b", text):
                why.append("NaN-sign-sensitive operations (abs, negation, sign-selected add/sub)")
        if why:
            r["oracle_proxy_risk"] = why
        elif "oracle_proxy_risk" in r:
            del r["oracle_proxy_risk"]
    # hkVector4: every function whose body names the type (the gate itself is decided by include/fnv/hkVector4.h)
    idx = difforacle.fnv_index()
    for a, r in F.items():
        addr = int(a, 16)
        if addr not in idx:
            continue
        text = difforacle.callee_text(addr) or ""
        if "hkVector4" not in text:
            continue
        body = re.sub(r"->", " ", re.sub(r"//.*", "", text.partition("{")[2]))
        cls = "arithmetic" if ARITH.search(body) else "stub"
        r["hkvector4"] = cls
        if cls == "arithmetic":
            r["blocked"] = BLOCKED
    # progress under the ground truth: verified = passes the lifted oracle (and, for unported code, its mutation gate),
    # in the port tree as it is (candidates waiting in data/grind/ count as verified auto-ports, not yet placed)
    ver_port = sorted(a for a, r in F.items() if r.get("liftoracle", "").split(":")[0] == "pass")
    ver_grind = sorted(a for a, r in grind.items() if r.get("reference") == "lifted" and r["verdict"].startswith("pass:"))
    cav_port = sorted(a for a, r in F.items() if r.get("liftoracle", "").split(":")[0] == "pass_nan_caveat")
    cav_grind = sorted(a for a, r in grind.items() if r.get("reference") == "lifted"
                       and r["verdict"].startswith("pass_nan_caveat"))
    held = sorted(a for a, r in F.items() if r.get("liftoracle", "").startswith("manual_nan"))
    failing = sorted(a for a, r in F.items() if r.get("liftoracle", "").split(":")[0] == "fail")
    verified = sorted(set(ver_port) | set(ver_grind) | set(ver_guest) | set(ver_guest_hand))
    caveat = sorted(set(cav_port) | set(cav_grind) | set(cav_guest))
    prog = {"total": len(F), "verified_lifted": len(verified), "pct": round(100.0 * len(verified) / len(F), 4),
            "verified_pass_nan_caveat": len(caveat), "caveat_port": cav_port, "caveat_autoport": cav_grind,
            "verified_including_caveat": len(set(verified) | set(caveat)),
            "pct_including_caveat": round(100.0 * len(set(verified) | set(caveat)) / len(F), 4),
            "verified_port": ver_port, "verified_autoport_unplaced": ver_grind, "held_manual_nan": held,
            "verified_guest_codegen": sorted(ver_guest), "verified_guest_hand": sorted(ver_guest_hand),
            "caveat_guest": sorted(cav_guest),
            "ported_but_failing_lifted": failing,
            "note": "verified = bit-exact against the recomp's lifted code (tools/liftoracle.py) on 2048 seeded vectors; "
                    "auto-ports and guest-layout ports (tools/guestoracle.py: one guest arena, every region/pool byte compared) also pass "
                    "the mutation gate. The decomp-rebuild oracle (difforacle) is a proxy and "
                    "does not count."}
    json.dump(prog, open(os.path.join(ROOT, "data", "progress.json"), "w"), indent=1)
    with open(path, "w") as f:
        json.dump(L, f, indent=0, sort_keys=True)
        f.write("\n")


if __name__ == "__main__":
    main()
