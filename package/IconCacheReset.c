// SPDX-License-Identifier: BSD-2-Clause-Patent
// Drops iconservicesagent's rendered icon store once per generation, then stops the agent, which starts again with an empty store.
// From UniXNU-asteroids (rootstockos contributors), package/IconCacheReset.c; the boot argument handling is salami's.
//
// The store keeps failed renders over reboots. While Core Image had no Metal in the agent (sheng-icons, salami-icon-environment.patch)
// every SF Symbol came out empty, and those results would stay on the phone after the fix.
//
//     unixnu-icon-cache-reset GENERATION      (launchd job org.unixnu.icon-cache.reset, once per boot)
//
// The stored generation is GENERATION-<sheng-icons>, so changing the renderer in the boot menu also starts from an empty store, and
// going on with the same one never clears it. sheng-icon-reset=1 (boot menu "redraw all icons") clears it on that boot regardless.
#include <errno.h>
#include <fcntl.h>
#include <fts.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <syslog.h>
#include <unistd.h>

static const char kStore[] =
    "/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.lsd.iconscache/Library/Caches/com.apple.IconsCache";
static const char kStateDir[] = "/private/var/db/unixnu";
static const char kMarker[] = "/private/var/db/unixnu/icon-cache-generation";

// Removes everything below the store directory; the directory itself stays (the agent creates its store inside it).
static int clear_store(unsigned *removed) {
    char *paths[] = {(char *)kStore, NULL};
    FTS *fts = fts_open(paths, FTS_PHYSICAL | FTS_NOCHDIR | FTS_XDEV, NULL);
    if (!fts) return errno == ENOENT ? 0 : -1;
    int failures = 0;
    for (FTSENT *e; (e = fts_read(fts));) {
        if (e->fts_level == 0) continue;
        switch (e->fts_info) {
        case FTS_DP:
            if (rmdir(e->fts_accpath) == 0) ++*removed; else ++failures;
            break;
        case FTS_D:
            break;
        case FTS_DNR: case FTS_ERR: case FTS_NS:
            ++failures;
            break;
        default:
            if (unlink(e->fts_accpath) == 0) ++*removed; else ++failures;
        }
    }
    fts_close(fts);
    return failures ? -1 : 0;
}

static unsigned stop_agent(void) {
    int mib[3] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL};
    size_t size = 0;
    if (sysctl(mib, 3, NULL, &size, NULL, 0) != 0) return 0;
    size += size / 4;
    struct kinfo_proc *procs = malloc(size);
    if (!procs || sysctl(mib, 3, procs, &size, NULL, 0) != 0) {free(procs); return 0;}
    unsigned stopped = 0;
    for (size_t i = 0; i < size / sizeof *procs; ++i)
        if (!strcmp(procs[i].kp_proc.p_comm, "iconservicesagent") && kill(procs[i].kp_proc.p_pid, SIGTERM) == 0) ++stopped;
    free(procs);
    return stopped;
}

// The renderer the kernel gives the agent (sheng_icon_renderer of BootWatchdogPolicy.c and salami-icon-environment.patch): sheng-icons when the
// boot line has it, 1 with salami-safe=1, else the built-in 3.
unsigned icon_renderer(const char *line);
// The value of a numeric boot argument, or fallback.
static unsigned boot_number(const char *line, const char *name, unsigned fallback) {
    const size_t n = strlen(name);
    for (const char *p = line; (p = strstr(p, name)); p += n)
        if ((p == line || p[-1] == ' ') && p[n] == '=' && p[n + 1] >= '0' && p[n + 1] <= '9') return (unsigned)strtoul(p + n + 1, NULL, 0);
    return fallback;
}

unsigned icon_renderer(const char *line) {
    return boot_number(line, "sheng-icons", boot_number(line, "salami-safe", 0) == 1 ? 1 : 3);
}

#ifndef ICON_CACHE_RESET_TEST
int main(int argc, char **argv) {
    if (argc != 2 || !argv[1][0] || strlen(argv[1]) > 48) return 64;
    char line[1024] = {0}, generation[72];
    size_t length = sizeof line - 1;
    if (sysctlbyname("kern.bootargs", line, &length, NULL, 0) != 0) line[0] = 0;
    snprintf(generation, sizeof generation, "%s-%u", argv[1], icon_renderer(line));
    const int forced = boot_number(line, "sheng-icon-reset", 0) == 1;
    char current[80] = {0};
    int fd = open(kMarker, O_RDONLY);
    if (fd >= 0) {
        ssize_t n = read(fd, current, sizeof current - 1);
        close(fd);
        if (n > 0 && current[n - 1] == '\n') current[n - 1] = 0;
        if (!forced && !strcmp(current, generation)) return 0;
    }
    unsigned removed = 0;
    const int cleared = clear_store(&removed);
    const unsigned stopped = stop_agent();
    syslog(LOG_NOTICE, "unixnu icon cache: generation %s (was %s)%s: removed %u entries%s, stopped %u agent(s)", generation,
           current[0] ? current : "none", forced ? ", asked for" : "", removed, cleared ? " with failures" : "", stopped);
    if (cleared) return 1;
    mkdir(kStateDir, 0755);
    char temp[sizeof kMarker + 8];
    snprintf(temp, sizeof temp, "%s.new", kMarker);
    fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return 1;
    dprintf(fd, "%s\n", generation);
    close(fd);
    return rename(temp, kMarker) == 0 ? 0 : 1;
}
#endif
