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
 const bool ok=gSurfaceImportsMade==kFrames && gReleasedInTime+4>=kFrames;
 puts(ok?"PASS":"FAIL");return !ok;
}
