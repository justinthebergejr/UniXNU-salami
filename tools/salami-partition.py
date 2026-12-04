#!/usr/bin/env python3
"""Carve the iOS partition `unixnu` from the end of userdata on the OnePlus 11 (salami), WIPE variant.

UniXNU's scripts/dual_sys/partition.py shrinks F2FS in place and needs TWRP with /data decrypted; salami on Android 17 has no
such TWRP. This phone may be wiped, so this tool only rewrites the GPT and leaves the old F2FS to be replaced by the recovery's
"Format data". It reuses UniXNU's scripts/dual_sys/gpt.py for validation and the split (same layout, same checks), and runs
from crDroid/Lineage recovery with `adb root`.

  plan   read only: identity, mounts, both GPT copies; writes the before/after regions to --output
  apply  same checks, re-reads the GPT and requires it to equal the plan's, then writes the backup GPT, reads it back, writes
         the primary GPT, reads it back. Asks for a typed confirmation first.

After apply: do NOT boot Android. Reboot to recovery, Factory reset > Format data, then boot. Android's old F2FS is larger than
the new userdata until it is formatted.

usage: tools/salami-partition.py plan|apply --unixnu ../UniXNU --output DIR [--size-gib 32] [--adb adb]
"""
import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path

EXPECT_DEVICE = 'OP594DL1'          # ro.product.device of CPH2451 (tools/salami-collect.sh, 2026-12-03)
EXPECT_DISK = '/dev/block/sda'      # userdata is sda14 on this unit (collect/recovery-sda.txt)
SECTOR = 4096


def die(message):
    sys.exit(f'salami-partition: {message}')


class Phone:
    def __init__(self, adb):
        self.adb = adb

    def run(self, *args, data=None, text=True):
        r = subprocess.run([self.adb, *args], input=data, capture_output=True, text=text)
        if r.returncode:
            die(f'adb {" ".join(args[:2])} failed: {(r.stderr or "").strip()}')
        return r.stdout

    def sh(self, command):
        return self.run('shell', command).strip()

    def read(self, lba, count):
        out = self.run('exec-out', f'dd if={EXPECT_DISK} bs={SECTOR} skip={lba} count={count} 2>/dev/null', text=False)
        if len(out) != SECTOR * count:
            die(f'short read at LBA {lba} ({len(out)} of {SECTOR * count} bytes)')
        return out


def identity(phone):
    state = subprocess.run([phone.adb, 'get-state'], capture_output=True, text=True).stdout.strip()
    if state != 'recovery':
        die(f'phone is in "{state}", not recovery: adb reboot recovery, Advanced > Enable ADB, then adb root')
    if phone.sh('id -u') != '0':
        die('adb is not root: run adb root')
    device = phone.sh('getprop ro.product.device')
    if device != EXPECT_DEVICE:
        die(f'ro.product.device is {device}, expected {EXPECT_DEVICE} (OnePlus 11)')
    serial = phone.sh('getprop ro.serialno') or phone.sh('getprop ro.boot.serialno')
    raw = phone.sh('readlink -f /dev/block/by-name/userdata')
    if raw != EXPECT_DISK + '14':
        die(f'userdata is {raw}, expected {EXPECT_DISK}14')
    lbs = phone.sh('cat /sys/block/sda/queue/logical_block_size')
    if lbs != str(SECTOR):
        die(f'logical block size {lbs}, expected {SECTOR}')
    size = int(phone.sh(f'blockdev --getsize64 {EXPECT_DISK}'))
    if size % SECTOR:
        die('disk size is not a whole number of sectors')
    mounts = phone.sh('cat /proc/mounts')
    busy = [l for l in mounts.splitlines() if l.split()[0:1] and (
        l.split()[0] in (raw, '/dev/block/by-name/userdata', '/dev/block/by-name/metadata')
        or l.split()[1] in ('/data', '/metadata') or l.split()[0].startswith('/dev/block/dm-') and ' /data' in l)]
    if busy:
        die('userdata or metadata is mounted in recovery:\n  ' + '\n  '.join(busy))
    return dict(device=device, serial=serial, total=size // SECTOR, disk=EXPECT_DISK, userdata=raw)


def load_gpt(unixnu):
    sys.path.insert(0, str(Path(unixnu).resolve() / 'scripts/dual_sys'))
    import gpt  # UniXNU scripts/dual_sys/gpt.py
    return gpt


def plan(phone, gptmod, args, info):
    table = gptmod.read_gpt(phone.read, SECTOR, info['total'])
    names = sorted(table.entries, key=lambda e: e['start'])
    user = next(e for e in names if e['name'] == 'userdata')
    primary, backup, layout = table.split(gptmod.size_bytes(args.size_gib), user['index'])
    return table, primary, backup, layout


def show(table, layout):
    print('GPT (validated by UniXNU gpt.py: both copies, CRCs, protective MBR, no overlaps):')
    for e in sorted(table.entries, key=lambda e: e['start']):
        print(f"  #{e['index']:<3} {e['name']:<18} LBA {e['start']:>10} .. {e['end']:>10}  {(e['end'] - e['start'] + 1) * SECTOR / 2**30:9.3f} GiB")
    print('Change:')
    print(f"  userdata  #{layout['userdata_index']}: end -> {layout['userdata_end']}  "
          f"({layout['old_userdata_bytes'] / 2**30:.3f} -> {layout['new_userdata_bytes'] / 2**30:.3f} GiB)")
    print(f"  unixnu    #{layout['unixnu_index']} (new): LBA {layout['unixnu_start']} .. {layout['unixnu_end']}  "
          f"({layout['unixnu_bytes'] / 2**30:.3f} GiB), unused tail {layout['tail_gap_bytes']} bytes")


def write_region(phone, local, lba, blocks, expect):
    remote = f'/tmp/salami-gpt-{lba}.bin'
    phone.run('push', str(local), remote)
    got = phone.sh(f'sha256sum {remote}').split()[0]
    if got != hashlib.sha256(expect).hexdigest():
        die(f'pushed {local.name} does not match ({got})')
    phone.sh(f'dd if={remote} of={EXPECT_DISK} bs={SECTOR} seek={lba} count={blocks} conv=notrunc,fsync 2>/dev/null; sync')
    if phone.read(lba, blocks) != expect:
        die(f'READBACK MISMATCH at LBA {lba}. Do not reboot; keep recovery running and report this output.')
    print(f'  wrote and read back {blocks} blocks at LBA {lba}')


def main():
    p = argparse.ArgumentParser()
    p.add_argument('command', choices=('plan', 'apply'))
    p.add_argument('--unixnu', required=True, help='UniXNU checkout (for scripts/dual_sys/gpt.py)')
    p.add_argument('--output', required=True, help='new directory for this run: GPT before/after and plan.json')
    p.add_argument('--size-gib', default='32')
    p.add_argument('--adb', default='adb')
    args = p.parse_args()

    gptmod = load_gpt(args.unixnu)
    phone = Phone(args.adb)
    info = identity(phone)
    table, primary, backup, layout = plan(phone, gptmod, args, info)
    out = Path(args.output)
    out.mkdir(parents=True, exist_ok=False)
    files = {'gpt-primary.before': table.primary, 'gpt-backup.before': table.backup,
             'gpt-primary.after': primary, 'gpt-backup.after': backup}
    for name, data in files.items():
        (out / name).write_bytes(data)
    backup_lba = info['total'] - 1 - table.h['blocks']
    record = dict(identity=info, layout=layout, primary_lba=0, primary_blocks=len(primary) // SECTOR,
                  backup_lba=backup_lba, backup_blocks=len(backup) // SECTOR,
                  sha256={k: hashlib.sha256(v).hexdigest() for k, v in files.items()})
    (out / 'plan.json').write_text(json.dumps(record, indent=2) + '\n')
    print(f"{info['device']} serial {info['serial']}, {info['disk']} {info['total']} x {SECTOR} bytes; userdata {info['userdata']}; "
          f'/data and /metadata not mounted')
    show(table, layout)
    print(f'Saved {out}/ (keep gpt-*.before: they restore the original table)')
    if args.command == 'plan':
        return

    phrase = f"wipe userdata {info['serial']}"
    print(f'\nThis rewrites the GPT on {EXPECT_DISK}. Android data on userdata will be erased by the format that follows.')
    if input(f'Type exactly "{phrase}" to continue: ').strip() != phrase:
        die('not confirmed; nothing written')
    # Backup first, then primary (UEFI order), each read back.
    write_region(phone, out / 'gpt-backup.after', backup_lba, len(backup) // SECTOR, backup)
    write_region(phone, out / 'gpt-primary.after', 0, len(primary) // SECTOR, primary)
    check = gptmod.read_gpt(phone.read, SECTOR, info['total'])
    if not any(e['name'] == 'unixnu' for e in check.entries):
        die('re-read GPT has no unixnu entry')
    print('\nGPT written and verified. Next, in this order:')
    print('  1. adb reboot recovery   (do NOT boot Android yet)')
    print('  2. Factory reset > Format data / factory reset, confirm')
    print('  3. Reboot system, set up crDroid, then run tools/salami-collect.sh again')


if __name__ == '__main__':
    main()
