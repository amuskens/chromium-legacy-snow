/* libsnow: minimal declarations so the shim builds without a macOS SDK.
   Targets x86_64 Mac OS X 10.6. */
#pragma once
typedef unsigned long size_t;
typedef long ssize_t;
typedef long intptr_t;
typedef unsigned long uintptr_t;
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;
typedef int int32_t;
typedef long long int64_t;
typedef int wchar_t;
typedef int pid_t;
typedef int OSStatus;
typedef unsigned char Boolean;
typedef unsigned int UInt32;
typedef __builtin_va_list va_list;
#define va_start(a, b) __builtin_va_start(a, b)
#define va_end(a) __builtin_va_end(a)
#define NULL ((void *)0)
#define EXPORT __attribute__((visibility("default")))

/* libc */
void *malloc(size_t); void *calloc(size_t, size_t); void free(void *); void *realloc(void *, size_t);
void *memcpy(void *, const void *, size_t); void *memset(void *, int, size_t);
void *memchr(const void *, int, size_t); size_t strlen(const char *); int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t); char *strdup(const char *);
size_t wcslen(const wchar_t *);
unsigned int arc4random(void);
void abort(void) __attribute__((noreturn));
ssize_t write(int, const void *, size_t);
int vsnprintf(char *, size_t, const char *, va_list);
float sinf(float); float cosf(float);
int sysctlbyname(const char *, void *, size_t *, void *, size_t);

typedef struct { long sig; char opaque[56]; } pthread_mutex_t;
typedef struct { long sig; char opaque[8]; } pthread_mutexattr_t;
typedef unsigned long pthread_key_t;
int pthread_mutex_lock(pthread_mutex_t *); int pthread_mutex_unlock(pthread_mutex_t *);
int pthread_key_create(pthread_key_t *, void (*)(void *));
void *pthread_getspecific(pthread_key_t); int pthread_setspecific(pthread_key_t, const void *);
#define PTHREAD_MUTEX_INITIALIZER {0x32AAABA7, {0}}

typedef void *posix_spawn_file_actions_t;
typedef void *posix_spawnattr_t;
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *, int, int);
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *, int);

typedef struct { const char *dli_fname; void *dli_fbase; const char *dli_sname; void *dli_saddr; } Dl_info;
int dladdr(const void *, Dl_info *);
void *dlopen(const char *, int); void *dlsym(void *, const char *);
#define RTLD_LAZY 1
#define RTLD_NOLOAD 0x10

/* Mach-O */
struct mach_header_64 { uint32_t magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, reserved; };
struct load_command { uint32_t cmd, cmdsize; };
struct segment_command_64 { uint32_t cmd, cmdsize; char segname[16]; uint64_t vmaddr, vmsize, fileoff, filesize;
  int maxprot, initprot; uint32_t nsects, flags; };
struct section_64 { char sectname[16]; char segname[16]; uint64_t addr, size; uint32_t offset, align, reloff, nreloc,
  flags, reserved1, reserved2, reserved3; };
#define LC_SEGMENT_64 0x19

/* CoreFoundation */
typedef const void *CFTypeRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFArray *CFArrayRef;
typedef struct __CFArray *CFMutableArrayRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef const struct __CFData *CFDataRef;
typedef const struct __CFURL *CFURLRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFLocale *CFLocaleRef;
typedef struct __CFError *CFErrorRef;
typedef long CFIndex;
typedef unsigned long CFOptionFlags;
typedef struct { CFIndex location, length; } CFRange;
typedef unsigned long CFTypeID;
#define kCFNotFound (-1L)
typedef struct { CFIndex version; void *retain; void *release; void *copyDescription; void *equal; } CFArrayCallBacks;
extern const CFArrayCallBacks kCFTypeArrayCallBacks;
CFTypeRef CFRetain(CFTypeRef); void CFRelease(CFTypeRef);
CFIndex CFArrayGetCount(CFArrayRef); const void *CFArrayGetValueAtIndex(CFArrayRef, CFIndex);
CFMutableArrayRef CFArrayCreateMutable(CFAllocatorRef, CFIndex, const CFArrayCallBacks *);
void CFArrayAppendValue(CFMutableArrayRef, const void *);
Boolean CFEqual(CFTypeRef, CFTypeRef);
Boolean CFURLGetFileSystemRepresentation(CFURLRef, Boolean, uint8_t *, CFIndex);

/* CoreGraphics / CoreText */
typedef double CGFloat;
typedef struct { CGFloat x, y; } CGPoint;
typedef struct { CGFloat width, height; } CGSize;
typedef struct { CGPoint origin; CGSize size; } CGRect;
typedef struct { CGFloat a, b, c, d, tx, ty; } CGAffineTransform;
typedef uint16_t CGGlyph;
typedef struct CGContext *CGContextRef;
typedef struct CGFont *CGFontRef;
typedef struct CGDataProvider *CGDataProviderRef;
typedef const struct __CTFont *CTFontRef;
typedef const struct __CTFontDescriptor *CTFontDescriptorRef;
typedef const struct __CTFontCollection *CTFontCollectionRef;
CGFontRef CTFontCopyGraphicsFont(CTFontRef, CTFontDescriptorRef *);
CGFloat CTFontGetSize(CTFontRef);
CGAffineTransform CTFontGetMatrix(CTFontRef);
void CGContextSaveGState(CGContextRef); void CGContextRestoreGState(CGContextRef);
void CGContextSetFont(CGContextRef, CGFontRef); void CGContextSetFontSize(CGContextRef, CGFloat);
CGAffineTransform CGContextGetTextMatrix(CGContextRef); void CGContextSetTextMatrix(CGContextRef, CGAffineTransform);
void CGContextShowGlyphsAtPositions(CGContextRef, const CGGlyph *, const CGPoint *, size_t);
void CGFontRelease(CGFontRef);
CGDataProviderRef CGDataProviderCreateWithCFData(CFDataRef); void CGDataProviderRelease(CGDataProviderRef);
CGFontRef CGFontCreateWithDataProvider(CGDataProviderRef);
CTFontRef CTFontCreateWithGraphicsFont(CGFontRef, CGFloat, const CGAffineTransform *, CTFontDescriptorRef);
CTFontDescriptorRef CTFontCopyFontDescriptor(CTFontRef);
CFArrayRef CTFontCollectionCreateMatchingFontDescriptors(CTFontCollectionRef);
CFTypeRef CTFontDescriptorCopyAttribute(CTFontDescriptorRef, CFStringRef);
extern const CFStringRef kCTFontFamilyNameAttribute;

/* Objective-C runtime */
typedef struct objc_object *id_t;
typedef struct objc_class *Class_t;
typedef struct objc_selector *SEL_t;
typedef id_t (*IMP_t)(id_t, SEL_t, ...);
Class_t objc_getClass(const char *); Class_t objc_getMetaClass(const char *);
SEL_t sel_registerName(const char *);
Class_t object_getClass(id_t);
signed char class_addMethod(Class_t, SEL_t, IMP_t, const char *);
signed char class_respondsToSelector(Class_t, SEL_t);
Class_t objc_allocateClassPair(Class_t, const char *, size_t); void objc_registerClassPair(Class_t);
void objc_setAssociatedObject(id_t, const void *, id_t, uintptr_t);
id_t objc_getAssociatedObject(id_t, const void *);
void objc_msgSend(void) __asm__("_objc_msgSend");
void *_Block_copy(const void *);
struct Block_layout { void *isa; int flags; int reserved; void *invoke; };
#define MSG(ret, ...) ((ret (*)(__VA_ARGS__))objc_msgSend)
