#!/bin/bash
# Continuous grinder (tools/grind.py) over every ready, unported function, in chunks that each take the shared CPU
# lock (../run/bench/heavy.sh) so other sessions get turns. Results merge into data/grind/results.json; the ledger
# is re-annotated after each pass. Functions that had no slot because a type or class was not decided are retried
# when include/fnv changes (the porting session's layout decisions). Stop: touch build/grind_loop.stop
# usage: tools/grind_loop.sh [chunk size, default 40]
cd "$(dirname "$0")/.." || exit 1
CHUNK=${1:-40}
WORK=build/grind_loop; mkdir -p $WORK data/grind
# qwen/AI fallback disabled 2026-12-01 (user: "stop using qwen" — it was net-negative, 0 verified; the rewriter does the real passes)
export FNV_AI_ENABLE=0
stamp() { find include/fnv -name '*.h' -printf '%T@ %p\n' | sort | sha1sum | cut -c1-12; }
last=""
while [ ! -e build/grind_loop.stop ]; do
    cur=$(stamp)
    python3 -I - "$cur" "$last" > $WORK/targets.txt <<'PY'
import json, os, sys
cur, last = sys.argv[1], sys.argv[2]
F = json.load(open("data/ledger.json"))["functions"]
p = "data/grind/results.json"
res = json.load(open(p)) if os.path.isfile(p) else {}
decided_changed = cur != last
out = []
for a, r in sorted(F.items()):
    if r["state"] != "unported" or not r["ready"]:
        continue
    prev = res.get(a)
    if prev is None:
        out.append(a)
    elif decided_changed and last and prev["verdict"] == "no_slot" and any(
            k in " ".join(prev.get("reasons", [])) for k in ("not in the port", "not decided")):
        out.append(a)
print("\n".join(out))
PY
    n=$(grep -c . $WORK/targets.txt)
    echo "[grind_loop] $(date +%H:%M) pass: $n targets (headers $cur)"
    if [ "$n" -gt 0 ]; then
        split -l $CHUNK -d -a 4 $WORK/targets.txt $WORK/chunk_
        for c in $WORK/chunk_*; do
            [ -e build/grind_loop.stop ] && break
            t=$(paste -sd, $c)
            # the CPU lock is taken per step inside grind.py (--self-lock), so model waits do not hold it
            nice -n 10 python3 -I tools/grind.py --targets "$t" --sources rewriter --self-lock \
                --json $c.json > $c.log 2>&1
            python3 -I - $c.json <<'PY'
import json, os, sys
p = "data/grind/results.json"
res = json.load(open(p)) if os.path.isfile(p) else {}
if os.path.isfile(sys.argv[1]):
    res.update(json.load(open(sys.argv[1])))
    json.dump(res, open(p + ".tmp", "w"), indent=1, sort_keys=True)
    os.replace(p + ".tmp", p)
from collections import Counter
print("[grind_loop]", dict(Counter(r["verdict"] for r in res.values())), flush=True)
PY
            rm -f $c $c.json
        done
        ../run/bench/heavy.sh annotate nice -n 10 python3 -I tools/ledger_annotate.py
    fi
    last=$cur
    # wait for a layout decision (include/fnv changes) or 30 minutes
    for i in $(seq 180); do [ -e build/grind_loop.stop ] && break; [ "$(stamp)" != "$cur" ] && break; sleep 10; done
done
echo "[grind_loop] stopped"
