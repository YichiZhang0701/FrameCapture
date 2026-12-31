"""Compare request-to-first-frame latency with no capture resources kept alive.

Uses the isolated Check build and a separate numbered, synthetic source. The
WASAPI timing probe writes generated tones, never the captured sound. Both the
optional reference and the candidate must support the same --series protocol.
"""
import argparse
import json
import re
import statistics
import subprocess
import tempfile
import time
from pathlib import Path

import psutil

from bench_capture import ROOT, TEST
from verify import inspect


def launch(exe, cwd, *args):
    return subprocess.Popen([str(exe), *args], cwd=cwd, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, encoding="utf-8",
                            creationflags=subprocess.CREATE_NO_WINDOW)


def close(child):
    if child.poll() is None:
        child.terminate()
    child.wait(timeout=8)


def idle_sample(pid):
    p = psutil.Process(pid)
    begin = p.cpu_times()
    t = time.monotonic()
    # Leave time for the driver and OS to release temporary allocations.
    time.sleep(6.5)
    end = p.cpu_times()
    mem = p.memory_info()
    return dict(seconds=round(time.monotonic()-t, 3),
                cpu_seconds=round(end.user+end.system-begin.user-begin.system, 5),
                threads=p.num_threads(), handles=p.num_handles(),
                private_mib=round(mem.private/1048576, 2), working_mib=round(mem.rss/1048576, 2))


def series(exe, tmp, flags, idle):
    args = ["1", "--external", "--series", *flags]
    if idle:
        args.append("--idle-after")
    p = launch(exe, tmp, *args)
    sample = None
    try:
        lines = []
        for line in p.stdout:
            if line.strip() == "IDLE":
                sample = idle_sample(p.pid)
            lines.append(line)
        log = "".join(lines)
        if p.wait(timeout=10) or (idle and not sample):
            raise RuntimeError(log or f"{exe.name} exited with {p.returncode}")
    finally:
        close(p)
    rows = []
    stats = [line for line in lines if line.startswith("source=")]
    files = [line.strip()[5:] for line in lines if line.startswith("file=")]
    if len(stats) != 4 or len(files) != 4:
        raise RuntimeError(log)
    for line, file in zip(stats, files):
        fields = {key: int(value) for key, value in re.findall(r"(\w+)=(\d+)", line)}
        path = tmp/file
        if path.parent != tmp or path.suffix != ".mp4":
            raise RuntimeError("Unexpected test path")
        video = inspect(path)
        if (fields["encoded"] != video["frames"] or video["frames"] < 60
                or video["max_video_error_ms"] > .2 or len(set(video["first"])) < 5
                or ("--mute" not in flags and (not video.get("tone_s")
                    or abs(video["audio_offset_ms"]) > 50 or abs(video["tone_s"][0]) > .05))):
            raise RuntimeError(str(video))
        rows.append(dict(start_ms=fields["startup"], frames=video["frames"], first_ids=video["first"],
                         duplicates=video["repeats"], late=fields["late"], audio_gaps=fields["audioGaps"],
                         pts_error_ms=video["max_video_error_ms"], audio_offset_ms=video.get("audio_offset_ms")))
        path.unlink()
    return rows, sample


def summarize(batches):
    def stats(values):
        return dict(n=len(values), median=statistics.median(values), mean=round(statistics.mean(values), 2),
                    min=min(values), max=max(values))
    rows = [r for batch in batches for r in batch["takes"]]
    return dict(first_ms=stats([b["takes"][0]["start_ms"] for b in batches]),
                later_ms=stats([r["start_ms"] for b in batches for r in b["takes"][1:]]),
                frames=sum(r["frames"] for r in rows), duplicates=sum(r["duplicates"] for r in rows),
                late=sum(r["late"] for r in rows), gaps=sum(r["audio_gaps"] for r in rows),
                first_six_distinct=sum(len(set(r["first_ids"])) == 6 for r in rows),
                max_pts_error_ms=max(r["pts_error_ms"] for r in rows))


def run(opts):
    tests = [TEST]
    if opts.reference:
        ref = ROOT/Path(opts.reference).name
        if ref == TEST or ref.suffix != ".exe" or not ref.is_file():
            raise ValueError("Choose a second Check build in the checks folder")
        tests.insert(0, ref)
    flags = ["--mute" if opts.mute else "--probe-output"]
    if opts.region:
        flags.append("--region")
    result = {exe.name: [] for exe in tests}
    with tempfile.TemporaryDirectory(prefix="startup-", dir=ROOT) as folder:
        tmp = Path(folder)
        source = launch(TEST, tmp, "540", "--serve", "--detail")
        try:
            time.sleep(1.2)
            for i in range(opts.rounds):
                for exe in (tests if i % 2 == 0 else tests[::-1]):
                    if source.poll() is not None:
                        raise RuntimeError("Synthetic source ended early")
                    rows, idle = series(exe, tmp, flags, i >= opts.rounds-opts.idle_rounds)
                    result[exe.name].append(dict(takes=rows, idle=idle))
                    print(i+1, exe.name, [r["start_ms"] for r in rows], idle or "", flush=True)
        finally:
            close(source)
    output = dict(flags=flags, fixture="numbered 2560x1440 scrolling animation", batches=result,
                  summary={k: summarize(batches) for k, batches in result.items()})
    report = ROOT/(Path(opts.report).stem + ".json")
    report.write_text(json.dumps(output, indent=2), encoding="utf-8")
    print(output["summary"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--reference", help="previous Check executable in the same folder")
    parser.add_argument("--rounds", type=int, default=3, choices=range(1, 11))
    parser.add_argument("--idle-rounds", type=int, default=1, choices=range(0, 5))
    parser.add_argument("--region", action="store_true")
    parser.add_argument("--mute", action="store_true")
    parser.add_argument("--report", default="startup")
    run(parser.parse_args())
