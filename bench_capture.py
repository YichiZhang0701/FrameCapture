"""Full native capture benchmark using two processes and a synthetic D3D11 window.

Run build.ps1 -Target Check first. Output defaults to out/checks.
Neither the desktop nor the microphone is used. The default output endpoint is
opened for WASAPI timing and its samples are replaced by diagnostic pulses.
"""
from pathlib import Path
import argparse
import ctypes as ct
import json
import os
import psutil
import statistics
import subprocess
import time
from build_paths import OUTPUT
from verify import inspect

ROOT = OUTPUT / "checks"
TEST = ROOT / "check.exe"


class Gpu:
    """Sample the entire card, including render work outside the two processes."""
    def __init__(self):
        self.api = ct.WinDLL(str(Path(os.environ["SystemRoot"]) / "System32" / "nvml.dll"))
        self.device = ct.c_void_p()
        if self.api.nvmlInit_v2() or self.api.nvmlDeviceGetHandleByIndex_v2(0, ct.byref(self.device)):
            raise RuntimeError("NVML failed to initialize.")

    def read(self):
        usage, period = ct.c_uint(), ct.c_uint()
        gpu_and_memory = (ct.c_uint * 2)()
        if self.api.nvmlDeviceGetEncoderUtilization(self.device, ct.byref(usage), ct.byref(period)):
            raise RuntimeError("NVML cannot read the NVENC usage")
        self.api.nvmlDeviceGetUtilizationRates(self.device, ct.byref(gpu_and_memory))
        return {"encoder_percent": usage.value, "whole_card_3d_percent": gpu_and_memory[0]}

    def close(self):
        self.api.nvmlShutdown()


def spawn(*args):
    return subprocess.Popen([str(TEST), *args], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, creationflags=subprocess.CREATE_NO_WINDOW)


def summarize(rows):
    def stats(values):
        return {"avg": round(statistics.mean(values), 3), "max": round(max(values), 3)}
    return {key: stats([x[key] for x in rows]) for key in rows[0]}


def run(opts):
    duration = max(5, min(580, opts.seconds))
    output = {"seconds": duration, "source": "pattern" if opts.bars else "scrolling", "half_refresh": opts.half,
              "region": opts.region, "audio": not opts.mute, "logical_cpu": psutil.cpu_count()}
    gpu = Gpu()
    source_flags = ([] if opts.bars else ["--detail"]) + (["--half"] if opts.half else [])
    source = spawn(str(duration+8), "--serve", *source_flags)
    child = None
    try:
        time.sleep(1.5)
        baseline = []
        for _ in range(8):
            if source.poll() is not None:
                raise RuntimeError(source.stdout.read())
            baseline.append(gpu.read())
            time.sleep(.25)
        output["source_only"] = summarize(baseline)
        args = ["--mute" if opts.mute else "--probe-output"]
        if opts.region:
            args.append("--region")
        child = spawn(str(duration), "--external", *args)
        process = psutil.Process(child.pid)
        samples = []
        begin = time.perf_counter()
        process.cpu_percent()
        while child.poll() is None:
            time.sleep(.4)
            if time.perf_counter() - begin > duration + 15:
                raise TimeoutError("The recorder did not shut down.")
            try:
                mem = process.memory_info()
                cpu = process.cpu_percent() / psutil.cpu_count()
            except psutil.NoSuchProcess:
                break
            if 1.5 < time.perf_counter()-begin < duration-.6:
                samples.append({"cpu_percent": cpu, "working_set_MiB":mem.rss/2**20,
                                "private_commit_MiB":mem.private/2**20, **gpu.read()})
        capture = child.communicate(timeout=10)[0]
        print(capture,flush=True)
        if child.returncode or not samples:
            raise RuntimeError("Synthetic capture failed")
        video = ROOT / capture.split("file=")[1].strip()
        output["recorder"] = next(line for line in capture.splitlines() if line.startswith("source="))
        output["capture"] = summarize(samples)
        print(output["capture"],flush=True)
        output["source_report"] = source.communicate(timeout=12)[0].strip()
        output["video"] = video.name
        output["decoded"] = inspect(video)
        report = ROOT / (opts.report + ".json")
        report.write_text(json.dumps(output, ensure_ascii=False, indent=2), encoding="utf-8")
        print(json.dumps(output, ensure_ascii=False),flush=True)
        result = output["decoded"]
        if (result["max_video_error_ms"] > .2 or result["distinct_per_s"] < 59
            or result["frames"] < duration*60 or (not opts.mute and not result["tone_s"])):
            raise RuntimeError("Inspect the report for missing or late frames.")
    finally:
        for p in (source,child):
            if p and p.poll() is None:
                p.terminate()
                p.wait(timeout=10)
        gpu.close()


if __name__ == "__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--seconds", type=int, default=60)
    parser.add_argument("--report", default="performance")
    for name in ("region","half","bars","mute"):
        parser.add_argument("--"+name, action="store_true")
    run(parser.parse_args())
