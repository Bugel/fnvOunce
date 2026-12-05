#!/usr/bin/env python3
"""The auto-reproduce loop: for each target function, take a candidate LP64 body from a pluggable source, put it in
the function's place in the native port, build the vector program, and compare its output with the 32-bit oracle
(the decomp's own bodies compiled freestanding for i686: tests/oracle, `make build/oracle32.txt`). PASS only if every
vector line is identical. Results go to data/autoport.json and into data/ledger.json (field "autoport").

usage: python3 -I tools/autoport.py [--targets sample|0xADDR,...] [--sources rewriter,ai] [--keep]
  sources are tried in order until one passes:
    rewriter  tools/rewrite_lp64.py: mechanical transforms of the decomp body (no human input)
    ai        an OpenAI-compatible chat endpoint (e.g. the user's llama.cpp llama-server): the request carries the
              address, name, decomp definition, macros, target signature, decided headers and binding table; the
              reply's code block is the candidate. Off unless FNV_AI_ENABLE=1 (then FNV_AI_BASE_URL, FNV_AI_MODEL,
              FNV_AI_KEY; --ai-probe reads the model name from /v1/models). Off: escalates, no network
    manual    the hand-written port already in fnv-native (always available for the sample: the harness check)
Every target also gets two checks that are not candidates:
    baseline  the current port as it is: must pass (else the harness, not the candidate, is wrong)
    reach     the function's body replaced by a trap: if the output does not change, the oracle never runs this
              function and a PASS would prove nothing ("not exercised")

Deterministic and idempotent: candidates, builds and comparisons depend only on the inputs; scratch builds live in
build/autoport/ and are rebuilt from scratch per run; outputs are sorted and carry no timestamps.
"""
import argparse
import csv
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
TOP = os.path.dirname(ROOT)
sys.path.insert(0, HERE)

CXX = os.environ.get("CXX", "g++")
CXXFLAGS = ["-std=c++20", "-O2", "-w", "-ffp-contract=off", "-fno-strict-aliasing"]   # the Makefile's port flags
LIB_SRC = ["src/NiPoint3.cpp", "src/NiMatrix3.cpp", "src/NiTransform.cpp", "src/NiMath.cpp", "src/Memory.cpp",
           "src/NiBound.cpp", "src/fnv_ftz.cpp", "src/NiMathPortable.cpp"]
PORT_FILES = sorted([os.path.join("src", f) for f in os.listdir(os.path.join(ROOT, "src")) if f.endswith((".cpp", ".h"))]
                    + [os.path.join("include", "fnv", f) for f in os.listdir(os.path.join(ROOT, "include", "fnv"))])


# ---- where a function lives in the port ---------------------------------------------------------------------------
def code_of(line):
    return re.sub(r"//.*", "", line)


def span_from(lines, i):
    """[i, j): a definition starting at line i (skipping leading comments) until its braces balance."""
    while i < len(lines) and (lines[i].strip().startswith("//") or not lines[i].strip()):
        i += 1
    depth, seen = 0, False
    for j in range(i, len(lines)):
        c = code_of(lines[j])
        depth += c.count("{") - c.count("}")
        seen = seen or "{" in c
        if seen and depth <= 0:
            return i, j + 1
        if not seen and c.rstrip().endswith(";"):
            return None                                   # a declaration, not a definition
    return None


def port_slot(addr, name):
    """(file, i, j) of the port's definition of this function: by its address comment, else by name."""
    a = addr.lower()
    hits = []
    for rel in PORT_FILES:
        lines = open(os.path.join(ROOT, rel)).read().split("\n")
        start = 0                                         # the leading comment block lists provenance, not definitions
        while start < len(lines) and (not lines[start].strip() or lines[start].lstrip().startswith(("//", "#"))):
            start += 1
        for i, l in enumerate(lines):
            if i >= start and a in l.lower():
                s = span_from(lines, i) if "{" in code_of(l) or "(" in code_of(l) else span_from(lines, i + 1)
                if s:
                    hits.append((rel, s[0], s[1]))
    if hits:
        # an address can also be mentioned in another definition's comment: prefer the definition of that name
        meth = re.findall(r"(~?\w+|operator\S*?)\s*(?:\(|$)", name.split("(")[0].strip())
        meth = meth[-1] if meth else ""
        for h in hits:
            sig = code_of(slot_text(h).split("{")[0])
            if meth and re.search(r"\b" + re.escape(meth.split("operator")[-1] if meth.startswith("operator") else meth)
                                  .replace("\\", "") + r"\b" if not meth.startswith("operator") else re.escape(meth), sig):
                return h
        return hits[0]
    # by name: Class::Method( in a .cpp, or an inline Method( ... { inside the class in a header
    m = re.match(r"^(?:(\w+)::)?(~?\w+|operator\S+)", name.replace(" ", ""))
    if not m:
        return None
    cls, meth = m.group(1), m.group(2)
    pats = []
    if cls:
        pats.append(re.compile(r"\b" + re.escape(cls) + r"::" + re.escape(meth) + r"\s*\("))
    pats.append(re.compile(r"^\s*(?:[\w:<>&*\s]+\s)?" + re.escape(meth) + r"\s*\([^;]*\)\s*(?:const\s*)?(?:noexcept\s*)?\{"))
    hits = []
    for rel in PORT_FILES:
        lines = open(os.path.join(ROOT, rel)).read().split("\n")
        for i, l in enumerate(lines):
            if any(p.search(code_of(l)) for p in pats):
                s = span_from(lines, i)
                if s:
                    hits.append((rel, s[0], s[1]))
    return hits[0] if len(hits) == 1 else None


def slot_text(slot):
    rel, i, j = slot
    return "\n".join(open(os.path.join(ROOT, rel)).read().split("\n")[i:j])


# ---- build and compare --------------------------------------------------------------------------------------------
def oracle_ref():
    ref = os.path.join(ROOT, "build", "oracle32.txt")
    if not os.path.exists(ref):
        subprocess.run(["make", "-s", "build/oracle32.txt"], cwd=ROOT, check=True)
    return ref


def build_and_compare(slot, text, tag, ref):
    """Put `text` in place of the slot in a scratch copy of the port, build the vector program, compare."""
    d = os.path.join(ROOT, "build", "autoport", tag)
    if os.path.exists(d):
        shutil.rmtree(d)
    for sub in ("src", "include", "tests"):
        shutil.copytree(os.path.join(ROOT, sub), os.path.join(d, sub),
                        ignore=shutil.ignore_patterns("oracle", "lifted", "*.o"))
    if slot is not None:
        rel, i, j = slot
        p = os.path.join(d, rel)
        lines = open(p).read().split("\n")
        lines[i:j] = text.split("\n")
        open(p, "w").write("\n".join(lines))
    exe = os.path.join(d, "port_vectors")
    cmd = [CXX] + CXXFLAGS + ["-Iinclude", "-Itests", "tests/port_vectors.cpp"] + LIB_SRC + ["-o", exe]
    r = subprocess.run(cmd, cwd=d, capture_output=True, text=True)
    if r.returncode:
        err = [l for l in r.stderr.split("\n") if "error" in l][:3]
        return {"result": "compile_error", "detail": " | ".join(e.replace(d + "/", "") for e in err)[:600]}
    try:
        run = subprocess.run([exe], capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return {"result": "timeout", "detail": ""}
    out = run.stdout.split("\n")
    want = open(ref).read().split("\n")
    if run.returncode:
        return {"result": "crash", "detail": f"exit {run.returncode}", "lines_differ": None}
    diff = [k for k in range(max(len(out), len(want))) if (out[k] if k < len(out) else None) != (want[k] if k < len(want) else None)]
    if not diff:
        return {"result": "pass", "detail": ""}
    names = sorted({(want[k] if k < len(want) else out[k]).split(" ", 1)[0] for k in diff})
    return {"result": "diff", "detail": f"{len(diff)} lines differ in: " + ", ".join(names[:8]), "lines_differ": len(diff)}


def poison(slot_txt):
    """The definition with its body replaced by a trap (signature and initialiser list kept)."""
    import rewrite_lp64
    sig, _ = rewrite_lp64.split_def(slot_txt)
    return sig + " { __builtin_trap(); }"


# ---- candidate sources ----------------------------------------------------------------------------------------------
def source_rewriter(fn, ctx):
    import rewrite_lp64
    return rewrite_lp64.rewrite(fn, ctx)


# The model slot: a thin OpenAI-compatible chat client (stdlib only). Off unless FNV_AI_ENABLE=1, so the default is
# fully offline. Settings from the environment:
#   FNV_AI_ENABLE=1        turn the slot on
#   FNV_AI_BASE_URL        e.g. http://<host>:8080/v1 (llama.cpp llama-server's OpenAI API); default localhost
#   FNV_AI_MODEL           the served model name (or --ai-probe asks GET {base}/models once and takes the first)
#   FNV_AI_KEY             bearer token, if the server wants one
#   FNV_AI_TIMEOUT         seconds per request (default 600)
# Requests are deterministic (temperature 0, fixed seed); the reply's first ``` code block (or the whole reply) is
# the candidate definition.
AI_SYSTEM = ("You port functions of a C++ decompilation of a 32-bit x86 game to portable LP64 C++20. You are given "
             "the decomp definition, the macros it uses, the target signature in the native port, the port's decided "
             "headers and a table of decomp names already bound to port names. Reply with exactly one C++ code block: "
             "the complete definition with the target signature, in the port's names and types. Keep the arithmetic "
             "exactly as written (operand types, order, literals): results must match the original bit for bit.")


def ai_settings(probe=False):
    base = os.environ.get("FNV_AI_BASE_URL", "http://localhost:8080/v1").rstrip("/")
    model, key = os.environ.get("FNV_AI_MODEL"), os.environ.get("FNV_AI_KEY")
    if probe and not model:
        import urllib.request
        req = urllib.request.Request(base + "/models", headers={"Authorization": "Bearer " + key} if key else {})
        with urllib.request.urlopen(req, timeout=30) as r:
            data = json.load(r).get("data") or []
            model = data[0]["id"] if data else None
    return base, model, key


def source_ai(fn, ctx):
    if os.environ.get("FNV_AI_ENABLE") != "1":
        return None, ["ai slot off (FNV_AI_ENABLE unset): escalated"]
    import urllib.request
    import rewrite_lp64
    base, model, key = ai_settings(ctx.get("ai_probe", False))
    if not model:
        return None, ["ai slot on but no model (set FNV_AI_MODEL, or pass --ai-probe)"]
    req = rewrite_lp64.request(fn, ctx)
    body = {"model": model, "temperature": 0, "seed": 0,
            "messages": [{"role": "system", "content": AI_SYSTEM},
                         {"role": "user", "content": json.dumps(req, sort_keys=True, indent=1)}]}
    headers = {"Content-Type": "application/json"}
    if key:
        headers["Authorization"] = "Bearer " + key
    import time
    t0 = time.monotonic()
    try:
        r = urllib.request.urlopen(urllib.request.Request(base + "/chat/completions", json.dumps(body).encode(), headers),
                                   timeout=float(os.environ.get("FNV_AI_TIMEOUT", "600")))
        data = json.load(r)
        reply = data["choices"][0]["message"]["content"] or ""
    except Exception as e:                                 # unreachable server, bad reply: no candidate
        return None, [f"ai request failed: {type(e).__name__}: {str(e)[:160]}"]
    u = data.get("usage") or {}
    cost = "ai cost: %.1f s, prompt %s tok, completion %s tok" % (time.monotonic() - t0, u.get("prompt_tokens"),
                                                                  u.get("completion_tokens"))
    if os.environ.get("FNV_AI_DUMP"):                     # keep the raw replies for inspection
        os.makedirs(os.environ["FNV_AI_DUMP"], exist_ok=True)
        with open(os.path.join(os.environ["FNV_AI_DUMP"], fn["address"] + ".txt"), "w") as f:
            f.write(reply)
    reply = re.sub(r"<think>.*?</think>", "", reply, flags=re.S)   # inline reasoning, if the server leaves it in
    m = re.search(r"```(?:\w+)?\n(.*?)```", reply, re.S)
    return (m.group(1) if m else reply).strip(), [f"ai {model} @ {base}", cost]


def source_manual(fn, ctx):
    return (slot_text(ctx["slot"]) if ctx["slot"] else None), ["hand-written port"]


SOURCES = {"rewriter": source_rewriter, "ai": source_ai, "manual": source_manual}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--targets", default="sample")
    ap.add_argument("--sources", default="rewriter,ai")
    ap.add_argument("--json", default=os.path.join(ROOT, "data", "autoport.json"))
    ap.add_argument("--ledger", default=os.path.join(ROOT, "data", "ledger.json"))
    ap.add_argument("--decomp", default=os.path.join(TOP, "fnv_decomp"))
    ap.add_argument("--ai-probe", action="store_true", help="ask the ai server's /v1/models for the model name")
    a = ap.parse_args()

    rows = list(csv.DictReader(open(os.path.join(ROOT, "docs", "effort_input.csv"))))
    if a.targets != "sample":
        want = {int(x, 16) for x in a.targets.split(",")}
        rows = [r for r in rows if int(r["address"], 16) in want]
    ref = oracle_ref()
    base = build_and_compare(None, "", "baseline", ref)
    if base["result"] != "pass":
        sys.exit("baseline port does not pass the oracle: " + json.dumps(base))
    import rewrite_lp64
    env = rewrite_lp64.Context(a.decomp, ROOT)
    results = {}
    for r in rows:
        addr = "0x%08x" % int(r["address"], 16)
        fn = {"address": addr, "name": r["port"], "decomp_file": r["decomp_file"], "hand_label": r["automation"].strip()}
        slot = port_slot(addr, r["port"])
        ctx = {"slot": slot, "env": env, "ai_probe": a.ai_probe}
        res = {"name": r["port"], "hand_label": fn["hand_label"], "slot": None, "reach": None, "attempts": [],
               "verdict": None}
        if not slot:
            res["verdict"] = "no_port_slot"
            results[addr] = res
            continue
        res["slot"] = "%s:%d-%d" % (slot[0], slot[1] + 1, slot[2])
        reach = build_and_compare(slot, poison(slot_text(slot)), addr + "_reach", ref)
        res["reach"] = "exercised" if reach["result"] != "pass" else "not_exercised"
        for s in a.sources.split(","):
            text, notes = SOURCES[s](fn, ctx)
            att = {"source": s, "notes": notes}
            if text is None:
                att["result"] = "no_candidate"
            else:
                att["sha1"] = hashlib.sha1(text.encode()).hexdigest()[:12]
                att.update(build_and_compare(slot, text, addr + "_" + s, ref))
            res["attempts"].append(att)
            if att.get("result") == "pass":
                break
        passed = next((x["source"] for x in res["attempts"] if x.get("result") == "pass"), None)
        if res["reach"] == "not_exercised":
            res["verdict"] = "not_exercised" + (f" (compiles, {passed})" if passed else "")
        elif passed:
            res["verdict"] = "pass:" + passed
        else:
            res["verdict"] = "escalate"
        results[addr] = res
        print(f"{addr} {r['port'][:40]:40} {res['verdict']:28} " +
              " | ".join(f"{x['source']}={x.get('result')}" for x in res["attempts"]), flush=True)
    out = {"inputs": {"oracle": hashlib.sha1(open(ref, "rb").read()).hexdigest()[:16], "sources": a.sources},
           "functions": results}
    os.makedirs(os.path.dirname(a.json), exist_ok=True)
    with open(a.json, "w") as f:
        json.dump(out, f, indent=1, sort_keys=True)
        f.write("\n")
    if os.path.isfile(a.ledger) and os.path.getsize(a.ledger) > 0:
        led = json.load(open(a.ledger))
        for addr, res in results.items():
            if addr in led["functions"]:
                led["functions"][addr]["autoport"] = res["verdict"]
        with open(a.ledger, "w") as f:
            json.dump(led, f, indent=0, sort_keys=True)
            f.write("\n")
    shutil.rmtree(os.path.join(ROOT, "build", "autoport"), ignore_errors=True)


if __name__ == "__main__":
    main()
