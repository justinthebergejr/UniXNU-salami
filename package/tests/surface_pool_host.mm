// The frontend's own import table (taken from NativeBridgeMetalFrontend.mm by scripts/check-surface-pool-host.py) under video: each frame is
// a new two-plane IOSurface, imported once per plane on a thread that has no autorelease pool, as a render thread may be. Every frame but the
// last few must be let go; before 0007-release-video-frames.patch none was.
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurfaceRef.h>
#include <atomic>
#include <mach/mach.h>
#include <mutex>
#include <os/log.h>
#include <pthread.h>
#include <vector>
struct NmbBuffer {void (*release)(void *,void *,uint64_t);void *context;};
static void *gDevice;static const bool gCountsSurfaceUse=true;
static bool surfaceUseByCommand() {return true;}
static std::atomic<int64_t> gSurfaceTexturesLive,gSurfaceUses;
static std::atomic<uint64_t> gSurfaceImportsMade,gSurfaceImportsReleased;
enum {MTLResourceStorageModeShared=0};
#define NBLOG(...) NSLog(__VA_ARGS__)
static NSString *lastError() {return @"?";}
static bool nmb_device_release_kept_memory(void *) {return true;}
static NmbBuffer *nmb_buffer_new_no_copy_releasing(void *,void *,size_t,int,void (*release)(void *,void *,uint64_t),void *context) {return new NmbBuffer{release,context};}
static void releaseSurface(void *context,void *,uint64_t) {gSurfaceImportsReleased++;CFRelease((IOSurfaceRef)context);}
@interface NBBuffer:NSObject
@property(nonatomic) NmbBuffer *handle;
@property(nonatomic) int options;
@property(nonatomic) IOSurfaceRef importedSurface;
@end
@implementation NBBuffer
- (void)dealloc {_handle->release(_handle->context,nullptr,0);delete _handle;}
@end
// The pace line (NBPaceSwap) reads this clock and logs every ten seconds; its text is caught here.
static uint64_t gNow=1000;static uint64_t nowUs() {return gNow;}
static unsigned gPaceLines,gPaceFrames,gPaceFailed,gPaceBins[5];
#undef os_log
#define os_log(log,format,...) paceLine(format,##__VA_ARGS__)
template<class... A> static void paceLine(const char *format,A... values) {
 char text[512];
 #pragma clang diagnostic push
 #pragma clang diagnostic ignored "-Wformat-security"
 snprintf(text,sizeof text,format,values...);
 #pragma clang diagnostic pop
 unsigned long long mean,longest;
 if(sscanf(text,"NativeAdrenoMetal pace: %u frames, %u failed, copy mean %llu us longest %llu us, under 2/4/8/16.7 ms and longer %u/%u/%u/%u/%u",
   &gPaceFrames,&gPaceFailed,&mean,&longest,gPaceBins,gPaceBins+1,gPaceBins+2,gPaceBins+3,gPaceBins+4)==9)gPaceLines++;
}
#include "frontend-imports.inc"
static constexpr int kFrames=200;
static uint64_t gReleasedInTime;   // before the thread ends, which empties its implicit pool
static void *play(void *) {
 for(int i=0;i<kFrames;i++) {
  IOSurfaceRef frame;
  @autoreleasepool {
   frame=IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@64,(id)kIOSurfaceHeight:@64,(id)kIOSurfaceBytesPerElement:@4,
                                                     (id)kIOSurfaceBytesPerRow:@256,(id)kIOSurfaceAllocSize:@16384});
  }
  for(int plane=0;plane<2;plane++) {
   NBBuffer *buffer=surfaceBuffer(frame,IOSurfaceGetBaseAddress(frame),16384);
   if(!buffer)abort();
  }
  CFRelease(frame);native_bridge_metal_trim_surface_imports();
 }
 gReleasedInTime=gSurfaceImportsReleased;
 printf("%d frames: %llu imports made, %llu released\n",kFrames,gSurfaceImportsMade.load(),gSurfaceImportsReleased.load());
 return nullptr;
}
int main() {
 pthread_t thread;pthread_create(&thread,nullptr,play,nullptr);pthread_join(thread,nullptr);
 (void)logSurfaceMemory;
 // 1201 frames 16.667 ms apart, a tenth slow and one failed: two lines in 20 s, the second with the frames after the first only.
 for(int i=0;i<=1200;i++){NBPaceSwap(i%10?1000:9000,i!=900);gNow+=16667;}
 const bool pace=gPaceLines==2 && gPaceFrames==600 && gPaceFailed==1 && gPaceBins[0]==540 && gPaceBins[3]==60;
 printf("pace: %u lines, last %u frames, %u failed, %u fast, %u slow\n",gPaceLines,gPaceFrames,gPaceFailed,gPaceBins[0],gPaceBins[3]);
 const bool ok=gSurfaceImportsMade==kFrames && gReleasedInTime+4>=kFrames && pace;
 puts(ok?"PASS":"FAIL");return !ok;
}
