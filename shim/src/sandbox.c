/* libsnow: Chromium's Seatbelt sandbox on Mac OS X 10.6.
 *
 * 10.6's libsandbox already has the pieces Chromium uses (sandbox_compile_string,
 * sandbox_create_params, sandbox_set_param, sandbox_apply); what is missing or different:
 *
 *  - sandbox_init_with_parameters() (10.7 libSystem) is absent. It is rebuilt here from
 *    create_params + set_param + compile_string + apply.
 *  - 10.6's profile struct has a fourth field (+0x18) that sandbox_apply() checks first.
 *    Chromium's ApplyCompiledProfile builds a three-field {builtin, data, size} on the
 *    stack, so the fourth would be stack garbage: sandbox_apply() is wrapped to pass a
 *    zeroed four-field copy.
 *  - 10.6's SBPL compiler lacks some filters and operations newer profiles use. The
 *    compile wrapper retries, defining each name 10.6 reports as unbound:
 *      operations -> the allow rules naming it lose that operation (a rule left with no
 *                    operation goes); any deny rules get file-read-metadata instead
 *      filters    -> a filter that matches nothing (a path that cannot exist)
 *    so a substitution can only make the profile stricter, never looser. Each one is
 *    logged as "libsnow: sandbox: 10.6 lacks NAME". (10.6 does not mediate those
 *    operations at all: IOKit user clients, iokit-set-properties, device-microphone.)
 *  - 10.6's sandbox_set_param() grows its key/value array with realloc(ptr, 2 * capacity)
 *    bytes where it means pointers, so a third parameter already writes past the block
 *    (heap corruption; Chromium passes ~20). libsnow supplies create/set/free_params with
 *    the same layout {const char **kv, size_t count, size_t capacity}, sized correctly.
 *  - 10.6 refuses subpath filters ending in "/" (Chromium allows metadata reads under "/");
 *    a prelude wraps subpath to trim the slash, with "/" itself as the regex ^/.
 *  - libsnow's own fileport emulation connects to /private/tmp/libsnow-fp-* sockets; that
 *    is allowed explicitly at the end of every profile, and sandbox_apply() starts the
 *    process's own fileport server (binds its socket) before the profile takes effect.
 *  - The audio profile gets audio_addendum, for the HAL plug-ins CoreAudio loads. */
#include "snow.h"
char *strstr(const char *, const char *);
int snprintf(char *, size_t, const char *, ...);
#define SB_NEVER "/private/var/empty/.libsnow-no-such-path"

typedef struct { char *builtin; void *data; size_t size; void *extra; } sb_profile;
static void *libsb;
static sb_profile *(*r_compile)(const char *, void *, char **);
static int (*r_apply)(sb_profile *);
static void (*r_free_profile)(sb_profile *);

static int load(void) {
  if (libsb) return 1;
  libsb = dlopen("/usr/lib/libsandbox.1.dylib", RTLD_LAZY);
  if (!libsb) return 0;
  r_compile = dlsym(libsb, "sandbox_compile_string");
  r_apply = dlsym(libsb, "sandbox_apply");
  r_free_profile = dlsym(libsb, "sandbox_free_profile");
  return r_compile && r_apply;
}
static void slog(const char *m) { write(2, m, strlen(m)); }

/* ---- small string builder ---- */
typedef struct { char *p; size_t n, cap; } buf;
static void bput(buf *b, const char *s, size_t n) {
  if (b->n + n + 1 > b->cap) { b->cap = (b->n + n + 1) * 2; b->p = realloc(b->p, b->cap); }
  memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0;
}
static void bstr(buf *b, const char *s) { bput(b, s, strlen(s)); }

static int ident_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '-' || c == '*' || c == '?' || c == '!' || c == '_' || c == '>' || c == '<' || c == '=';
}
/* Is NAME used right after "(allow " / "(deny " (possibly after other operations)? */
static int used_as_operation(const char *src, const char *name) {
  size_t nl = strlen(name);
  for (const char *p = src; (p = strstr(p, name)); p += nl) {
    if ((p > src && ident_char(p[-1])) || ident_char(p[nl])) continue;
    const char *q = p;   /* walk back over whitespace and other bare identifiers to the '(' */
    while (q > src && q[-1] != '(' && q[-1] != ')' && q[-1] != '"') q--;
    if (q > src && q[-1] == '(' && (!strncmp(q, "allow", 5) || !strncmp(q, "deny", 4))) return 1;
  }
  return 0;
}
/* Pull the unbound name out of a 10.6 compiler error ("... unbound variable: NAME ..."). */
static int unbound_name(const char *err, char *out, size_t cap) {
  const char *p = err ? strstr(err, "unbound variable") : NULL;
  if (!p) return 0;
  p += 16;
  while (*p == ':' || *p == ' ' || *p == '\'' || *p == '"') p++;
  size_t n = 0;
  while (ident_char(p[n]) && n + 1 < cap) { out[n] = p[n]; n++; }
  out[n] = 0;
  return n > 0;
}

static const char epilogue[] =
  "\n; libsnow (Mac OS X 10.6): fileport emulation sockets\n"
  "(allow network-outbound (regex #\"^/private/tmp/libsnow-fp-\"))\n"
  "(allow file-read* (regex #\"^/private/tmp/libsnow-fp-\"))\n";

/* Always defined: 10.6 rejects (subpath "...") with a trailing slash, including "/". */
static const char prelude[] =
  "(define libsnow-subpath subpath)\n"
  "(define (subpath p)\n"
  "  (let ((n (string-length p)))\n"
  "    (cond ((string=? p \"/\") (regex #\"^/\"))\n"
  "          ((and (> n 1) (string=? (substring p (- n 1) n) \"/\")) (libsnow-subpath (substring p 0 (- n 1))))\n"
  "          (else (libsnow-subpath p)))))\n";

/* Audio service on 10.6: CoreAudio loads HAL plug-ins (third-party audio drivers) into the
   process that uses it. Some still do 10.6-era application things in there: the Digidesign
   (Pro Tools) driver calls GetCurrentProcess() while CoreAudio initializes, which checks the
   process in with LaunchServices; LaunchServices first asks securityd for the security
   session and abort()s if it can't ("GetOurLSSessionIDInit() returned err #1"), then
   registers with coreservicesd. Measured on 10.6.8 with that driver installed, from the
   sandbox's denials, those two lookups are all it needs: the window server lookups it also
   tries, a preferences write and a few sysctl name lookups are denied without harm. Applied
   only to the audio profile (it names com.apple.audio.coreaudiod). */
static const char audio_addendum[] =
  "\n; libsnow (Mac OS X 10.6): in-process CoreAudio HAL plug-ins (LaunchServices check-in)\n"
  "(allow mach-lookup (global-name \"com.apple.SecurityServer\")\n"
  "                   (global-name \"com.apple.CoreServices.coreservicesd\"))\n";

/* Remove every "(HEAD ...)" form (balanced, skipping strings/regex literals) from t. */
static void strip_forms(char *t, const char *head) {
  size_t hl = strlen(head), n = strlen(t);
  for (size_t i = 0; i + hl + 1 < n; i++) {
    if (t[i] == ';') { while (i < n && t[i] != '\n') i++; continue; }
    if (t[i] == '"') { i++; while (i < n && t[i] != '"') { if (t[i] == '\\') i++; i++; } continue; }
    if (t[i] != '(' || strncmp(t + i + 1, head, hl) || ident_char(t[i + 1 + hl])) continue;
    int depth = 0;
    for (size_t j = i; j < n; j++) {
      char c = t[j];
      if (c == '"') { t[j] = ' '; j++; while (j < n && t[j] != '"') { if (t[j] != '\n') t[j] = ' '; j++; } if (j < n) t[j] = ' '; continue; }
      if (c == '(') depth++; else if (c == ')') depth--;
      if (t[j] != '\n') t[j] = ' ';
      if (depth == 0) break;
    }
  }
}

static int drop_allow_at(char *t, size_t at);

/* Drop every allow rule that uses a "(HEAD ...)" filter. */
static void drop_allow_with(char *t, const char *head) {
  size_t hl = strlen(head);
  for (char *q = t; (q = strstr(q, head)); q++) {
    if (q == t || q[-1] != '(' || ident_char(q[hl])) continue;
    drop_allow_at(t, q - t);
  }
}

/* Source rewrites for 10.6:
 *  - (deny default (with no-log)) -> (deny default)
 *  - 10.6 can't filter POSIX shared memory by name (ipc-posix-shm is one operation, with no
 *    name filter) or sockets by domain/protocol.
 *    Shared memory: the rules that name segments are dropped, except in the audio service,
 *    where CoreAudio needs its AudioIO segments and the rule becomes unfiltered (as in
 *    Apple's own 10.6 profiles). The renderer's and network service's (notifyd's and the
 *    keychain's segments, cfprefs' on 10.9+) are not needed on 10.6. The GPU profile allows
 *    ipc-posix-shm unfiltered itself.
 *    Sockets: the network service's system-socket rule (AF_ROUTE, AF_SYSTEM control) loses its
 *    filters and allows all system sockets; control-name goes from its network-outbound
 *    rule, whose other filters stay. These two are where a 10.6 profile is broader than
 *    Chromium's. */
static char *rewrite(const char *src) {
  buf b = {0};
  const char *from = "(deny default (with no-log))";
  for (const char *p = src;;) {
    const char *q = strstr(p, from);
    if (!q) { bstr(&b, p); break; }
    bput(&b, p, q - p); bstr(&b, "(deny default)"); p = q + strlen(from);
  }
  static const char *shm_names[] = {"ipc-posix-name", "ipc-posix-name-regex", "ipc-posix-name-prefix"};
  int audio = strstr(b.p, "com.apple.audio.coreaudiod") != NULL;
  for (unsigned i = 0; i < 3; i++) {
    if (!audio) drop_allow_with(b.p, shm_names[i]);
    strip_forms(b.p, shm_names[i]);   /* audio; elsewhere only in deny rules: denies more */
  }
  static const char *unfiltered[] = {"socket-domain", "socket-protocol", "socket-type", "control-name"};
  for (unsigned i = 0; i < sizeof unfiltered / sizeof *unfiltered; i++) strip_forms(b.p, unfiltered[i]);
  /* a require-all/require-any left with no filters goes too (10.6: "requires at least one") */
  for (int changed = 1; changed;) {
    changed = 0;
    static const char *wrappers[] = {"(require-all", "(require-any"};
    for (int w = 0; w < 2; w++)
      for (char *q = b.p; (q = strstr(q, wrappers[w])); q++) {
        char *r = q + strlen(wrappers[w]);
        while (*r == ' ' || *r == '\t' || *r == '\n') r++;
        if (*r != ')') continue;
        for (char *z = q; z <= r; z++) if (*z != '\n') *z = ' ';
        changed = 1;
      }
  }
  return b.p;
}

/* Replace the balanced form starting at t[i] with #f (a no-op that keeps "(if c A B)" an if
   with two branches), keeping newlines so compiler line numbers still map. */
static void blank_form(char *t, size_t i) {
  size_t n = strlen(t);
  int depth = 0;
  for (size_t j = i; j < n; j++) {
    char c = t[j];
    if (c == '"') { t[j] = ' '; j++; while (j < n && t[j] != '"') { if (t[j] != '\n') t[j] = ' '; j++; } if (j < n) t[j] = ' '; continue; }
    if (c == '(') depth++;
    else if (c == ')') depth--;
    if (t[j] != '\n') t[j] = ' ';
    if (depth == 0) break;
  }
  t[i] = '#'; t[i + 1] = 'f';
}

/* Remove operation NAME from every "(allow OP... filters)" rule; a rule that names only NAME
   goes. Returns how many rules were changed. */
static int strip_allow_op(char *t, const char *name) {
  size_t n = strlen(t), nl = strlen(name);
  int changed = 0;
  for (size_t i = 0; i < n; i++) {
    if (t[i] == ';') { while (i < n && t[i] != '\n') i++; continue; }
    if (t[i] == '"') { i++; while (i < n && t[i] != '"') { if (t[i] == '\\') i++; i++; } continue; }
    if (t[i] != '(' || strncmp(t + i, "(allow", 6) || ident_char(t[i + 6])) continue;
    size_t hits[16]; int nops = 0, nhits = 0;
    for (size_t k = i + 6;;) {
      while (k < n && (t[k] == ' ' || t[k] == '\t' || t[k] == '\n')) k++;
      if (k >= n || !ident_char(t[k])) break;
      size_t e = k; while (e < n && ident_char(t[e])) e++;
      nops++;
      if (e - k == nl && !strncmp(t + k, name, nl) && nhits < 16) hits[nhits++] = k;
      k = e;
    }
    if (!nhits) continue;
    changed++;
    if (nhits == nops) blank_form(t, i);
    else for (int h = 0; h < nhits; h++) memset(t + hits[h], ' ', nl);
  }
  return changed;
}

/* Find the "(allow ..." form that contains byte offset `at` (skipping strings, #"..."
   regexes and ; comments) and blank it out. Only allow rules are ever removed, so the
   profile can only get stricter. Returns 1 if something was removed. */
static int drop_allow_at(char *t, size_t at) {
  size_t n = strlen(t), best = (size_t)-1;
  for (size_t i = 0; i < n && i <= at; i++) {
    if (t[i] == ';') { while (i < n && t[i] != '\n') i++; continue; }
    if (t[i] == '"') { i++; while (i < n && t[i] != '"') { if (t[i] == '\\') i++; i++; } continue; }
    if (t[i] == '(' && !strncmp(t + i, "(allow", 6) && !ident_char(t[i + 6])) {
      /* find its end */
      int depth = 0; size_t j = i;
      for (; j < n; j++) {
        char c = t[j];
        if (c == ';') { while (j < n && t[j] != '\n') j++; continue; }
        if (c == '"') { j++; while (j < n && t[j] != '"') { if (t[j] == '\\') j++; j++; } continue; }
        if (c == '(') depth++;
        else if (c == ')' && --depth == 0) break;
      }
      if (j >= at) best = i;   /* innermost (last-starting) allow that spans `at` */
    }
  }
  if (best == (size_t)-1) return 0;
  blank_form(t, best);
  return 1;
}
static size_t line_offset(const char *t, int line) {
  size_t off = 0;
  for (int l = 1; l < line && t[off]; off++) if (t[off] == '\n') l++;
  return off;
}

char *getenv(const char *);
static sb_profile *compile_for_10_6(const char *src, void *params, char **err) {
  if (!load()) { if (err) *err = strdup("libsnow: no /usr/lib/libsandbox.1.dylib"); return NULL; }
  /* SNOW_SANDBOX_AUDIO=0: run the audio service unsandboxed, in case some other audio
     driver's HAL plug-in needs more than audio_addendum allows. */
  const char *sa = getenv("SNOW_SANDBOX_AUDIO");
  if (strstr(src, "com.apple.audio.coreaudiod") && sa && *sa == '0') {
    slog("libsnow: sandbox: audio service unsandboxed (SNOW_SANDBOX_AUDIO=0)\n");
    char *e = NULL;
    sb_profile *p = r_compile("(version 1)\n(allow default)\n", params, &e);
    if (err) *err = e; else free(e);
    return p;
  }
  char *body = rewrite(src);
  buf defs = {0};
  bstr(&defs, prelude);
  sb_profile *prof = NULL;
  for (int round = 0; round < 64; round++) {
    /* (version 1) must stay first: put the definitions right after it. */
    buf all = {0};
    const char *v = strstr(body, "(version 1)");
    if (v) { bput(&all, body, v - body + 11); bstr(&all, "\n"); bstr(&all, defs.p); bstr(&all, v + 11); }
    else { bstr(&all, defs.p); bstr(&all, body); }
    bstr(&all, epilogue);
    if (strstr(body, "com.apple.audio.coreaudiod")) bstr(&all, audio_addendum);
    char *e = NULL;
    prof = r_compile(all.p, params, &e);
    free(all.p);
    if (prof) { if (err) *err = NULL; break; }
    char name[96];
    const char *ln = e ? strstr(e, "line ") : NULL;
    if (!unbound_name(e, name, sizeof name) && ln && (strstr(e, "does not apply") || strstr(e, "invalid") ||
                                                        strstr(e, "not allowed") || strstr(e, "unknown"))) {
      /* map the line in the compiled text back into body */
      int line = 0; for (const char *q = ln + 5; *q >= '0' && *q <= '9'; q++) line = line * 10 + (*q - '0');
      size_t hdr = v ? (size_t)(v - body) + 11 : 0, ins = v ? 1 + strlen(defs.p) : strlen(defs.p);
      buf again = {0};
      if (v) { bput(&again, body, hdr); bstr(&again, "\n"); bstr(&again, defs.p); bstr(&again, v + 11); }
      else { bstr(&again, defs.p); bstr(&again, body); }
      size_t at = line_offset(again.p, line);
      free(again.p);
      if (at >= hdr + ins && drop_allow_at(body, at - ins)) {
        char m[700]; snprintf(m, sizeof m, "libsnow: sandbox: 10.6 rejects an allow rule (%s); dropped it\n", e); slog(m);
        free(e);
        continue;
      }
    }
    if (!unbound_name(e, name, sizeof name)) {
      char m[600]; snprintf(m, sizeof m, "libsnow: sandbox: 10.6 compile failed: %s\n", e ? e : "?"); slog(m);
      if (err) *err = e ? e : strdup("compile failed"); else free(e);
      break;
    }
    char m[300], d[400];
    if (used_as_operation(body, name)) {
      /* Allow rules for it go: defined as some other operation, an unfiltered
         "(allow NAME)" (the GPU profile has (allow iokit-set-properties) below 10.9) would
         allow that one everywhere. What is left are deny rules: file-read-metadata there
         only ever denies more. */
      int k = strip_allow_op(body, name);
      snprintf(m, sizeof m, "libsnow: sandbox: 10.6 lacks operation %s (%d allow rules)\n", name, k);
      if (!used_as_operation(body, name)) { slog(m); free(e); continue; }
      snprintf(d, sizeof d, "(define %s file-read-metadata)\n", name);
    } else {
      snprintf(d, sizeof d, "(define (%s . args) (literal \"" SB_NEVER "\"))\n", name);
      snprintf(m, sizeof m, "libsnow: sandbox: 10.6 lacks filter %s\n", name);
    }
    slog(m); bstr(&defs, d);
    free(e);
  }
  free(body); free(defs.p);
  return prof;
}

/* ---- parameters: 10.6 layout, correct growth ---- */
typedef struct { char **kv; size_t n, cap; } sb_params;
EXPORT void *sandbox_create_params(void) {
  sb_params *p = calloc(1, sizeof *p);
  if (!p) return NULL;
  p->cap = 16;
  p->kv = calloc(p->cap + 2, sizeof(char *));
  if (!p->kv) { free(p); return NULL; }
  return p;
}
EXPORT int sandbox_set_param(void *v, const char *key, const char *value) {
  sb_params *p = v;
  if (!p || !key || !value) return 1;
  if (p->n + 2 > p->cap) {
    size_t cap = p->cap * 2;
    char **kv = realloc(p->kv, (cap + 2) * sizeof(char *));
    if (!kv) return 1;
    p->kv = kv; p->cap = cap;
  }
  p->kv[p->n] = strdup(key);
  p->kv[p->n + 1] = strdup(value);
  p->n += 2;
  p->kv[p->n] = NULL;
  return 0;
}
EXPORT void sandbox_free_params(void *v) {
  sb_params *p = v;
  if (!p) return;
  for (size_t i = 0; i < p->n; i++) free(p->kv[i]);
  free(p->kv); free(p);
}

/* ---- exported replacements ---- */
EXPORT void *sandbox_compile_string(const char *src, void *params, char **err) {
  return compile_for_10_6(src, params, err);
}
void snow_fileport_prestart(void);
EXPORT int sandbox_apply(void *p) {
  if (!load() || !p) return -1;
  snow_fileport_prestart();   /* bind the fileport socket while /tmp is still writable */
  sb_profile q;
  memcpy(&q, p, 3 * sizeof(void *));   /* builtin, data, size */
  q.extra = NULL;
  return r_apply(&q);
}
EXPORT int sandbox_init_with_parameters(const char *profile, uint64_t flags, const char *const params[],
                                        char **errorbuf) {
  (void)flags;
  if (errorbuf) *errorbuf = NULL;
  if (!load()) { if (errorbuf) *errorbuf = strdup("libsnow: no libsandbox"); return -1; }
  void *ps = sandbox_create_params();
  for (int i = 0; params && params[i] && params[i + 1]; i += 2) sandbox_set_param(ps, params[i], params[i + 1]);
  char *e = NULL;
  sb_profile *prof = compile_for_10_6(profile, ps, &e);
  sandbox_free_params(ps);
  if (!prof) { if (errorbuf) *errorbuf = e ? e : strdup("compile failed"); else free(e); return -1; }
  int rc = sandbox_apply(prof);
  if (r_free_profile) r_free_profile(prof);
  if (rc) { if (errorbuf) *errorbuf = strdup("libsnow: sandbox_apply failed"); return -1; }
  slog("libsnow: sandbox applied (10.6 seatbelt)\n");
  return 0;
}
