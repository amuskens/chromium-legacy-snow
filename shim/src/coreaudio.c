/* libsnow: Core Audio fixes for 10.6, plus an optional trace (SNOW_TRACE_COREAUDIO=1 or
   /tmp/libsnow-trace-coreaudio) that logs every property query Chromium makes.

   10.6 answers kAudioDevicePropertyStreams ('stm#') only per direction; in global scope it
   returns kAudioHardwareUnknownPropertyError. Chromium asks in global scope and so never saw
   any input streams (no microphones). We answer global scope as input + output streams. */
#define SEL_STREAMS 0x73746d23u  /* 'stm#' */
#define SCOPE_GLOBAL 0x676c6f62u /* 'glob' */
#define SCOPE_INPUT 0x696e7074u  /* 'inpt' */
#define SCOPE_OUTPUT 0x6f757470u /* 'outp' */
#include "snow.h"
typedef struct { uint32_t selector, scope, element; } AudioObjectPropertyAddress;
typedef OSStatus (*get_fn)(uint32_t, const AudioObjectPropertyAddress *, uint32_t, const void *, uint32_t *, void *);
typedef OSStatus (*size_fn)(uint32_t, const AudioObjectPropertyAddress *, uint32_t, const void *, uint32_t *);
typedef Boolean (*has_fn)(uint32_t, const AudioObjectPropertyAddress *);
int snprintf(char *, size_t, const char *, ...);
char *getenv(const char *); int access(const char *, int);
static void *ca(void) {
  static void *h;
  if (!h) h = dlopen("/System/Library/Frameworks/CoreAudio.framework/Versions/A/CoreAudio", RTLD_LAZY);
  return h;
}
static int tracing(void) {
  static int t = -1;
  if (t < 0) t = getenv("SNOW_TRACE_COREAUDIO") || access("/tmp/libsnow-trace-coreaudio", 0) == 0;
  return t;
}
static void fourcc(uint32_t v, char *o) {
  for (int i = 0; i < 4; i++) { char c = (char)(v >> (24 - 8 * i)); o[i] = (c >= 32 && c < 127) ? c : '?'; }
  o[4] = 0;
}
static void trace(const char *fn, uint32_t obj, const AudioObjectPropertyAddress *a, long st, uint32_t size) {
  if (!tracing()) return;
  char s[5], sc[5], buf[160];
  fourcc(a->selector, s); fourcc(a->scope, sc);
  int n = snprintf(buf, sizeof buf, "libsnow/coreaudio: %s obj=%u sel='%s' scope='%s' el=%u -> %ld size=%u\n",
                   fn, obj, s, sc, a->element, st, size);
  if (n > 0) write(2, buf, (size_t)n);
}
static int is_global_streams(const AudioObjectPropertyAddress *a) {
  return a && a->selector == SEL_STREAMS && a->scope == SCOPE_GLOBAL;
}
EXPORT OSStatus AudioObjectGetPropertyData(uint32_t obj, const AudioObjectPropertyAddress *a, uint32_t qs,
                                           const void *q, uint32_t *size, void *data) {
  static get_fn real; if (!real) real = (get_fn)dlsym(ca(), "AudioObjectGetPropertyData");
  uint32_t in = size ? *size : 0;
  if (is_global_streams(a) && size && data) {
    AudioObjectPropertyAddress ai = {SEL_STREAMS, SCOPE_INPUT, a->element}, ao = {SEL_STREAMS, SCOPE_OUTPUT, a->element};
    uint32_t room = *size, n1 = room, n2;
    if (real(obj, &ai, qs, q, &n1, data) != 0) n1 = 0;
    n2 = room - n1;
    if (n2 && real(obj, &ao, qs, q, &n2, (uint8_t *)data + n1) != 0) n2 = 0;
    *size = n1 + n2;
    trace("Get*", obj, a, 0, *size);
    return 0;
  }
  OSStatus r = real(obj, a, qs, q, size, data);
  trace("Get", obj, a, r, size ? *size : in);
  return r;
}
EXPORT OSStatus AudioObjectGetPropertyDataSize(uint32_t obj, const AudioObjectPropertyAddress *a, uint32_t qs,
                                               const void *q, uint32_t *size) {
  static size_fn real; if (!real) real = (size_fn)dlsym(ca(), "AudioObjectGetPropertyDataSize");
  if (is_global_streams(a) && size) {
    AudioObjectPropertyAddress ai = {SEL_STREAMS, SCOPE_INPUT, a->element}, ao = {SEL_STREAMS, SCOPE_OUTPUT, a->element};
    uint32_t n1 = 0, n2 = 0;
    if (real(obj, &ai, qs, q, &n1) != 0) n1 = 0;
    if (real(obj, &ao, qs, q, &n2) != 0) n2 = 0;
    *size = n1 + n2;
    trace("Size*", obj, a, 0, *size);
    return 0;
  }
  OSStatus r = real(obj, a, qs, q, size);
  trace("Size", obj, a, r, size ? *size : 0);
  return r;
}
EXPORT Boolean AudioObjectHasProperty(uint32_t obj, const AudioObjectPropertyAddress *a) {
  static has_fn real; if (!real) real = (has_fn)dlsym(ca(), "AudioObjectHasProperty");
  if (is_global_streams(a)) return 1;
  Boolean r = real(obj, a);
  trace("Has", obj, a, r, 0);
  return r;
}
