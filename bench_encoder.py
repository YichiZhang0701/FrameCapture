"""Short NVENC comparison on synthetic frames. No screen or audio capture."""
import csv
import statistics
import subprocess
import time
from build_paths import OUTPUT

from imageio_ffmpeg import get_ffmpeg_exe


def probe():
    line = subprocess.check_output([
        'nvidia-smi', '-i', '0',
        '--query-gpu=utilization.encoder,clocks.current.video',
        '--format=csv,noheader,nounits',
    ], text=True, creationflags=subprocess.CREATE_NO_WINDOW)
    return tuple(map(int, line.strip().split(',')))


def run(codec, preset, fps):
    duration = 7
    command = [
        get_ffmpeg_exe(), '-hide_banner', '-nostdin', '-loglevel', 'error',
        '-re', '-f', 'lavfi', '-i', f'testsrc2=size=2560x1440:rate={fps}',
        '-frames:v', str(fps * duration), '-vf', 'format=nv12,hwupload_cuda',
        '-c:v', codec + '_nvenc', '-preset', preset, '-rc', 'constqp',
        '-qp', '20', '-g', str(fps), '-bf', '0',
        '-progress', 'pipe:1', '-nostats', '-f', 'null', '-',
    ]
    samples = []
    start = time.perf_counter()
    with subprocess.Popen(command, stdout=subprocess.PIPE, text=True,
                          creationflags=subprocess.CREATE_NO_WINDOW) as proc:
        while proc.poll() is None:
            time.sleep(0.25)
            sample = probe()
            elapsed = time.perf_counter() - start
            if 1.5 < elapsed < duration - 0.5 and proc.poll() is None:
                samples.append(sample)
        progress = dict(line.strip().split('=', 1) for line in proc.stdout if '=' in line)
        if proc.returncode or int(progress.get('frame', 0)) != fps * duration or not samples:
            raise RuntimeError((codec, preset, fps, progress))
    loads, clocks = zip(*samples)
    return [codec, preset, fps, progress['frame'], progress['speed'].strip(),
            statistics.median(loads), min(loads), max(loads), statistics.median(clocks), len(loads)]


if __name__ == '__main__':
    target = OUTPUT
    target.mkdir(exist_ok=True, parents=True)
    if probe()[0] > 0:
        raise SystemExit('NVENC already in use. Run again when idle.')
    with (target / 'encoder.csv').open('w', encoding='utf-8', newline='') as out:
        writer = csv.writer(out)
        writer.writerow(['codec', 'preset', 'fps', 'frames', 'speed', 'encoder_median_pct',
                         'encoder_min_pct', 'encoder_max_pct', 'video_clock_median_mhz', 'samples'])
        for setting in [('h264', 'p4', 60), ('h264', 'p1', 60),
                        ('hevc', 'p4', 60), ('av1', 'p4', 60)]:
            result = run(*setting)
            print(result, flush=True)
            writer.writerow(result)
            out.flush()
