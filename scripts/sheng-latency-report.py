#!/usr/bin/env python3
"""Acceptance figures of a sheng latency capture, inside touch windows only.

Reads RUN/diag (written by read-sheng-log.py) and prints one JSON object:
frame intervals while a finger moves, large GPU allocations, full-screen
pass times, slow completions, encode thread scheduling and client crashes.
"""
import argparse
import bisect
import collections
import json
from pathlib import Path
import struct


def pct(values, q):
    return values[min(len(values) - 1, int(q * len(values)))] if values else None


FLIP, COPY = 4, 7   # swap ring events: a direct flip; a frame handed to the GPU copy (always so with fb-logical-w/h)


def swap_events(diag):
    events = collections.defaultdict(list)
    for line in open(diag / 'files' / 'kernel.rings.txt'):
        if line.startswith('S '):
            _, us, event = line.split()[:3]
            events[int(event)].append(int(us))
    return {k: sorted(v) for k, v in events.items()}


def shares(intervals_us):
    """Frames by how many 60 Hz refreshes each one stayed: 1 is on time. Pauses over 250 ms are a still screen, not a late frame."""
    moving = [t for t in intervals_us if t < 250000]
    held = collections.Counter(max(1, round(t / 16667)) for t in moving)
    n = len(moving)
    ms = sorted(t / 1000 for t in moving)
    return {'n': n, 'p50': pct(ms, .5), 'p95': pct(ms, .95), 'p99': pct(ms, .99), 'max': ms[-1] if ms else None,
            'on_time': round(held[1] / n, 3) if n else None, 'held_2': held[2], 'held_3': held[3],
            'held_4_or_more': sum(v for k, v in held.items() if k > 3), 'over_100ms': sum(t > 100000 for t in moving)}


def late_frames(diag):
    """Where the late frames' time went. The render server's jobs come from the GPU timeline (T rows): work it sent before the frame was
    handed over, how long the GPU ran it, and the copy to the scanout after it."""
    files, names, jobs = diag / 'files', {}, []
    for line in open(files / 'kernel.rings.txt'):
        p = line.split()
        if line.startswith('N '):
            names[p[1]] = p[2]
        elif line.startswith('T ') and len(p) > 9:
            jobs.append((int(p[3]), (int(p[5]) - int(p[4])) / 19200, int(p[9]), p[8]))
    server = {pid for pid, name in names.items() if name == 'backboardd'}
    jobs = sorted(j for j in jobs if j[3] in server and 0 <= j[1] < 1000)
    starts = [j[0] for j in jobs]
    events = swap_events(diag)
    frames = sorted(events.get(FLIP, []) + events.get(COPY, []))
    out = {}
    for name, low, high in (('on_time', 0, 25000), ('late', 25000, 90000)):
        first, gpu, count = [], [], 0
        for a, b in zip(frames, frames[1:]):
            if not low <= b - a < high:
                continue
            i, j = bisect.bisect_left(starts, a + 2500), bisect.bisect_right(starts, b)   # the first job after `a` is its copy
            if i == j:
                continue
            count += 1
            first.append((starts[i] - a) / 1000)
            gpu.append(sum(job[1] for job in jobs[i:j]))
        first.sort(), gpu.sort()
        out[name] = {'n': count, 'cpu_before_first_job_ms': {'p50': pct(first, .5), 'p95': pct(first, .95)},
                     'gpu_ms': {'p50': pct(gpu, .5), 'p95': pct(gpu, .95)}}
    return out


def tick_metrics(blob):
    """kernel.vsync.bin: (mach time << 3) | event, 1 = tick sent, 3 = late."""
    if len(blob) <= 16:
        return {'sent': 0}
    values = [v for (v,) in struct.iter_unpack('<Q', blob[16:16 + (len(blob) - 16) // 8 * 8])]
    sent = [(v >> 3) * 1000 / 24000 for v in values if v & 7 == 1]
    off = sorted(abs((b - a) - 16666.7) / 1000 for a, b in zip(sent, sent[1:]) if b - a < 100000)
    return {'sent': len(sent), 'late': sum(v & 7 == 3 for v in values), 'jitter_ms_p50': pct(off, .5), 'jitter_ms_p99': pct(off, .99)}


def scanout_metrics(rows):
    rows = [r for r in rows if r['name'] == 'scanout']
    copy = sorted(r['copy_us'] / 1000 for r in rows if r['copy_us'] is not None and not r['result'])
    return {'n': len(rows), 'failed': sum(bool(r['result']) for r in rows), 'copy_ms_p50': pct(copy, .5),
            'copy_ms_p95': pct(copy, .95), 'copy_ms_max': copy[-1] if copy else None}


def frame_metrics(diag):
    files = diag / 'files'
    touch_blob = (files / 'kernel.touch.bin').read_bytes()
    magic, total, kept, _ = struct.unpack_from('<4sIII', touch_blob)
    if magic != b'TCH1' or kept > total or len(touch_blob) != 16 + 8 * kept:
        raise ValueError(f'invalid touch ring in {files}')
    touches = sorted(t for (t,) in struct.iter_unpack('<Q', touch_blob[16:16 + kept * 8]))
    out = {}

    # Frame intervals: frames handed to the display (a flip or a copy), with a touch report between them. Neither event says when
    # the panel showed the frame: nothing in this driver records that.
    events = swap_events(diag)
    flips = sorted(events.get(FLIP, []) + events.get(COPY, []))
    out['frames'] = {'flips': len(events.get(FLIP, [])), 'copies': len(events.get(COPY, [])), 'retired': len(events.get(6, []))}
    out['all_frames_ms'] = shares([b - a for a, b in zip(flips, flips[1:])])
    out['late_frames'] = late_frames(diag)
    ticks = files / 'kernel.vsync.bin'
    out['refresh_tick'] = tick_metrics(ticks.read_bytes()) if ticks.exists() else None
    intervals, continuous, gaps = [], [], 0
    for a, b in zip(flips, flips[1:]):
        i, j = bisect.bisect_left(touches, a), bisect.bisect_left(touches, b)
        if j > i:
            intervals.append((b - a) / 1000)
            # At 120 Hz, allow up to two scan periods without a report.
            # Include both flip boundaries so a lone tap after a long idle is excluded.
            updates = [a, *touches[i:j], b]
            if all(y - x <= 16700 for x, y in zip(updates, updates[1:])):
                continuous.append((b - a) / 1000)
        if b - a >= 100000 and j - i >= 3:
            gaps += 1
    intervals.sort()
    out['frame_ms'] = {'n': len(intervals), 'p50': pct(intervals, .5), 'p90': pct(intervals, .9), 'p99': pct(intervals, .99),
                       'max': intervals[-1] if intervals else None,
                       'over_50ms': sum(t > 50 for t in intervals)}
    out['touch_gaps_100ms'] = gaps
    continuous.sort()
    out['continuous_touch_frame_ms'] = {
        'max_hid_gap_us': 16700, 'n': len(continuous), 'p50': pct(continuous, .5),
        'p95': pct(continuous, .95), 'p99': pct(continuous, .99),
        'at_least_100ms': sum(t >= 100 for t in continuous),
    }
    cadence = sorted((b - a) / 1000 for a, b in zip(touches, touches[1:]) if b - a <= 50000)
    out['hid_interval_ms'] = {'max_gap_us': 50000, 'n': len(cadence),
                              'p50': pct(cadence, .5), 'p95': pct(cadence, .95), 'p99': pct(cadence, .99)}

    return out


def report(diag):
    files = diag / 'files'
    windows = json.loads((diag / 'latency.touch-windows.json').read_text())['windows']

    def inside(us):
        return any(w['begin_us'] <= us <= w['end_us'] for w in windows)

    out = {'touch_windows': len(windows), 'touch_seconds': round(sum(w['end_us'] - w['begin_us'] for w in windows) / 1e6, 1)}

    out.update(frame_metrics(diag))

    # Large GPU allocations: page wiring per 64 MiB from kernel.boalloc.bin, runtime allocation times from the frame trace.
    blob = (files / 'kernel.boalloc.bin').read_bytes()
    _, _, count, _ = struct.unpack_from('<4I', blob)
    wires = []
    for i in range(count):
        entered, kib, _, limit_us, create_us, wire_us = struct.unpack_from('<QIIIII', blob, 16 + i * 256)
        if kib >= 32768 and inside(entered):
            wires.append(round(wire_us / 1000 * 65536 / kib, 1))
    wires.sort()
    out['wire_ms_per_64mib'] = {'n': len(wires), 'p50': pct(wires, .5), 'max': wires[-1] if wires else None}
    frontend = [json.loads(l) for l in open(diag / 'latency.frontend.jsonl')]
    out['scanout'] = scanout_metrics(frontend)
    memory, completion = {}, {}
    for row in frontend:
        if row['name'] == 'runtime_stage_wide':
            if 40 <= row['stage'] <= 47:
                memory.setdefault(row['runtime'], {})[row['stage']] = (row['us'], row['argument'])
            elif 53 <= row['stage'] <= 57:
                completion.setdefault(row['runtime'], {})[row['stage']] = row['us']
    allocations = sorted(((s[44][0] - s[40][0]) / 1000 for s in memory.values()
                          if 40 in s and 44 in s and s[44][1] == 1 and s.get(42, (0, 0))[1] >= 32768 and inside(s[40][0])), reverse=True)
    out['allocations_over_50ms'] = sum(a > 50 for a in allocations)
    out['allocation_max_ms'] = allocations[0] if allocations else 0
    out['completions_over_20ms'] = sum(1 for s in completion.values() if 53 in s and 57 in s and s[57] - s[53] > 20000 and inside(s[53]))

    passes = sorted(r['gpu_elapsed_us'] / 1000 for r in frontend
                    if r['name'] == 'gpu_pass' and r.get('gpu_elapsed_us') and r['width'] >= 3000 and inside(r['us']))
    out['fullscreen_pass_ms'] = {'n': len(passes), 'p95': pct(passes, .95), 'max': passes[-1] if passes else None,
                                 'over_8_33': sum(p > 8.333 for p in passes)}
    encode = sorted((r['elapsed_us'] / 1000 for r in frontend if r['name'] == 'cpu_detail' and r.get('phase') == 2
                     and r.get('detail_name') == 'encoding' and inside(r['us'])), reverse=True)
    out['encode_calls_over_30ms'] = sum(e > 30 for e in encode)
    out['encode_call_max_ms'] = encode[0] if encode else 0

    # Encode thread (backboardd role 2) priority and run-queue share from the client sampler.
    blob = (files / 'kernel.client.bin').read_bytes()
    _, _, count, _ = struct.unpack_from('<4I', blob)
    sample = struct.Struct('<QiHhIiQQ11Q')
    pids = {}
    for line in open(files / 'kernel.rings.txt'):
        if line.startswith('C '):
            parts = line.split()
            pids.setdefault(parts[4], int(parts[1]))
    server = pids.get('backboardd')
    priorities, queued, total = collections.Counter(), 0, 0
    for i in range(count):
        r = sample.unpack_from(blob, 16 + i * 128)
        if r[1] == server and (r[2] >> 12) & 3 == 2 and not r[2] & 0x4000 and inside(r[0]):
            total += 1
            priorities[r[3]] += 1
            queued += bool(r[2] & 0x8000)
    out['encode_thread'] = {'samples': total, 'priorities': priorities.most_common(3), 'run_queue_share': round(queued / total, 3) if total else None}

    # Client crashes: signal exits by name.
    names, crashes = {}, collections.Counter()
    rows = [json.loads(l) for l in open(diag / 'latency.jsonl')]
    for row in rows:
        if row['kind'] == 14:
            names[row['fields']['task_pid']] = row.get('text')
    for row in rows:
        if row['kind'] == 22 and row['fields']['status'] & 127 in (4, 5, 6, 9, 10, 11):
            crashes[names.get(row['fields']['subject_pid'], str(row['fields']['subject_pid']))] += 1
    out['crashes'] = dict(crashes)
    problems = diag / 'gpu' / 'events.jsonl'
    if problems.exists():
        out['refusals'] = sorted({(r['pid'], r['text']) for r in map(json.loads, open(problems)) if r['event'] == 65})
    return out


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('diag', type=Path, help='RUN/diag of read-sheng-log.py')
    parser.add_argument('--frames-only', action='store_true', help='compare frames and HID cadence using only the kernel rings')
    parser.add_argument('--check', action='store_true', help='only say whether the capture has every file a performance run needs')
    args = parser.parse_args()
    if args.check:
        wanted = ('kernel.rings.txt', 'kernel.touch.bin', 'kernel.latency.bin', 'kernel.cpufreq.bin', 'frames.trace')
        # kernel.vsync.bin stays empty on the GPU copy path (no refresh ticks are sent), so it is not asked for. frames.trace keeps its path.
        missing = [n for n in wanted if not any(p.stat().st_size > 16 for p in (args.diag / 'files').rglob('*' + n))]
        print('missing or empty: ' + ', '.join(missing) if missing else 'complete')
        raise SystemExit(bool(missing))
    print(json.dumps(frame_metrics(args.diag) if args.frames_only else report(args.diag), indent=1))
