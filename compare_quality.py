"""Pair identical source IDs in two test captures and compare a moving luma region.
This is a relative measurement, not PSNR against the uncompressed original.
"""
from pathlib import Path
import sys
import av
import numpy as np
import statistics
import math


def frames(path, second):
    with av.open(str(path)) as fp:
        stream=fp.streams.video[0]
        stream.thread_type="AUTO"
        stream.thread_count=4
        fp.seek(int(second / stream.time_base),stream=stream)
        for f in fp.decode(stream):
            if f.time > second + 1.2:
                return
            p=f.planes[0]
            y=np.frombuffer(p,np.uint8).reshape(-1,p.line_size)
            frame_id=sum(1<<i for i,b in enumerate(y[35,32:608:36] > 128) if b)
            yield frame_id, y[540:900,960:1600].copy()


def compare(a,b,second):
    previous=dict(frames(a,second))
    means=[]
    for k,y in frames(b,second):
        if k not in previous:
            continue
        diff=y.astype(np.float32)-previous[k]
        means.append(float((diff*diff).mean()))
    return means


if __name__=="__main__":
    a,b=map(Path,sys.argv[1:3])
    groups=[compare(a,b,s) for s in (1,18,35,52)]
    values=sum(groups,[])
    print("matched", [len(g) for g in groups])
    if values:
        print("relative luma RMS",round(math.sqrt(statistics.mean(values)),2),"relative luma PSNR",
            round(10*math.log10(255**2/max(1e-7,statistics.mean(values))),2),"dB")
