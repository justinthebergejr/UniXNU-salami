// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// salami-keyboard-fix: a launchd job that runs once per boot as mobile and sets an empty "Offline Dictation Status" in
// com.apple.assistant.support when there is none. assistantd writes that preference once its speech assets resolve, which they do not
// here; without it every dictation availability query announces a change, and the keyboard queries again and rebuilds itself, in a loop
// (docs/known-issues.md #3; cause found by the Nothing Phone 3a port, rootstockos/UniXNU 1f3f2a8, which puts it in the Data seed). Set
// here, it also reaches a Data volume that is already in use. sheng-keyboard-fix=0 on the boot line skips it.

#include <CoreFoundation/CoreFoundation.h>
#include <os/log.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

int main(void)
{
	char args[4096] = {0};
	size_t length = sizeof(args) - 1;
	if (sysctlbyname("kern.bootargs", args, &length, NULL, 0) == 0 && strstr(args, "sheng-keyboard-fix=0")) {
		os_log_error(OS_LOG_DEFAULT, "salami-keyboard-fix: off");
		return 0;
	}
	const CFStringRef key = CFSTR("Offline Dictation Status"), domain = CFSTR("com.apple.assistant.support");
	CFPropertyListRef old = CFPreferencesCopyValue(key, domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
	if (old) {
		os_log_error(OS_LOG_DEFAULT, "salami-keyboard-fix: already set");
		CFRelease(old);
		return 0;
	}
	CFDictionaryRef none = CFDictionaryCreate(NULL, NULL, NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	// launchd starts this early: the preferences daemon or the user's volume may need a few seconds more.
	Boolean stored = false;
	for (int tries = 0; tries < 10 && !stored; ++tries) {
		if (tries) sleep(3);
		CFPreferencesSetValue(key, none, domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
		stored = CFPreferencesSynchronize(domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
	}
	CFRelease(none);
	old = CFPreferencesCopyValue(key, domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
	os_log_error(OS_LOG_DEFAULT, "salami-keyboard-fix: set, stored %d, reads back %d", stored, old != NULL);
	if (old) CFRelease(old);
	return 0;
}
