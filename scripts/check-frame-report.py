#!/usr/bin/env python3
"""Host test of the frame report: both ways a frame reaches the display, the scanout records of frames.trace, and the refresh tick."""
import importlib.util
import struct
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), HERE / f'{name}.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def capture(folder, event, gaps):
    files = Path(folder) / 'files'
    files.mkdir(parents=True)
    now, lines, touches = 1000000, ['N 62 backboardd'], []
    for i, gap in enumerate(gaps):
        lines += [f'S {now} 1 -1 1 0 a', f'S {now} {event} -1 1 0 a', f'S {now} 6 -1 1 0 a',
                  f'T {2 * i} 2 {now + 500} 0 {19200} 5 5 62 {now + 1500} 0', f'T {2 * i + 1} 2 {now + gap - 6000} 0 {19200 * 4} 5 5 62 {now + gap} 0']
        touches += [now + 1000, now + 9000]
        now += gap
    lines.append(f'S {now} {event} -1 1 0 a')
    (files / 'kernel.rings.txt').write_text('\n'.join(lines))
    (files / 'kernel.touch.bin').write_bytes(struct.pack('<4sIII', b'TCH1', len(touches), len(touches), 0) + struct.pack(f'<{len(touches)}Q', *touches))
    ticks = [(k * 400000 << 3) | 1 for k in range(1, 61)]
    (files / 'kernel.vsync.bin').write_bytes(bytes(16) + struct.pack('<60Q', *ticks))
    return Path(folder)


report, decode = load('sheng-latency-report'), load('decode-gpu-trace')
for event, name in ((4, 'flips'), (7, 'copies')):
    with tempfile.TemporaryDirectory() as tmp:
        out = report.frame_metrics(capture(Path(tmp) / 'd', event, [16667] * 50 + [33333] * 8 + [120000] * 2))
        assert out['frames'][name] == 61 and out['frame_ms']['n'] == 60, out
        frames = out['all_frames_ms']
        assert frames['n'] == 60 and frames['on_time'] == round(50 / 60, 3) and frames['held_2'] == 8 and frames['over_100ms'] == 2, frames
        assert out['late_frames']['late']['n'] == 8 and abs(out['late_frames']['late']['cpu_before_first_job_ms']['p50'] - 27.3) < .1, out['late_frames']
        assert abs(out['late_frames']['on_time']['gpu_ms']['p50'] - 4) < .01
        assert out['refresh_tick']['sent'] == 60 and out['refresh_tick']['jitter_ms_p99'] < .01, out['refresh_tick']
blob = decode.FRAME_RECORD.pack(5, 9, 1000, 2500, 2600, 0, 77, 0, 0, 0, 0, 0, 0, 0) + decode.FRAME_RECORD.pack(5, 10, 9000, 9900, 9950, 0, 78, 3, 0, 0, 0, 0, 0, 0)
rows = decode.frontend_details(blob)
assert rows[0] == dict(name='scanout', sequence=77, offered_us=1000, copied_us=2500, completed_us=2600, result=0, copy_us=1500, complete_us=100), rows
out = report.scanout_metrics(rows)
assert out['n'] == 2 and out['failed'] == 1 and out['copy_ms_max'] == 1.5, out
print('PASS frame report: flips, copies, late frames, refresh tick, scanout records')
