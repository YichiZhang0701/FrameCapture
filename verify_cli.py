"""End-to-end CLI tests. Run after build.ps1 -Target All -Stage.

Only copies of the QA executables are launched. The QA capture path refuses
any source other than check.exe next to the QA binary and uses synthetic sound.
"""
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

import av
import psutil

from build_paths import OUTPUT


def verify(folder):
    checks = OUTPUT / "checks"
    recorder = Path(shutil.copy(checks / "FrameCaptureQA.exe", folder))
    pattern = Path(shutil.copy(checks / "check.exe", folder))
    library = folder / "qa" / "library.txt"

    def call(*args, code=0):
        result = subprocess.run([recorder, *map(str, args)], cwd=folder, capture_output=True, timeout=25)
        assert result.returncode == code, (args, result.returncode, result.stdout, result.stderr)
        data = json.loads(result.stdout)
        if isinstance(data, dict):
            assert data["success"] == (code == 0), data
        return data

    def media(data, frames=None, audio=False):
        path = Path(data["file"])
        assert path.is_file() and path.is_absolute() and data["state"] == "saved", data
        with av.open(str(path)) as container:
            stream = container.streams.video[0]
            assert data["fps"] == 60 and bool(container.streams.audio) == audio
            assert (stream.width, stream.height) == (data["width"], data["height"])
            decoded = sum(1 for _ in container.decode(video=0))
            assert decoded == data["frames"] and (frames is None or frames == decoded), (decoded, data)
        return path

    def header():
        return library.read_text(encoding="utf-16").splitlines()[1]

    if call("status")["running"]:
        raise RuntimeError("Close the existing QA recorder before starting this isolated test.")
    for args in (["stop"], ["record"], ["record", "--duration", "301"], ["start", "--mic", "yes"],
                 ["start", "--region", "0", "0", "147", "100"], ["start", "--name", "../bad"],
                 ["start", "--name", "NUL"], ["start", "--audio", "off", "--audio", "on"],
                 ["trim", "x.mp4", "--from", "1", "--to-frame", "60"]):
        assert call(*args, code=2)["error"] == "INVALID_ARGUMENT"
    assert call("status")["running"] is False
    displays = call("displays")
    primary = next(d for d in displays if d["primary"])
    assert call("start", "--monitor", 99999, code=2)["error"] == "INVALID_TARGET"
    assert call("start", "--region", primary["width"], 0, 200, 100, code=2)["error"] == "INVALID_TARGET"
    assert call("status")["state"] == "idle"
    assert call("trim", "missing.mp4", "--from", 0, code=1)["error"] == "TRIM_FAILED"
    print("PASS: JSON, exit codes, cold launch, input validation and missing file.")

    # The test pattern is a non-activating window at the bottom of the Z order.
    sub = subprocess.Popen([pattern, "60", "--serve"], cwd=folder,
                           creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        time.sleep(0.8)
        assert sub.poll() is None
        opts = ["--monitor", primary["id"], "--region", 60, 80, 640, 360, "--name", "测试 One",
                "--audio", "off", "--mic", "off", "--cursor", "off", "--clicks", "off",
                "--output", "clips 目录"]
        first = call("record", "--duration", "2.25", *opts)
        video = media(first, 135)
        assert video == folder / "clips 目录" / "测试 One.mp4", first
        assert (first["width"], first["height"]) == (640, 360)
        assert first["limit_reached"] and 0 <= first["repeated_frames"] < 135
        settings = header()
        print("PASS: timed capture, physical region, Unicode, exact frame count and silent output.")

        task = call("start", "--max-duration", 8, *opts)
        assert task["state"] == "recording" and task["source"] == "cli"
        token = task["id"]
        assert call("status")["id"] == token
        assert call("start", code=3)["error"] == "ALREADY_RECORDING"
        assert call("stop", "--id", "wrong", code=3)["error"] == "UNKNOWN_ID"
        assert call("stop", "--id", first["id"]) == first
        assert call("status")["id"] == token
        stopped = call("stop", "--id", token)
        assert not stopped["limit_reached"]
        assert media(stopped).name == "测试 One_02.mp4"
        assert call("stop", "--id", token) == stopped
        assert call("status")["state"] == "idle"
        print("PASS: first-frame acknowledgement, mutual exclusion, stale ID, repeated stop and unique file.")

        job = call("start", "--max-duration", "0.75")
        time.sleep(1.2)
        auto = call("stop", "--id", job["id"])
        assert auto["limit_reached"]
        original = media(auto, 45, audio=True)
        assert original.parent == folder / "qa" / "Videos" and auto["width"] == 2560
        assert header() == settings
        print("PASS: default settings restored, automatic limit after client exit and synthetic audio.")

        # Lose the waiting process mid-record. The host owns the frame limit,
        # and writing to the closed pipe must not block later commands.
        with subprocess.Popen([recorder, "record", "--duration", "1.5", "--name", "lost-client",
                               "--region", "0", "0", "320", "240", "--audio", "off", "--mic", "off"],
                              stdout=subprocess.PIPE, cwd=folder) as waiting:
            deadline = time.monotonic() + 6
            while time.monotonic() < deadline:
                status = call("status")
                if status["state"] == "recording":
                    break
                time.sleep(0.04)
            assert status["state"] == "recording" and waiting.poll() is None
            waiting.terminate()
            waiting.wait(timeout=3)
        while time.monotonic() < deadline and call("status")["state"] != "idle":
            time.sleep(0.1)
        assert call("status")["state"] == "idle"
        lost = call("stop", "--id", status["id"])
        assert lost["limit_reached"] and media(lost, 90).name == "lost-client.mp4"
        print("PASS: interrupted client, automatic publication and result recovery.")

        relative = video.relative_to(folder)
        clip = call("trim", relative, "--from", "0.2", "--to", "1.5")
        assert media(clip, 78) == video.with_name("测试 One_clip.mp4")
        cut = call("trim", relative, "--from-frame", 60, "--to-frame", 120)
        assert media(cut, 60) == video.with_name("测试 One_clip_02.mp4")
        media(call("trim", original, "--from-frame", 3), 42, audio=True)
        assert call("trim", relative, "--to-frame", 136, code=1)["error"] == "TRIM_FAILED"
        assert video.exists() and not list(folder.rglob("*.partial.mp4"))
        assert header() == settings and len(library.read_text(encoding="utf-16").splitlines()) == 9
        print("PASS: second/frame trims, audio tail, no overwrite, original preserved and library indexing.")
    finally:
        if sub.poll() is None:
            sub.terminate()
        sub.wait(timeout=5)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="cli-", dir=OUTPUT / "checks") as tmp:
        root = Path(tmp)
        try:
            verify(root)
        finally:
            # Only the disposable QA host launched from this test directory.
            for process in psutil.process_iter(["name", "exe"]):
                if process.info["exe"] == str(root / "FrameCaptureQA.exe"):
                    process.terminate()
                    process.wait(timeout=5)
