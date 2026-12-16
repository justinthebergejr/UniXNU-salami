// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// salami-store-stub: the placeholder daemon for the App Store shim overlay (docs/appstore-port.md, milestone 1). It proves the
// store_tool pipeline — a daemon staged into the GPU addon and registered in the merged launchd cache runs on boot — before the real
// sapd/Mescal shim (milestone 2) takes this slot.
//
// Self-gates on the sheng-store boot argument, because the merged launchd cache is always mounted (gpu-addon=1) so the job is always
// registered. Its launchd plist uses KeepAlive{SuccessfulExit=false}: a clean exit(0) when disabled is not respawned; when enabled it
// stays up. Logs one line either way (tag "salami-store-stub") so a boot is visible in the syslog.

#include <os/log.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <sys/sysctl.h>
#include <syslog.h>
#include <unistd.h>

// true only when the boot line (or a built-in argument) carries sheng-store=1. Read from kern.bootargs; this daemon runs as root
// outside every sandbox profile (the owner LaunchDaemons overlay), so the sysctl is readable. On any failure, treat as disabled.
static bool store_enabled(void)
{
	char args[4096] = {0};
	size_t length = sizeof(args) - 1;
	if (sysctlbyname("kern.bootargs", args, &length, NULL, 0) != 0)
		return false;
	const char *at = strstr(args, "sheng-store=");
	return at && at[sizeof("sheng-store=") - 1] == '1';
}

int main(void)
{
	bool enabled = store_enabled();
	os_log(OS_LOG_DEFAULT, "salami-store-stub: reached, sheng-store=%d", enabled);
	syslog(LOG_NOTICE, "salami-store-stub: reached, sheng-store=%d", enabled);
	if (!enabled)
		return 0;  // not respawned (KeepAlive SuccessfulExit=false)
	// Enabled: stay resident so launchd shows the job running and milestone 1 is confirmed. The real daemon replaces this.
	for (;;)
		pause();
}
