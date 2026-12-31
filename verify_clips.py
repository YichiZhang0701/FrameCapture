"""End-to-end trim regression checks using only FrameCapture's synthetic sources."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

import av
import numpy as np
from build_paths import OUTPUT

CHECKS = OUTPUT / 'checks'
BINARY = CHECKS / 'check.exe'


def run(folder, *args, fail=False, **flags):
    env = dict(os.environ)
    for key in ('FC_TEST_SOFTWARE', 'FC_TEST_RECODE'):
        env.pop(key, None)
    env.update(flags)
    proc = subprocess.run([str(BINARY), *map(str, args)], cwd=folder, env=env,
                          capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=70)
    if bool(proc.returncode) != fail:
        raise RuntimeError(f'Unexpected status {proc.returncode}\n{proc.stdout}\n{proc.stderr}')
    return proc.stdout


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


class Video:
    def __init__(self, path):
        self.path = path
        self.sha = digest(path)
        self.packets, self.keys, self.ids = [], [], []
        with av.open(str(path)) as media:
            video = media.streams.video[0]
            self.width, self.height = video.width, video.height
            assert video.codec_context.name == 'h264'
            self.header = video.codec_context.extradata
            for p in media.demux(video):
                if not p.size:
                    continue
                if p.is_keyframe:
                    self.keys.append(len(self.packets))
                assert p.pts == p.dts
                self.packets.append(hashlib.sha256(bytes(p)).digest())
        assert self.keys and self.keys[0] == 0
        with av.open(str(path)) as media:
            video = media.streams.video[0]
            video.thread_count = 4
            video.thread_type = 'AUTO'
            for f in media.decode(video):
                assert not f.is_corrupt and f.colorspace == 1 and f.color_range == 1
                assert abs(float(f.pts * f.time_base) - len(self.ids) / 60) < 0.0002
                y = np.frombuffer(f.planes[0], np.uint8).reshape(-1, f.planes[0].line_size)
                bits = y[35, 32:min(608, self.width):36] > 128
                self.ids.append(int(sum(1 << i for i, bit in enumerate(bits) if bit)))
            self.frames = len(self.ids)
            assert len(self.packets) == self.frames == video.frames
            assert video.width == self.width and video.height == self.height
        self.tones = None
        with av.open(str(path)) as media:
            if media.streams.audio:
                audio = media.streams.audio[0]
                assert audio.codec_context.name == 'aac' and audio.rate == 48000 and audio.channels == 2
                data = []
                for f in media.decode(audio):
                    if not data:
                        assert abs(float(f.pts * f.time_base)) < .001
                    data.append(f.to_ndarray()[0])
                samples = np.concatenate(data)
                # Only the final AAC packet may contain padding.
                assert 0 <= len(samples) - self.frames * 800 < 1024
                peaks = np.flatnonzero(np.abs(samples) > .06)
                starts = peaks[np.r_[True, np.diff(peaks) > 16000]] if peaks.size else []
                self.tones = [float(i / 48000) for i in starts]


def suite(folder, samples):
    report = []
    def fixture(label, options, src):
        if src:
            original = (CHECKS / src).resolve(strict=True)
            if (original.parent != CHECKS.resolve() or original.suffix != '.mp4'
                    or not re.fullmatch(r'\d{6}_\d\d-\d\d-\d\d(?:_\d+)?', original.stem)):
                raise ValueError('Provide the filename of a check.exe test pattern in checks/')
            file = folder / (label + '.mp4')
            shutil.copyfile(original, file)
        else:
            text = run(folder, *options)
            temp = folder / re.search(r'^file=(.*)$', text, re.M).group(1)
            file = temp.rename(folder / (label + '.mp4'))
        movie = Video(file)
        assert len(set(movie.ids)) > 3, 'Expected synthetic frame markers'
        return movie

    def cut(name, source, a, b, **flags):
        before = set(folder.glob('*.mp4'))
        log = run(folder, '--cut', source.path, source.width, source.height, source.frames, a, b, **flags)
        new = set(folder.glob('*.mp4')) - before
        assert len(new) == 1
        path = new.pop()
        assert path.parent == source.path.parent
        assert re.fullmatch(re.escape(source.path.stem) + r'_clip(?:_\d+)?\.mp4', path.name)
        assert source.sha == digest(source.path)
        out = Video(path)
        assert out.ids == source.ids[a:b], f'Incorrect decoded frames for {name}'
        assert (out.width, out.height, out.frames) == (source.width, source.height, b - a)
        next_key = next((i for i in source.keys if a <= i < b), b)
        if flags.get('FC_TEST_RECODE'):
            next_key = b
        copied = b - next_key
        if copied:
            assert out.header == source.header
            assert out.packets[next_key-a:] == source.packets[next_key:b], name
        match = re.search(r'frames=(\d+) copied=(\d+) encoded=(\d+) thumb=(\d+) elapsed=(\d+)ms', log)
        assert match, log
        counts = list(map(int, match.groups()))
        assert counts[:4] == [b - a, copied, next_key - a, 156 * 88], (log, next_key, name)
        assert (out.tones is None) == (source.tones is None)
        if out.tones is not None:
            # Skip pulses interrupted by the first/last cut or codec priming.
            expected = [s - a/60 for s in source.tones if a/60 + .07 < s < b/60 - .07]
            actual = [s for s in out.tones if .07 < s < (b-a)/60 - .07]
            assert len(actual) == len(expected) and np.allclose(actual, expected, atol=.002), (actual, expected)
        report.append(dict(test=name, pixels=[source.width, source.height], start=a, end=b, frames=b-a,
                           copied=copied, encoded=next_key-a, audio=out.tones is not None,
                           checked_frame_ids=out.frames, elapsed_ms=counts[-1]))
        print(f'{name}: {out.frames} verified, {copied} copied, {next_key-a} encoded, {counts[-1]} ms', flush=True)
        return out

    region = fixture('片段 01', (6, '--region'), samples.region)
    first = cut('non-keyframe', region, 63, region.frames - 45)
    second = cut('existing-name', region, 63, region.frames - 45)
    assert first.path.stem.endswith('_clip') and second.path.stem.endswith('_clip_02')
    assert first.packets == second.packets and first.sha == digest(first.path)
    cut('already-trimmed', first, 44, first.frames - 20)
    cut('last-only', region, region.frames - 1, region.frames)
    cut('first-only', region, 0, 1)
    cut('just-before-IDR', region, 59, 60)
    cut('only-one-non-IDR', region, 61, 62)
    cut('cross-one-IDR', region, 57, 61)
    cut('changed-encoder-headers', region, 23, 161, FC_TEST_RECODE='1')
    for a, b in [(0, 0), (-1, 18), (4, 2), (10, region.frames+1)]:
        before = set(folder.iterdir())
        run(folder, '--cut', region.path, region.width, region.height, region.frames, a, b, fail=True)
        assert set(folder.iterdir()) == before
    mute = fixture('silent', (4, '--detail', '--mute'), samples.mute)
    assert mute.tones is None
    cut('keyframe-aligned', mute, 60, 180)
    cut('no-change', mute, 0, mute.frames)
    sound = fixture('motion', (4, '--detail'), samples.sound)
    hw = cut('high-detail-audio', sound, 35, 172)
    sw = cut('software-decoder', sound, 35, 172, FC_TEST_SOFTWARE='1')
    assert sw.packets == hw.packets
    compact = fixture('compact', (5, '--compact', '--detail'), samples.compact)
    assert (compact.width, compact.height) == (968, 556)
    cut('non-aligned-compact', compact, 17, compact.frames - 18)
    tiny = fixture('tiny', (2, '--tiny'), samples.tiny)
    cut('minimum-selection', tiny, 1, 9)
    if samples.editor:
        before = set(folder.glob('*.mp4'))
        result = run(folder, '--editor', region.path, region.width, region.height, region.frames)
        print(result, flush=True)
        new = set(folder.glob('*.mp4')) - before
        assert len(new) == 1
        clip = Video(new.pop())
        assert clip.ids == region.ids[44:-19] and region.sha == digest(region.path)
        assert 'cancel save' in result and 'end clamp' in result
        shutil.copyfile(folder / 'editor.png', CHECKS / 'editor.png')
    assert not list(folder.glob('*.partial.mp4'))
    return dict(cases=report, invalid_ranges_rejected=4, no_partial_files=True,
                editor_checked=bool(samples.editor), hardware_software_video_equal=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for kind in ['region', 'mute', 'sound', 'tiny', 'compact']:
        parser.add_argument('--'+kind, help='Reuse a synthetic file in checks/ instead of recording a test chart')
    parser.add_argument('--editor', action='store_true', help='Run the silent, off-screen editor test as well')
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=CHECKS, prefix='clip-tests-') as work:
        results = suite(Path(work), options)
    (CHECKS / 'clip-tests.json').write_text(json.dumps(results, indent=2)+'\n', encoding='utf8')
    print('Trim tests passed.')
