#!/usr/bin/python3
"""Mirror an autoport run's log into a REDash job (~/re-dashboard/jobs/<id>/) so its progress shows on the dashboard.

usage: python3 -I tools/redash_progress.py <autoport.log> <total functions> [title]

Writes only meta.json (state/stage/progress, read by the dashboard's job list) and ghidra.log (the job page's log
button shows it) in its own job folder; the dashboard's code and other jobs are untouched. Polls every 5 s and
stops when the log shows the run ended (heavy.sh's "[heavy] ... end" line).
"""
import json, os, pathlib, re, secrets, sys, time

JOBS = pathlib.Path.home() / "re-dashboard" / "jobs"


def write(path, obj):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(obj))
    os.replace(tmp, path)


def main():
    log, total = pathlib.Path(sys.argv[1]), int(sys.argv[2])
    title = sys.argv[3] if len(sys.argv) > 3 else "fnv autoport"
    now = time.time()
    jid = "%d-%s" % (now, secrets.token_hex(3))
    d = JOBS / jid
    d.mkdir(parents=True)
    meta = {"id": jid, "filename": title, "size": 0, "sha256": "", "created": now, "started": now,
            "options": {"backend": "local"}, "state": "annotating", "stage": "starting", "progress": 0.0,
            "error": None, "note": None, "updated": now}
    write(d / "meta.json", meta)
    print("job", jid, flush=True)
    while True:
        txt = log.read_text(errors="replace") if log.exists() else ""
        rows = [l for l in txt.splitlines() if re.match(r"^0x[0-9a-f]{8} ", l)]
        verdicts = [l.split()[1:] for l in rows]
        npass = sum(1 for l in rows if " pass:" in l)
        nai = sum(1 for l in rows if " pass:ai" in l)
        ended = re.search(r"^\[heavy\] \S+ end .* exit (\d+)", txt, re.M)
        last = rows[-1].split()[0] + " " + rows[-1].split(None, 2)[1][:30] if rows else ""
        meta.update(updated=time.time(), elapsed=time.time() - now, progress=min(1.0, len(rows) / total),
                    stage="%d/%d functions · %d pass (%d by Qwen)%s" % (len(rows), total, npass, nai,
                                                                       " · last: " + last if last else ""),
                    note="each function: rewriter first, then Qwen; a candidate counts only if it matches the "
                         "i686 oracle bit for bit")
        if ended:
            meta["state"] = "done" if ended.group(1) == "0" else "failed"
            if ended.group(1) != "0":
                meta["error"] = txt[-600:]
        (d / "ghidra.log").write_text(txt)
        write(d / "meta.json", meta)
        if ended:
            return
        time.sleep(5)


if __name__ == "__main__":
    main()
