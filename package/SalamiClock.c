// SPDX-License-Identifier: MIT
// salami's real-time clock (sheng-rtc=1, built in; sheng-rtc=0 leaves the clock alone). Before launchd starts, the wall time is set from
// the PMK8550's seconds counter plus the offset in /private/var/db/salami-rtc-offset; afterwards a thread looks every 30 s and rewrites
// the offset once something has set the clock. The first boot has no offset yet: it starts at the fixed date until the network sets it.
// The PMIC is only read, through the arbiter's observer channel of the RTC peripheral.
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/fcntl.h>
#include <sys/vnode.h>
#include <sys/vnode_if.h>
#include <sys/uio.h>
#include <sys/mount.h>
#include <sys/kernel.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include "BootResetCore.h"
#include "SalamiClockCore.h"

enum {SpmiCore = 0xc400000, SpmiCoreSize = 0x3000, SpmiObsrvr = 0xc440000, SpmiCnfg = 0xc42d000, SpmiCnfgSize = 0x4000, RtcPpid = 0x061};
#define OFFSET_PATH "/private/var/db/salami-rtc-offset"

extern vm_offset_t ml_io_map_unmappable(vm_offset_t phys_addr, vm_size_t size, uint32_t flags);
static struct br_arbiter arbiter;
static struct br_found found;
static volatile uint32_t *observer;
static int64_t baseline;

// The mappings are kept: the thread reads the counter for the whole boot.
static int open_rtc(void) {
  arbiter.ee = 0;
  arbiter.core = (volatile uint32_t *)ml_io_map_unmappable(SpmiCore, SpmiCoreSize, 7);
  arbiter.cnfg = (volatile uint32_t *)ml_io_map_unmappable(SpmiCnfg, SpmiCnfgSize, 7);
  if (!arbiter.core || !arbiter.cnfg) return 1;
  if (br_find_ppid(&arbiter, RtcPpid, &found)) return 2;
  const uint64_t size = ((uint64_t)BR_OBS_APID_STRIDE * ((uint64_t)found.apid + 1) + 0xfff) & ~0xfffull;
  observer = (volatile uint32_t *)ml_io_map_unmappable(SpmiObsrvr, (vm_size_t)size, 7);
  return observer ? 0 : 3;
}
// 0 unless two readings in a row agree: BootLog.c's probe reads the same channel once at boot.
static uint32_t read_rtc(void) {
  uint32_t last = 0;
  for (int i = 0; i < 6; ++i) {
    uint32_t seconds = 0;
    if (br_read_rtc(observer, &arbiter, found.apid, &seconds)) seconds = 0;
    if (seconds && last && seconds - last <= 1) return seconds;
    last = seconds;
  }
  return 0;
}
static int64_t wall_time(void) {
  clock_sec_t s;
  clock_usec_t us;
  clock_get_calendar_microtime(&s, &us);
  return (int64_t)s;
}

static int record_io(struct sc_record *r, int save) {
  const vfs_context_t ctx = vfs_context_kernel();
  vnode_t vp = NULLVP;
  int resid = 0;
  const int flags = save ? FWRITE | O_CREAT | O_NOFOLLOW : FREAD | O_NOFOLLOW;
  int error = vnode_open(OFFSET_PATH, flags, 0600, 0, &vp, ctx);
  if (error) return error;
  error = vnode_isreg(vp) ? vn_rdwr(save ? UIO_WRITE : UIO_READ, vp, (caddr_t)r, (int)sizeof *r, 0, UIO_SYSSPACE, IO_NOAUTH,
                                    vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx)) : EFTYPE;
  if (!error && resid) error = EIO;
  if (!error && save) error = VNOP_FSYNC(vp, MNT_WAIT, ctx);
  const int closed = vnode_close(vp, save ? FWRITE : FREAD, ctx);
  return error ? error : closed;
}

static void clock_thread(void *arg, wait_result_t wait) {
  (void)arg; (void)wait;
  static int channel;
  for (unsigned saves = 0;;) {
    tsleep(&channel, PWAIT, "salamiclock", 30 * hz);
    const uint32_t rtc = read_rtc();
    struct sc_record r;
    const int64_t before = baseline;
    if (!sc_should_save(&baseline, wall_time(), rtc, &r)) continue;
    const int error = record_io(&r, 1);
    printf("[rtc] clock was set: offset %lld saved at count %u, error %d\n", (long long)r.offset, rtc, error);
    if (error) baseline = before;            // try again
    if (++saves >= 64) return;               // something keeps moving the clock (or the file cannot be written)
  }
}

// Called from sheng_boot_watchdog_policy: Data is mounted and writable, launchd has not started. Never fails the boot.
void salami_clock_start(void) {
  int enabled = 0;
  if (!PE_parse_boot_argn("sheng-rtc", &enabled, sizeof enabled) || enabled != 1) return;
  const int rc = open_rtc();
  const uint32_t rtc = rc ? 0 : read_rtc();
  if (!rtc) {printf("[rtc] no PMK8550 count: open=%d; the clock is left alone\n", rc); return;}
  struct sc_record r;
  memset(&r, 0, sizeof r);
  const int error = record_io(&r, 0);
  const int64_t wall = error ? 0 : sc_restore(&r, rtc);
  if (wall) clock_set_calendar_microtime((clock_sec_t)wall, 0);
  baseline = wall_time() - (int64_t)rtc;
  printf("[rtc] count %u, saved offset read %d, wall time %lld (%s)\n", rtc, error, (long long)wall_time(), wall ? "restored" : "not set");
  thread_t thread;
  if (kernel_thread_start(clock_thread, NULL, &thread) == KERN_SUCCESS) thread_deallocate(thread);
}
