"""Summarize measured host times. Send return is not a wire timestamp."""
import csv
import math
import statistics
import sys
from pathlib import Path


def summarize(path):
    with path.open() as stream:
        rows = csv.reader(stream)
        if next(rows, None) != "release_ns,wake_ns,send_return_ns,done_ns,skipped,previous_wkc".split(","):
            raise ValueError(f"{path}: unexpected format")
        samples = [tuple(map(int, row)) for row in rows]
    release, wake, sent, done, skipped, wkc = zip(*samples)
    for i, (r, w, s, d, k, _) in enumerate(samples):
        if not (r <= w <= s <= d and k == (d-r)//1_000_000):
            raise ValueError(f"{path}: inconsistent timing at {i}")
        if i and r != release[i-1] + (1 + skipped[i-1])*1_000_000:
            raise ValueError(f"{path}: inconsistent schedule at {i}")
    print(path, "cycles", len(samples), "skipped releases", sum(skipped),
          "WKC != 1", sum(x != 1 for x in wkc))
    print("microseconds       mean      p99    p99.9       max   >=1ms")
    for name, end, start in (("wake", wake, release), ("send phase", sent, release),
                             ("work", done, wake), ("finish", done, release)):
        x = sorted((t-r)/1000 for t, r in zip(end, start))
        p99, p999 = (x[math.ceil(p*len(x))-1] for p in (0.99, 0.999))
        print(f"{name:14} {statistics.mean(x):8.2f} {p99:8.2f} {p999:8.2f}"
              f" {x[-1]:9.2f} {sum(v >= 1000 for v in x):6}")


for filename in sys.argv[1:]:
    summarize(Path(filename))
