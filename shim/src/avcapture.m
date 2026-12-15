/* libsnow: the part of AVFoundation's capture API that Chromium uses, implemented on QTKit
 * (Mac OS X 10.6 has QTKit capture but no AVFoundation). QTKit is loaded only on first use.
 * Frames are delivered as SnowSampleBuffer objects; libsnow's CoreMedia functions
 * (CMSampleBufferGetImageBuffer etc.) know how to read them. */
#include "snow.h"
typedef signed char BOOL;
typedef long NSInteger;
typedef unsigned long NSUInteger;
typedef struct { int64_t value; int32_t timescale; uint32_t flags; int64_t epoch; } CMTime;
typedef void *CVImageBufferRef;
typedef void *dispatch_queue_t;
void *CVBufferRetain(void *); void CVBufferRelease(void *);
size_t CVPixelBufferGetWidth(void *); size_t CVPixelBufferGetHeight(void *); uint32_t CVPixelBufferGetPixelFormatType(void *);
void dispatch_retain(void *); void dispatch_release(void *);
void dispatch_async_f(dispatch_queue_t, void *, void (*)(void *));
uint64_t mach_absolute_time(void);
typedef struct { uint32_t numer, denom; } mach_timebase_info_data_t;
int mach_timebase_info(mach_timebase_info_data_t *);
int snprintf(char *, size_t, const char *, ...);

#define nil ((id)0)
#define FOURCC_2VUY 0x32767579u   /* '2vuy' kCVPixelFormatType_422YpCbCr8 */
#define EXPORT_CLASS __attribute__((visibility("default")))

@interface NSObject { Class isa; }
+ (id)alloc; - (id)init; - (id)retain; - (void)release; - (id)autorelease; - (void)dealloc;
+ (Class)class;
@end
/* Selectors we send to Foundation/QTKit objects (declared for the compiler only). */
@interface NSObject (SnowSends)
+ (id)arrayWithObjects:(const id *)o count:(NSUInteger)n;
- (NSUInteger)count; - (id)objectAtIndex:(NSUInteger)i; - (void)addObject:(id)o; - (void)removeObject:(id)o;
- (BOOL)isEqual:(id)o; - (id)objectForKey:(id)k;
+ (id)inputDevicesWithMediaType:(id)t;
- (id)localizedDisplayName; - (id)modelUniqueID;
- (BOOL)open:(id *)err; - (void)close;
- (id)initWithDevice:(id)d;
- (BOOL)addInput:(id)i error:(id *)e; - (BOOL)addOutput:(id)o error:(id *)e;
- (void)setDelegate:(id)d; - (void)setPixelBufferAttributes:(id)a;
- (void)setAutomaticallyDropsLateVideoFrames:(BOOL)b; - (void)setMinimumVideoFrameInterval:(double)t;
- (id)attributeForKey:(id)k; - (unsigned long long)unsignedLongLongValue;
- (id)mutableCopy;
- (void)setObject:(id)o forKey:(id)k;
+ (id)numberWithUnsignedInt:(unsigned int)v;
- (void)captureOutput:(id)o didOutputSampleBuffer:(id)sb fromConnection:(id)c;
@end

static void *qtkit;
static Class QT(const char *name) {
  if (!qtkit) qtkit = dlopen("/System/Library/Frameworks/QTKit.framework/QTKit", RTLD_LAZY);
  return (Class)objc_getClass(name);
}
static id qtconst(const char *name) {
  QT("QTCaptureDevice");
  id *p = qtkit ? dlsym(qtkit, name) : NULL;
  return p ? *p : nil;
}
static void slog(const char *m) { write(2, m, strlen(m)); }

/* ---------------- CoreMedia stand-ins ---------------- */
EXPORT_CLASS @interface SnowFormatDesc : NSObject { @public int32_t w, h; uint32_t fourcc; } @end
@implementation SnowFormatDesc @end
EXPORT_CLASS @interface SnowSampleBuffer : NSObject { @public CVImageBufferRef img; CMTime pts; SnowFormatDesc *desc; } @end
@implementation SnowSampleBuffer
- (void)dealloc { if (img) CVBufferRelease(img); [desc release]; [super dealloc]; }
@end

static SnowFormatDesc *make_desc(int32_t w, int32_t h, uint32_t fourcc) {
  SnowFormatDesc *d = [[SnowFormatDesc alloc] init];
  d->w = w; d->h = h; d->fourcc = fourcc;
  return d;
}
static BOOL is(id o, Class c) { return o && (Class)object_getClass(o) == c; }

void *snow_sb_image(void *sb) { return is(sb, [SnowSampleBuffer class]) ? ((SnowSampleBuffer *)sb)->img : NULL; }
void *snow_sb_desc(void *sb) { return is(sb, [SnowSampleBuffer class]) ? ((SnowSampleBuffer *)sb)->desc : NULL; }
int snow_sb_pts(void *sb, CMTime *out) {
  if (!is(sb, [SnowSampleBuffer class])) return 0;
  *out = ((SnowSampleBuffer *)sb)->pts; return 1;
}
int snow_desc_info(void *d, int32_t *w, int32_t *h, uint32_t *fourcc) {
  if (!is(d, [SnowFormatDesc class])) return 0;
  SnowFormatDesc *f = d;
  if (w) *w = f->w; if (h) *h = f->h; if (fourcc) *fourcc = f->fourcc;
  return 1;
}

/* ---------------- AVFrameRateRange / AVCaptureDeviceFormat ---------------- */
EXPORT_CLASS @interface AVFrameRateRange : NSObject { @public double lo, hi; } @end
@implementation AVFrameRateRange
- (double)minFrameRate { return lo; }
- (double)maxFrameRate { return hi; }
- (CMTime)minFrameDuration { CMTime t = {1000, (int32_t)(hi * 1000), 1, 0}; return t; }
- (CMTime)maxFrameDuration { CMTime t = {1000, (int32_t)(lo * 1000), 1, 0}; return t; }
@end

EXPORT_CLASS @interface AVCaptureDeviceFormat : NSObject { @public SnowFormatDesc *desc; id ranges; } @end
@implementation AVCaptureDeviceFormat
- (id)formatDescription { return desc; }
- (id)videoSupportedFrameRateRanges { return ranges; }
- (id)mediaType { return qtconst("QTMediaTypeVideo"); }
- (void)dealloc { [desc release]; [ranges release]; [super dealloc]; }
@end

static id make_format(int32_t w, int32_t h, double fps) {
  AVCaptureDeviceFormat *f = [[AVCaptureDeviceFormat alloc] init];
  f->desc = make_desc(w, h, FOURCC_2VUY);
  AVFrameRateRange *r = [[AVFrameRateRange alloc] init];
  r->lo = 1; r->hi = fps;
  id one[1] = {r};
  f->ranges = [[(id)objc_getClass("NSArray") arrayWithObjects:one count:1] retain];
  [r release];
  return [f autorelease];
}

/* ---------------- AVCaptureDevice ---------------- */
EXPORT_CLASS @interface AVCaptureDevice : NSObject {
  @public id qt; id formats; id active; CMTime minDur;
} @end
static id g_devices;   /* NSArray of AVCaptureDevice, cached by QTKit device identity */

@implementation AVCaptureDevice
+ (id)devices {
  Class qd = QT("QTCaptureDevice");
  if (!qd) { slog("libsnow: QTKit not available\n"); return [(id)objc_getClass("NSArray") arrayWithObjects:NULL count:0]; }
  id list = [(id)qd inputDevicesWithMediaType:qtconst("QTMediaTypeVideo")];
  NSUInteger n = [list count];
  id out[16]; NSUInteger k = 0;
  for (NSUInteger i = 0; i < n && k < 16; i++) {
    id q = [list objectAtIndex:i];
    AVCaptureDevice *found = nil;
    for (NSUInteger j = 0; g_devices && j < [g_devices count]; j++) {
      AVCaptureDevice *d = [g_devices objectAtIndex:j];
      if ([d->qt isEqual:q]) { found = d; break; }
    }
    if (!found) {
      found = [[[AVCaptureDevice alloc] init] autorelease];
      found->qt = [q retain];
      id f[3] = {make_format(320, 240, 30), make_format(640, 480, 30), make_format(1280, 720, 30)};
      found->formats = [[(id)objc_getClass("NSArray") arrayWithObjects:f count:3] retain];
      found->active = [f[1] retain];
    }
    out[k++] = found;
  }
  id arr = [(id)objc_getClass("NSArray") arrayWithObjects:out count:k];
  [g_devices release]; g_devices = [arr retain];
  char buf[96]; int m = snprintf(buf, sizeof buf, "libsnow: %lu camera(s) via QTKit\n", (unsigned long)k);
  if (m > 0) write(2, buf, (size_t)m);
  return arr;
}
+ (id)devicesWithMediaType:(id)t { (void)t; return [self devices]; }
+ (id)defaultDeviceWithMediaType:(id)t {
  id d = [self devicesWithMediaType:t];
  return [d count] ? [d objectAtIndex:0] : nil;
}
+ (id)deviceWithUniqueID:(id)uid {
  id d = [self devices];
  for (NSUInteger i = 0; i < [d count]; i++) {
    AVCaptureDevice *x = [d objectAtIndex:i];
    if ([[x uniqueID] isEqual:uid]) return x;
  }
  return nil;
}
- (id)uniqueID { return [qt uniqueID]; }
- (id)localizedName { return [qt localizedDisplayName]; }
- (id)modelID { id m = [qt modelUniqueID]; return m ? m : [qt localizedDisplayName]; }
- (id)manufacturer { return nil; }
- (BOOL)hasMediaType:(id)t { return [t isEqual:qtconst("QTMediaTypeVideo")] || [t isEqual:qtconst("QTMediaTypeMuxed")]; }
- (BOOL)isConnected { return 1; }
- (BOOL)isSuspended { return 0; }
- (BOOL)isInUseByAnotherApplication { return 0; }
- (int32_t)transportType { return 0x626c746e; /* 'bltn' */ }
- (NSInteger)position { return 0; }
- (id)formats { return formats; }
- (id)activeFormat { return active; }
- (void)setActiveFormat:(id)f { [f retain]; [active release]; active = f; }
- (BOOL)lockForConfiguration:(id *)err { if (err) *err = nil; return 1; }
- (void)unlockForConfiguration {}
- (CMTime)activeVideoMinFrameDuration { return minDur; }
- (void)setActiveVideoMinFrameDuration:(CMTime)t { minDur = t; }
- (CMTime)activeVideoMaxFrameDuration { return minDur; }
- (void)setActiveVideoMaxFrameDuration:(CMTime)t { (void)t; }
- (id)uniqueIDQT { return qt; }
@end

/* ---------------- AVCaptureDeviceInput ---------------- */
EXPORT_CLASS @interface AVCaptureDeviceInput : NSObject { @public AVCaptureDevice *device; id qtin; } @end
@implementation AVCaptureDeviceInput
+ (id)deviceInputWithDevice:(id)dev error:(id *)err {
  AVCaptureDevice *d = dev;
  if (err) *err = nil;
  if (!d || ![d->qt open:err]) { slog("libsnow: QTCaptureDevice open failed\n"); return nil; }
  AVCaptureDeviceInput *in = [[[AVCaptureDeviceInput alloc] init] autorelease];
  in->device = [d retain];
  in->qtin = [[(id)QT("QTCaptureDeviceInput") alloc] initWithDevice:d->qt];
  return in;
}
- (id)device { return device; }
- (void)dealloc { [qtin release]; [device->qt close]; [device release]; [super dealloc]; }
@end

/* ---------------- AVCaptureConnection / AVCaptureVideoDataOutput ---------------- */
@class AVCaptureVideoDataOutput;
EXPORT_CLASS @interface AVCaptureConnection : NSObject { @public AVCaptureVideoDataOutput *output; } @end

EXPORT_CLASS @interface AVCaptureVideoDataOutput : NSObject {
  @public id qtout; id delegate; dispatch_queue_t queue; AVCaptureConnection *conn; id settings;
  pthread_mutex_t lock;
} @end

struct delivery { AVCaptureVideoDataOutput *out; id delegate; SnowSampleBuffer *sb; };
static void deliver(void *p) {
  struct delivery *d = p;
  [d->delegate captureOutput:d->out didOutputSampleBuffer:d->sb fromConnection:d->out->conn];
  [d->sb release]; [d->delegate release]; [d->out release];
  free(d);
}

@implementation AVCaptureConnection
- (BOOL)isVideoMinFrameDurationSupported { return 1; }
- (BOOL)isVideoMaxFrameDurationSupported { return 0; }
- (void)setVideoMinFrameDuration:(CMTime)t {
  if (t.timescale > 0) [output->qtout setMinimumVideoFrameInterval:(double)t.value / t.timescale];
}
- (void)setVideoMaxFrameDuration:(CMTime)t { (void)t; }
- (BOOL)isEnabled { return 1; }
- (BOOL)isActive { return 1; }
@end

@implementation AVCaptureVideoDataOutput
- (id)init {
  if ((self = [super init])) {
    lock = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
    qtout = [[(id)QT("QTCaptureDecompressedVideoOutput") alloc] init];
    [qtout setDelegate:self];
    conn = [[AVCaptureConnection alloc] init];
    conn->output = self;
  }
  return self;
}
- (void)dealloc {
  [qtout setDelegate:nil]; [qtout release]; [conn release]; [settings release];
  if (queue) dispatch_release(queue);
  [super dealloc];
}
- (void)setSampleBufferDelegate:(id)d queue:(dispatch_queue_t)q {
  pthread_mutex_lock(&lock);
  if (q) dispatch_retain(q);
  if (queue) dispatch_release(queue);
  queue = q; delegate = d;          /* AVFoundation does not retain the delegate either */
  pthread_mutex_unlock(&lock);
}
- (id)sampleBufferDelegate { return delegate; }
- (void)setAlwaysDiscardsLateVideoFrames:(BOOL)b { [qtout setAutomaticallyDropsLateVideoFrames:b]; }
- (BOOL)alwaysDiscardsLateVideoFrames { return 1; }
- (void)setVideoSettings:(id)s {
  [s retain]; [settings release]; settings = s;
  /* Pass the CoreVideo keys to QTKit, but ask for 2vuy, which every QTKit camera produces. */
  id attrs = [s mutableCopy];
  [attrs setObject:[(id)objc_getClass("NSNumber") numberWithUnsignedInt:FOURCC_2VUY]
            forKey:@"PixelFormatType"];
  [qtout setPixelBufferAttributes:attrs];
  [attrs release];
}
- (id)videoSettings { return settings; }
- (id)connectionWithMediaType:(id)t { (void)t; return conn; }
- (id)connections { id c[1] = {conn}; return [(id)objc_getClass("NSArray") arrayWithObjects:c count:1]; }
- (id)availableVideoCVPixelFormatTypes {
  id n[1] = {[(id)objc_getClass("NSNumber") numberWithUnsignedInt:FOURCC_2VUY]};
  return [(id)objc_getClass("NSArray") arrayWithObjects:n count:1];
}
/* QTKit delegate (QTKit's capture thread) */
- (void)captureOutput:(id)o didOutputVideoFrame:(CVImageBufferRef)frame withSampleBuffer:(id)qsb fromConnection:(id)c {
  (void)o; (void)c;
  pthread_mutex_lock(&lock);
  id d = [delegate retain]; dispatch_queue_t q = queue;
  pthread_mutex_unlock(&lock);
  if (!d || !q || !frame) { [d release]; return; }
  SnowSampleBuffer *sb = [[SnowSampleBuffer alloc] init];
  sb->img = CVBufferRetain(frame);
  sb->desc = make_desc((int32_t)CVPixelBufferGetWidth(frame), (int32_t)CVPixelBufferGetHeight(frame),
                       (uint32_t)CVPixelBufferGetPixelFormatType(frame));
  static mach_timebase_info_data_t tb;
  if (!tb.denom) mach_timebase_info(&tb);
  uint64_t host = [[qsb attributeForKey:qtconst("QTSampleBufferHostTimeAttribute")] unsignedLongLongValue];
  if (!host) host = mach_absolute_time();
  CMTime t = {(int64_t)(host * tb.numer / tb.denom), 1000000000, 1, 0};
  sb->pts = t;
  struct delivery *dl = malloc(sizeof *dl);
  dl->out = [self retain]; dl->delegate = d; dl->sb = sb;
  dispatch_async_f(q, dl, deliver);
}
@end

/* ---------------- AVCaptureSession ---------------- */
EXPORT_CLASS @interface AVCaptureSession : NSObject { @public id qt; id inputs; id outputs; id preset; } @end
@implementation AVCaptureSession
- (id)init {
  if ((self = [super init])) {
    qt = [[(id)QT("QTCaptureSession") alloc] init];
    inputs = [[(id)objc_getClass("NSMutableArray") alloc] init];
    outputs = [[(id)objc_getClass("NSMutableArray") alloc] init];
  }
  return self;
}
- (void)dealloc { [qt stopRunning]; [qt release]; [inputs release]; [outputs release]; [preset release]; [super dealloc]; }
- (BOOL)canAddInput:(id)i { (void)i; return 1; }
- (BOOL)canAddOutput:(id)o { (void)o; return 1; }
- (void)addInput:(id)i {
  id err = nil;
  if (![qt addInput:((AVCaptureDeviceInput *)i)->qtin error:&err]) slog("libsnow: QTCaptureSession addInput failed\n");
  [inputs addObject:i];
}
- (void)removeInput:(id)i { [qt removeInput:((AVCaptureDeviceInput *)i)->qtin]; [inputs removeObject:i]; }
- (void)addOutput:(id)o {
  id err = nil;
  if (![qt addOutput:((AVCaptureVideoDataOutput *)o)->qtout error:&err]) slog("libsnow: QTCaptureSession addOutput failed\n");
  [outputs addObject:o];
}
- (void)removeOutput:(id)o { [qt removeOutput:((AVCaptureVideoDataOutput *)o)->qtout]; [outputs removeObject:o]; }
- (id)inputs { return inputs; }
- (id)outputs { return outputs; }
- (void)startRunning { slog("libsnow: capture session starting (QTKit)\n"); [qt startRunning]; }
- (void)stopRunning { [qt stopRunning]; }
- (BOOL)isRunning { return [qt isRunning]; }
- (void)beginConfiguration {}
- (void)commitConfiguration {}
- (id)sessionPreset { return preset; }
- (void)setSessionPreset:(id)p { [p retain]; [preset release]; preset = p; }
- (BOOL)canSetSessionPreset:(id)p { (void)p; return 1; }
@end
