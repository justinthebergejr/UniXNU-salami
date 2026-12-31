// SPDX-License-Identifier: MIT
// Explicit temporary bring-up policy for an unavailable watchdog backend.
// Runs after writable scratch Data mounts, before the unchanged launchd exec.
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/sysproto.h>
#include <sys/fcntl.h>
#include <sys/stat.h>
#include <pexpert/pexpert.h>

static const char policy_head[] =
 "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
 "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
 "<plist version=\"1.0\"><dict>";
static const char policy_watchdogd[]="<key>com.apple.watchdogd</key><true/>";
// Bring-up isolation: hardware stacks show identityservicesd, contextstored and locationd in a
// cycle of synchronous XPC waits. A disabled job makes its Mach service lookups fail instead of hang.
// sheng-disable-jobs=<label>[,<label>...] (restricted label characters, bounded length).
static const char policy_tail[]="</dict></plist>\n";
// sheng-lite=1: jobs that only reach for the network, iCloud or the photo library and have nothing to do on this tablet (no radios, no accounts),
// all of which start at the first boot of a fresh Data and compete with SpringBoard for the CPU and for memory. The first three are the
// cycle of synchronous XPC waits the isolation work found. Labels are the ones in the target's own LaunchDaemons.
static const char lite_jobs[]=
 "com.apple.identityservicesd,com.apple.locationd,com.apple.CommCenter,"
 "com.apple.photoanalysisd,com.apple.mediaanalysisd,com.apple.mediastream.mstreamd,com.apple.icloud.searchpartyd,"
 "com.apple.findmy.findmybeaconingd,com.apple.familycircled,com.apple.financed,com.apple.softwareupdateservicesd,"
 "com.apple.ndoagent,com.apple.biomesyncd,com.apple.email.maild,com.apple.amsengagementd,com.apple.adid,com.apple.eyereliefd,"
 // Crash or respawn loops seen on hardware (int-176): fairplayd.A2 is KeepAlive and exits at once (22 launches in 6 minutes), passd crashes,
 // obliteration is a data-wipe daemon with nothing to do here. iconservicesagent also dies in CI::GLContext::init, but disabling it leaves
 // the icons missing (seen on hardware), so the usual lite policy keeps it enabled. coreduetd keeps one thread above 50 % of a core for the whole boot
 // (the kernel's "burning CPU" report in i480 to i556), holding a big core and the P domain at its top clock.
 // iPhone17,2 runs the same daemon as fairplayd.H2 (aston iOS boot 7: relaunched every 10 s, the launchd throttle, and Freeform's main
 // thread blocked on its com.apple.fairplayd.versioned service "throttled by launchd" until the app watchdog killed it).
 // lskdd needs Apple's security processor: it exits with 92 every 1.1 s, and mediaplaybackd waits on it until its 10 s watchdog ends every
 // video (phone log 2026-12-28 23:12; UniXNU-fuxi found the same). Off, the lookup fails at once. sheng-lskdd=1 leaves it on.
 "com.apple.lskdd,"
 "com.apple.fairplayd.A2,com.apple.fairplayd.H2,com.apple.passd,com.apple.mobile.obliteration,com.apple.coreduetd,"
 // Advice and statistics services with nothing to advise on here (untagged-3f2bd680: PerfPowerServices alone held 1.8 of 7 CPUs while it
 // wrote its power database, BackgroundShortcutRunner 0.3 to 0.5 all boot, duetexpertd 0.17 in Safari). Temporarily disabled to measure.
 "com.apple.PerfPowerServices,com.apple.PerfPowerServicesExtended,com.apple.perfpowermetricd,com.apple.siriinferenced,"
 "com.apple.siriknowledged,com.apple.siriactionsd,com.apple.duetexpertd,com.apple.modelcatalogd";
// The board's always-on switches (pexpert/gen/bootargs.c reads them after the command line, which wins), so the boot loader's line,
// at most 1000 bytes, carries only what changes between images: the staged system apps' view over /Applications (their icons), the
// data-protection class kept on the unencrypted Data volume (PosterBoard's wallpaper store), and the camera daemon off (no camera:
// it held a GPU client and wrote denied trace files every 5 s). The scheduler hygiene checks of a development kernel trace instead
// of panicking, as a shipping (release) kernel has none: an interrupts-off window of 786 us in a work queue thread's priority change
// panicked the board (untagged-203fd45bf).
// salami: sheng-aks-sls=3 reports MobileKeyBag's "no passcode" lock state, as the reference board's command line does (aks-sls=3).
// Without it lockdownd refuses to pair over USB even after Trust is tapped (idevicepair: "the user denied the trust dialog",
// 2026-12-04); here because the boot line is at its 1000-byte limit.
// sheng-audio=17: the DSP playback path with salami's TFA9873 speaker amplifiers (AudioProbe.cpp bit 16, sheng-audio-tfa=1,
// SalamiTfa9873.c), silent at boot; both speakers played the bit-2 test tone (sheng-audio=19) on 2026-12-14. The audio server plug-in
// stays off (board.toml audio_tool), so iOS's own sounds do not reach it yet. Boot menu: "no speaker amps" (sheng-audio-tfa=0), "no
// audio" (sheng-audio=0).
// sheng-gpu-dcvs-min=4 (401 MHz floor instead of 220) and sheng-gpu-dcvs-boost-ms=1000 (the top level for 1 s after a touch, the
// reference board's value, so a fling's momentum is drawn fast too): salami drew about 17 frames a second under a finger (diag 2026-12-04).
// sheng-backlight=2: panel brightness by DCS 0x51 through DSI0 (AstonPanel.cpp, salami's AMB670YF07 levels).
// sheng-wifi-join=1: the signal values and requests wifid's auto-join needs (WifiSignal.h).
// sheng-audio-hal=3: iOS's own sound through kernel IOAudio2Devices (NativeIOA2Audio, AudioProbe.cpp), 12 dB down; 0 = off.
// On by default in their drivers: sheng-slider, sheng-haptics, sheng-flash, sheng-keep-os, sheng-icons=3 (0, or 1 for the icons = off).
// sheng-ios-haptics (default 1): the motor declared to iOS, for apps and ringtones. sheng-ui-haptics (default 1): SpringBoard's own taps. sheng-arm64-apps (default 1): normal arm64 apps (salami-arm64-apps.patch).
// sheng-render-va (default 1): backboardd gets the extended address space (salami-render-server-va.patch).
// text-fixup0: Core Audio's 24 MHz tick rate (the double 24000000.0, all its tick arithmetic) becomes this phone's 19.2 MHz. With 24 MHz every
// sound began 20% off and Core Audio dropped buffers for two seconds while its clock filter came round (phone log 2026-12-29).
// AudioProbe.cpp reads the same argument and then reports real time; text-fixup0=off is the old clock with the old catch-up curve.
// text-fixup1: Swift's Task.sleep turns its end time into ticks of 24 MHz, so on 19.2 MHz a wait ended late by a quarter of the time since the
// start: never, for the user (Salami Test 2026-12-30). ns * 3 / 125 becomes ns * 12 / 625 in _swift_dispatchEnqueueWithDeadline. libdispatch has
// the same constant but asks the kernel for the rate first. text-fixup1=off is the old code; scripts/check-swift-clock-host.py runs the new one.
// sheng-membw (default 1, CpuFreqProbe.cpp): asks for faster main memory while the phone works, 0 nothing. sheng-prime-core (default 1): threads prefer the X3 when it is idle. block-pool (default 1): BlockPool.h.
// sheng-product-id (default 1): /product product-id (board.toml), which VirtualAudio needs for the haptics device; 0 removes it.
// sheng-touch-smooth (default 1): touch read on its interrupt, without outdated movement (TouchPacing.h); 0 = polled every 8 ms, as before.
// sheng-ios-taps (default 1): iOS's short pulses are the motor's own taps (QcomPmicHapticsActuator.h); 0 streams them, and SpringBoard's come from AppSync.
// sheng-cpufreq-pfloor-pct=50, -hispeed-pct=100: the reference board's governor (CpuFreqProbe.cpp), with its default 1 s touch boost
// and frame floor since board.toml no longer shortens them: SpringBoard stalled 0.2 to 0.5 s at a time (phone log 2026-12-28).
// sheng-rtc=1: the wall time at boot from the PMK8550 counter and the offset saved on Data (SalamiClock.c).
// sheng-bt-audio=1: the stock Bluetooth audio plug-in (salami-speed-and-bt-audio.patch); without it AirPods pair but stay silent.
// appsync=1: the AppSync overlay (board.toml payload.runtime appsync), for backboardd's physical brightness control.
char PE_builtin_boot_args[]="appsync=1 sheng-backlight=2 sheng-gpu-dcvs-min=4 sheng-gpu-dcvs-boost-ms=1000 sheng-aks-sls=3 sheng-wifi-scan=1 sheng-wifi-join=1 sheng-audio=17 sheng-audio-tfa=1 sheng-audio-hal=3 sheng-bt-audio=1 sheng-rtc=1 text-fixup0=dyld_shared_cache_arm64e.38,191c3d8,0000000060e37641,00000000804f7241 text-fixup1=dyld_shared_cache_arm64e.01,181fd84,e9ce97d2e953a3f2e9a5dbf289c4e0f2,294e805208f57ed31509c99a88ffff17 sheng-cpufreq-pfloor-pct=50 sheng-cpufreq-hispeed-pct=100 owner-staged-apps=1 owner-dataprotect=1 sheng-disable-jobs=com.apple.cameracaptured sched_preemption_disable_debug_mode=1 interrupt-masked-debug-mode=1";
// salami-safe=1 (boot menu "without the new features"): these come before the line above (salami-safe-args.patch).
char PE_safe_boot_args[]="sheng-audio-hal=0 sheng-bt-audio=0 sheng-audio-lag=1440 sheng-haptics=0 sheng-slider=0 sheng-flash=0 sheng-keep-os=0 sheng-icons=1 sheng-shortcuts=0 sheng-ui-haptics=0 sheng-ios-haptics=0 sheng-product-id=0 text-fixup0=off text-fixup1=off sheng-membw=0 sheng-prime-core=0 block-pool=0 sheng-lskdd=1 sheng-arm64-apps=0 sheng-gallery=0 sheng-render-va=0 sheng-cpufreq-boost-ms=300 sheng-cpufreq-frame-ms=0 sheng-cpufreq-pfloor-pct=0 sheng-cpufreq-hispeed-pct=60";
static char policy[2048],jobs[200];
volatile int sheng_watchdog_policy_status=-1;

// sheng-setup=1 or data-reset=2 (the install entry's "show Hello" choice): remove Setup's completion flags once, so this boot shows the Hello page.
// iPadOS writes them again when Setup finishes, so later boots do not show it. Absent files are fine.
static int sheng_boot_setup_reset(proc_t p,uint64_t scratch) {
 static const char *const files[]={
  "/private/var/mobile/Library/Preferences/com.apple.purplebuddy.plist",
  "/private/var/mobile/Library/Preferences/com.apple.purplebuddy.notbackedup.plist"};
 for(unsigned i=0;i<sizeof(files)/sizeof(files[0]);++i) {
  int32_t result=0;
  int error=copyout(files[i],scratch,strlen(files[i])+1);
  if(error)return error;
  struct unlink_args rm={.path=scratch};
  error=unlink(p,&rm,&result);
  if(error && error!=ENOENT)return error;
 }
 return 0;
}

// sheng-shortcuts (default 1; 0 = off as before): keep siriactionsd, the owner of com.apple.siri.VoiceShortcuts.xpc. Without it every
// control that opens an app (Camera, Calculator, Apple TV Remote) dies in WidgetKit, "Can't create CHSIntentReference from
// LaunchAppIntent" (syslog and 53 crash reports, 2026-12-28), so Control Center and the lock screen have no picture for its button.
static int shortcuts_on;
// sheng-gallery (default 1; 0 = off as before): keep duetexpertd ("Proactive"), which gives PosterBoard the gallery of the lock screen's
// add button. Without it the gallery configuration is nil and the page loads forever (phone log 2026-12-28).
static int gallery_on;
static int lskdd_on;

// One comma-separated label at *c into the policy as a disabled key; advances *c past it.
static int append_job(const char **cursor,int store_test) {
 const char *c=*cursor,*e=c;while(*e && *e!=',')++e;
 size_t length=(size_t)(e-c);
 *cursor=*e?e+1:e;
 if(store_test) {
  static const char *const stock_store_jobs[]={"com.apple.fairplayd.H2","com.apple.adid"};
  for(unsigned i=0;i<sizeof(stock_store_jobs)/sizeof(stock_store_jobs[0]);++i)
   if(length==strlen(stock_store_jobs[i])&&!memcmp(c,stock_store_jobs[i],length))return 0;
 }
 if(shortcuts_on) {
  static const char shortcuts_job[]="com.apple.siriactionsd";
  if(length==sizeof(shortcuts_job)-1&&!memcmp(c,shortcuts_job,length))return 0;
 }
 if(gallery_on) {
  static const char gallery_job[]="com.apple.duetexpertd";
  if(length==sizeof(gallery_job)-1&&!memcmp(c,gallery_job,length))return 0;
 }
 if(lskdd_on) {
  static const char lskdd_job[]="com.apple.lskdd";
  if(length==sizeof(lskdd_job)-1&&!memcmp(c,lskdd_job,length))return 0;
 }
 if(e>c) {
  if(strlcat(policy,"<key>",sizeof(policy))>=sizeof(policy))return EINVAL;
  size_t at=strlen(policy);if(at+length+1>=sizeof(policy))return EINVAL;
  memcpy(policy+at,c,length);policy[at+length]=0;
  if(strlcat(policy,"</key><true/>",sizeof(policy))>=sizeof(policy))return EINVAL;
 }
 return 0;
}

extern void salami_clock_start(void) __attribute__((weak_import));
int sheng_boot_watchdog_policy(void *process, uint64_t scratch) {
 proc_t p=process;
 int enabled=0,error=0,fd=-1;int32_t result=0;
 PE_parse_boot_argn("sheng-disable-watchdogd",&enabled,sizeof(enabled));
 if(!PE_parse_boot_argn("sheng-disable-jobs",jobs,sizeof(jobs)))jobs[0]=0;jobs[sizeof(jobs)-1]=0;
 int lite=0;PE_parse_boot_argn("sheng-lite",&lite,sizeof(lite));if(lite!=1 && lite!=2)lite=0;
 int store=0;PE_parse_boot_argn("sheng-store",&store,sizeof(store));
 if(enabled!=1)enabled=0;
 for(const char *c=jobs;*c;++c)if(!((*c>='a'&&*c<='z')||(*c>='A'&&*c<='Z')||(*c>='0'&&*c<='9')||*c=='.'||*c=='-'||*c==','))return EINVAL;
 int setup=0,reset=0;
 PE_parse_boot_argn("sheng-setup",&setup,sizeof(setup));
 // 2 = erase Data and show the Hello page; 1 = erase Data, Setup stays skipped. RamBlock (UniXNU 47ec6a5 and later) reads data-reset;
 // the former sheng-data-reset is still honoured here.
 if(!PE_parse_boot_argn("data-reset",&reset,sizeof(reset)))PE_parse_boot_argn("sheng-data-reset",&reset,sizeof(reset));
 if(reset==2)setup=1;
 if(setup==1 && (error=sheng_boot_setup_reset(p,scratch))) {
  sheng_watchdog_policy_status=error;
  printf("sheng setup flags reset failed: %d\n",error);
  return error;
 }
 if(setup==1)printf("sheng setup flags reset: Hello page on this boot\n");
 // The wall time from the PMIC before any process reads it (SalamiClock.c, sheng-rtc=1). It never fails the boot.
 if(&salami_clock_start)salami_clock_start();
 if(!enabled && !jobs[0] && !lite)return 0;
 policy[0]=0;strlcat(policy,policy_head,sizeof(policy));
 if(enabled)strlcat(policy,policy_watchdogd,sizeof(policy));
 // The store menu restores the two stock jobs. Explicit disable labels still take precedence.
 int shortcuts=1;PE_parse_boot_argn("sheng-shortcuts",&shortcuts,sizeof(shortcuts));
 shortcuts_on=shortcuts!=0;
 int gallery=1;PE_parse_boot_argn("sheng-gallery",&gallery,sizeof(gallery));
 gallery_on=gallery!=0;
 int lskdd=0;PE_parse_boot_argn("sheng-lskdd",&lskdd,sizeof(lskdd));
 lskdd_on=lskdd!=0;
 if(lite)for(const char *c=lite_jobs;*c;) {if((error=append_job(&c,store==1)))return error;}
 shortcuts_on=gallery_on=lskdd_on=0;
 if(lite==2) {
  const char *icon_agent="com.apple.iconservices.iconservicesagent";
  if((error=append_job(&icon_agent,0)))return error;
 }
 for(const char *c=jobs;*c;) {if((error=append_job(&c,0)))return error;}
 strlcat(policy,policy_tail,sizeof(policy));
 const char *directory="/private/var/db/com.apple.xpc.launchd";
 const char *path="/private/var/db/com.apple.xpc.launchd/disabled.plist";
 if((error=copyout(directory,scratch,strlen(directory)+1)))goto done;
 struct mkdir_args md={.path=scratch,.mode=0755};
 error=mkdir(p,&md,&result);
 if(error && error!=EEXIST)goto done;
 if((error=copyout(path,scratch,strlen(path)+1)))goto done;
 // With persistent Data the previous boot's file is there: this policy is rewritten in place on every boot (it must follow the
 // boot arguments). Symlinks are still refused (O_NOFOLLOW) and the fstat check below insists on a root-owned regular file.
 struct open_args op={.path=scratch,.flags=O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW,.mode=0644};
 if((error=open(p,&op,&result)))goto done;
 fd=result;
 // The scratch page keeps the cache-mount environment slots at +0x400, so the policy (the lite list makes it longer than 0x200 bytes) goes
 // out in pieces through the 0x200 bytes at +0x200.
 for(size_t sent=0,total=strlen(policy);sent<total;) {
  size_t piece=total-sent<0x1f0?total-sent:0x1f0;
  if((error=copyout(policy+sent,scratch+0x200,piece)))goto done;
  struct write_args wr={.fd=fd,.cbuf=scratch+0x200,.nbyte=piece};
  user_ssize_t written=0;
  if((error=write(p,&wr,&written)))goto done;
  if(written!=(user_ssize_t)piece){error=EIO;goto done;}
  sent+=piece;
 }
 struct fchown_args owner={.fd=fd,.uid=0,.gid=0};
 if((error=fchown(p,&owner,&result)))goto done;
 struct fchmod_args mode={.fd=fd,.mode=0644};
 if((error=fchmod(p,&mode,&result)))goto done;
 struct fsync_args sync={.fd=fd};
 if((error=fsync(p,&sync,&result)))goto done;
 // Preserve the cache-mount environment slots at +0x400, +0x500, +0x600.
 struct fstat64_args sa={.fd=fd,.ub=scratch+0x800};struct stat64 st={0};
 if((error=sys_fstat64(p,&sa,&result)) || (error=copyin(sa.ub,&st,sizeof(st))))goto done;
 if(st.st_uid!=0 || st.st_gid!=0 || !S_ISREG(st.st_mode) || (st.st_mode&0777)!=0644 || st.st_size!=(off_t)(strlen(policy)))error=EINVAL;
 done:
 if(fd>=0){struct close_args cl={.fd=fd};int e=sys_close(p,&cl,&result);if(!error)error=e;}
 // A real empty migration marker selects the qualified modern override loader.
 if(!error) {
  const char *marker="/private/var/db/com.apple.xpc.launchd/disabled.migrated";
  error=copyout(marker,scratch,strlen(marker)+1);
  if(!error) {
   struct open_args mark={.path=scratch,.flags=O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,.mode=0644};
   error=open(p,&mark,&result);
   if(!error){struct close_args cl={.fd=result};error=sys_close(p,&cl,&result);}
   else if(error==EEXIST)error=0;
  }
 }
 sheng_watchdog_policy_status=error;
 if(lite==2 && !error)printf("sheng launch policy: disabled com.apple.iconservices.iconservicesagent\n");
 printf("sheng bring-up watchdogd launch policy: %d (hardware watchdog not implemented)\n",error);
 return error;
}
