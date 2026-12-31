"""Decode the native test-pattern capture. Requires python -m pip install av numpy."""
import sys
import pathlib
import collections
import json
import av
import numpy as np
from build_paths import OUTPUT


def inspect(path):
    with av.open(str(path)) as c:
        s = c.streams.video[0]
        s.thread_type = "AUTO"
        s.thread_count = 4
        frames, pts = [], []
        rgb = []
        for f in c.decode(s):
            # Read luma in place: recorded IDs are 16 adjacent black/white cells.
            y = np.frombuffer(f.planes[0], np.uint8).reshape(-1, f.planes[0].line_size)
            bits = y[35, 32:608:36] > 128
            frames.append(int(sum(1 << i for i, b in enumerate(bits) if b)))
            pts.append(float(f.pts*f.time_base))
            if not rgb:
                assert f.colorspace == 1 and f.color_range == 1
                # Decode limited-range BT.709 explicitly to check the raw YUV and
                # the metadata independently of the converter's default matrix.
                yy = (y[116,75:556:140].astype(float) - 16) / 219
                u, v = [(np.frombuffer(p, np.uint8).reshape(-1,p.line_size)[58,37:278:70].astype(float)-128)/224
                        for p in f.planes[1:]]
                colors = np.stack([yy+1.5748*v, yy-.187324*u-.468124*v, yy+1.8556*u],axis=1)
                rgb = np.clip(np.rint(255*colors),0,255).astype(int).tolist()
        counts = collections.Counter((b-a) % 65536 for a, b in zip(frames, frames[1:]))
        t = np.arange(len(pts))/60
        result = dict(video=s.codec_context.name, width=s.width, height=s.height, rate=str(s.average_rate),
                      time_base=str(s.time_base), frames=len(frames), time=len(frames)/60,
                      max_video_error_ms=round(1000*np.abs(pts-t).max(), 4), first=frames[:6],
                      steps=dict(counts), repeats=counts[0], distinct_per_s=round(60*(1-counts[0]/len(frames)), 3),
                      rgb=rgb, MiB=round(path.stat().st_size/1048576, 2))
    with av.open(str(path)) as c:
        if c.streams.audio:
            a = c.streams.audio[0]
            data, tm = [], []
            for f in c.decode(a):
                tm.append(float(f.pts*f.time_base))
                data.append(f.to_ndarray()[0])
            samples = np.concatenate(data)
            # A 50 ms sync burst starts at every integer second in the fixture.
            pos = np.flatnonzero(np.abs(samples) > 0.06)
            onsets = pos[np.r_[True, np.diff(pos) > a.rate // 3]] if pos.size else []
            times = [round(float(tm[0]+i/a.rate),5) for i in onsets]
            result.update(audio=a.codec_context.name, channels=a.channels, audio_hz=a.rate, audio_s=len(samples)/a.rate,
                          audio_offset_ms=round((tm[0]+len(samples)/a.rate-len(frames)/60)*1000, 3),
                          tone_s=times[:6], last_tone_s=times[-1] if times else None)
    return result


if __name__ == "__main__":
    path = pathlib.Path(sys.argv[1]) if len(sys.argv)>1 else max(
        (p for p in (OUTPUT / "checks").glob("*.mp4")
         if not p.name.startswith(".")), key=lambda p: p.stat().st_mtime)
    print(path)
    results = inspect(path)
    print(json.dumps(results))
    assert results["video"] == "h264" and results["max_video_error_ms"] < .2
    assert sum(abs(v - expected) for p, q in zip(results["rgb"], [[255,0,0],[0,255,0],[0,0,255],[255,255,255]])
               for v, expected in zip(p,q)) < 60
    assert results["distinct_per_s"] > 59
    if "audio" in results:
        assert results["audio"] == "aac" and results["audio_hz"] == 48000
        assert abs(results["audio_offset_ms"]) < 50 and results["tone_s"]
        assert all(abs(t - round(t)) < .05 for t in results["tone_s"])
