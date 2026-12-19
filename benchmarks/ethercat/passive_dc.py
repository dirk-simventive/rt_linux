"""Sample free-running clocks without activating the master or writing registers."""
import csv
import subprocess
import statistics
import sys
import time
from pathlib import Path

CLOCKS = (0, 3, 4, 5, 6, 7, 8)
TYPES = ('EK1100', 'EL2008', 'EL1809', 'EL4102', 'EL3058') + ('PD4-Ex-E-65-1',)*4


def query(*args):
    return subprocess.check_output(['ethercat', *map(str, args)], text=True, timeout=5)


def read(position, address, bits):
    value = query('reg_read', '-p', position, '-t', f'uint{bits}', hex(address))
    return int(value.split()[0], 16)


def snapshot(out):
    out.mkdir()
    if 'Phase: Idle' not in query('master'):
        raise RuntimeError('Expected idle master')
    slaves = query('slaves')
    rows = slaves.splitlines()
    if len(rows) != len(TYPES) or any(row.split()[0] != str(i) or
            row.split()[2:4] != ['PREOP', '+'] or kind not in row
            for i, (row, kind) in enumerate(zip(rows, TYPES))):
        raise RuntimeError('Expected nine healthy PREOP bench slaves')
    (out/'slaves.txt').write_text(slaves)
    (out/'pdos.txt').write_text(query('pdos'))
    # Offset, path delay, speed counter start, filter depth, activation, SYNC periods.
    with (out/'dc.csv').open('w', newline='') as f:
        writer = csv.writer(f)
        regs = [(0x920,64),(0x928,32),(0x930,16),(0x934,16),(0x980,16),(0x9a0,32),(0x9a4,32)]
        writer.writerow(['position', *(hex(a) for a, _ in regs)])
        for p in CLOCKS:
            writer.writerow([p, *(read(p, a, b) for a,b in regs)])


def run(root):
    root.mkdir(mode=0o700)
    snapshot(root/'before')
    try:
        with (root/'times.csv').open('w', newline='') as f:
            writer = csv.writer(f)
            writer.writerow(['position','before_ns','after_ns','dc_ns'])
            start = time.monotonic()
            for i in range(241):
                time.sleep(max(0, start + i/4 - time.monotonic()))
                for p in CLOCKS:
                    begin = time.clock_gettime_ns(time.CLOCK_MONOTONIC_RAW)
                    dc = read(p, 0x910, 64)
                    end = time.clock_gettime_ns(time.CLOCK_MONOTONIC_RAW)
                    writer.writerow([p,begin,end,dc])
                f.flush()
    finally:
        snapshot(root/'after')
        for path in (root/'before').iterdir():
            if path.read_bytes() != (root/'after'/path.name).read_bytes():
                raise RuntimeError(f'Changed: {path.name}')
            print('Unchanged:', path.name)


def summarize(root):
    # The per-slave reads are sequential. The midpoint is only a coarse
    # estimate of when the device was sampled, never a phase measurement.
    data = {p: [] for p in CLOCKS}
    with (root/'times.csv').open() as f:
        rows = csv.reader(f)
        next(rows)
        for row in rows:
            p, begin, end, dc = map(int, row)
            data[p].append((dc, dc - (begin + end)//2, end - begin))
    print("position samples increases median_read_ms approx_offset_vs_EK1100_ms")
    for p, samples in data.items():
        dc, offset, latency = zip(*samples)
        delta = [a-b[1] for a, b in zip(offset, data[0])]
        print(p, len(samples), sum(b > a for a,b in zip(dc,dc[1:])),
              round(statistics.median(latency)/1e6, 2),
              round(statistics.median(delta)/1e6, 1))


if __name__ == '__main__':
    root = Path(sys.argv[1])
    if sys.argv[2:] != ["--summary-only"]:
        run(root)
    summarize(root)
