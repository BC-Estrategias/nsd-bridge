#ifndef AGENT_TEXT_UI
#include "aurora.h"

#include <3ds.h>
#include <curl/curl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "alog.h"
#include "nettune.h"
#include "ndp/ndp_defs.h"
#include "ndp/ndp_sha256.h"
#include "aurora_manifest.h"
#include "installer.h"
#include "updater.h"
#include "translations.h"
#include "sources.h"
#include "ports.h"

#define MARKER_FILE "sdmc:/3ds/nintendo-dev-agent/config/aurora-installed"
#define DEST_ASSETS "sdmc:/Aurora/assets.pak"
#define DEST_FIRM   "sdmc:/luma/payloads/Aurora.firm"
#define DEST_BIN    "sdmc:/AURORAOS.BIN"
#define IO_SIZE (64u * 1024u)
#define JSON_LIMIT (256u * 1024u)

/* The same bundled Mozilla CA blob updater.c links in via .incbin (agent/3ds/data/cacert.pem); not
 * re-embedded here to avoid a duplicate .global symbol, just referenced. */
extern const char nsd_ca_pem[], nsd_ca_pem_end[];

static LightLock g_lock;
static aur_status g_st;
static aurora_release g_rel;
static Thread g_worker;
static bool g_init, g_busy, g_cancel, g_installing;

static bool cancelled(void) { return __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE) || aptShouldClose(); }

static void publish(aur_state s, const char *msg) {
  LightLock_Lock(&g_lock);
  g_st.state = s;
  g_st.progress = 0;
  g_st.revision++;
  snprintf(g_st.message, sizeof g_st.message, "%s", msg ? msg : "");
  LightLock_Unlock(&g_lock);
}
static void progress(unsigned pct) {
  if (pct > 100) pct = 100;
  LightLock_Lock(&g_lock);
  if (g_st.progress != pct) { g_st.progress = pct; g_st.revision++; }
  LightLock_Unlock(&g_lock);
}

void aurora_get(aur_status *out) {
  if (!g_init) { memset(out, 0, sizeof *out); return; }
  LightLock_Lock(&g_lock);
  *out = g_st;
  LightLock_Unlock(&g_lock);
}
bool aurora_busy(void) { return __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE); }

static bool read_marker(char *tag, size_t tag_cap, char *pub, size_t pub_cap) {
  FILE *f = fopen(MARKER_FILE, "rb");
  size_t i;
  if (!f) return false;
  if (!fgets(tag, (int)tag_cap, f)) { fclose(f); return false; }
  if (!fgets(pub, (int)pub_cap, f)) pub[0] = '\0';
  fclose(f);
  for (i = 0; tag[i]; i++) if (tag[i] == '\r' || tag[i] == '\n') { tag[i] = '\0'; break; }
  for (i = 0; pub[i]; i++) if (pub[i] == '\r' || pub[i] == '\n') { pub[i] = '\0'; break; }
  return tag[0] != '\0';
}

static void write_marker(const char *tag, const char *published_at) {
  FILE *f;
  mkdir("sdmc:/3ds", 0777);
  mkdir("sdmc:/3ds/nintendo-dev-agent", 0777);
  mkdir("sdmc:/3ds/nintendo-dev-agent/config", 0777);
  f = fopen(MARKER_FILE, "wb");
  if (!f) return;
  fprintf(f, "%s\n%s\n", tag, published_at);
  fclose(f);
}

static const char *dest_for(int slot) {
  switch (slot) {
    case AURORA_FILE_ASSETS: return DEST_ASSETS;
    case AURORA_FILE_FIRM: return DEST_FIRM;
    default: return DEST_BIN;
  }
}
static void ensure_parent(int slot) {
  switch (slot) {
    case AURORA_FILE_ASSETS: mkdir("sdmc:/Aurora", 0777); break;
    case AURORA_FILE_FIRM: mkdir("sdmc:/luma", 0777); mkdir("sdmc:/luma/payloads", 0777); break;
    default: break; /* AURORAOS.BIN goes straight to the SD root, which always exists */
  }
}

typedef struct {
  char *buf;           /* JSON mode */
  size_t size, cap;
  FILE *file;          /* download mode */
  uint32_t expected;
  unsigned char *io;   /* batches small TLS records into bigger SD writes */
  size_t pending;
  bool io_error;
} transfer;

static bool flush_io(transfer *t) {
  if (!t->pending) return true;
  if (fwrite(t->io, 1, t->pending, t->file) != t->pending) { t->io_error = true; return false; }
  t->pending = 0;
  return true;
}

static size_t on_data(void *ptr, size_t a, size_t b, void *ud) {
  transfer *t = ud;
  size_t n = a * b;
  size_t limit = t->file ? t->expected : JSON_LIMIT;
  if (a && b > SIZE_MAX / a) return 0;
  if (cancelled() || t->size > limit || n > limit - t->size) return 0;
  if (t->file) {
    const unsigned char *src = ptr;
    size_t left = n;
    while (left) {
      size_t take = IO_SIZE - t->pending;
      if (take > left) take = left;
      memcpy(t->io + t->pending, src, take);
      t->pending += take;
      src += take;
      left -= take;
      if (t->pending == IO_SIZE && !flush_io(t)) return 0;
    }
    progress(t->expected ? (unsigned)((uint64_t)(t->size + n) * 100u / t->expected) : 0);
  } else {
    if (t->size + n + 1 > t->cap) {
      size_t cap = t->size + n + 4096;
      char *p = realloc(t->buf, cap);
      if (!p) return 0;
      t->buf = p;
      t->cap = cap;
    }
    memcpy(t->buf + t->size, ptr, n);
    t->buf[t->size + n] = '\0';
  }
  t->size += n;
  return n;
}

static int on_progress(void *p, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
  (void)p; (void)a; (void)b; (void)c; (void)d;
  return cancelled() ? 1 : 0;
}

static bool fetch(const char *url, transfer *t) {
  CURL *c = curl_easy_init();
  struct curl_blob ca;
  CURLcode code;
  long http = 0;
  char err[CURL_ERROR_SIZE] = {0};
  if (!c) return false;
  ca.data = (void *)nsd_ca_pem;
  ca.len = (size_t)(nsd_ca_pem_end - nsd_ca_pem);
  ca.flags = CURL_BLOB_NOCOPY;
  curl_easy_setopt(c, CURLOPT_ERRORBUFFER, err);
  curl_easy_setopt(c, CURLOPT_URL, url);
  curl_easy_setopt(c, CURLOPT_SOCKOPTFUNCTION, nsd_sockopt);
  curl_easy_setopt(c, CURLOPT_USERAGENT, "NSD-Bridge/" NDP_AGENT_VERSION);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
  curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
  curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https");
  curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(c, CURLOPT_CAINFO_BLOB, &ca);
  curl_easy_setopt(c, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
  curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 30L);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, t->file ? 600L : 60L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 128L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 20L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_BUFFERSIZE, (long)IO_SIZE);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, t);
  curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
  code = curl_easy_perform(c);
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &http);
  curl_easy_cleanup(c);
  if (code != CURLE_OK || http != 200) {
    alog("Aurora: transfer failed (curl %d: %s, http %ld) %s", (int)code, curl_easy_strerror(code), http, err);
    return false;
  }
  return true;
}

static bool verify_file(const char *path, uint32_t expected_size, const char *expected_sha256) {
  FILE *f = fopen(path, "rb");
  unsigned char *buf = malloc(IO_SIZE);
  uint8_t digest[32];
  ndp_sha256_ctx sha;
  char hex[65];
  size_t n, total = 0;
  int i;
  if (!f || !buf) { if (f) fclose(f); free(buf); return false; }
  ndp_sha256_init(&sha);
  while ((n = fread(buf, 1, IO_SIZE, f)) > 0) {
    if (cancelled()) { fclose(f); free(buf); return false; }
    ndp_sha256_update(&sha, buf, n);
    total += n;
  }
  fclose(f);
  free(buf);
  ndp_sha256_final(&sha, digest);
  for (i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
  return total == expected_size && strcmp(hex, expected_sha256) == 0;
}

static void run_job(void *arg) {
  bool ok = false, curl_ready = false;
  (void)arg;
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) goto done;
  curl_ready = true;

  if (!g_installing) {
    transfer t;
    aurora_release cand;
    int pr;
    memset(&t, 0, sizeof t);
    if (!fetch("https://api.github.com/repos/" AURORA_REPOSITORY "/releases?per_page=1", &t)) {
      free(t.buf);
      goto done;
    }
    pr = aurora_parse_release(t.buf ? t.buf : "", t.size, &cand);
    free(t.buf);
    if (pr < 0) { publish(AUR_ERROR, "invalid release data"); goto done; }
    if (pr == 0) { publish(AUR_ERROR, "no release found"); goto done; }
    LightLock_Lock(&g_lock);
    g_rel = cand;
    snprintf(g_st.latest_tag, sizeof g_st.latest_tag, "%s", cand.tag);
    snprintf(g_st.latest_published_at, sizeof g_st.latest_published_at, "%s", cand.published_at);
    g_st.is_update = g_st.installed_tag[0] && strcmp(g_st.installed_tag, g_st.latest_tag) != 0;
    LightLock_Unlock(&g_lock);
    publish(AUR_READY, "");
    ok = true;
  } else {
    static const int slots[3] = { AURORA_FILE_ASSETS, AURORA_FILE_FIRM, AURORA_FILE_BIN };
    bool all_ok = true;
    int i;
    for (i = 0; i < 3; i++) {
      int slot = slots[i];
      const char *dest = dest_for(slot);
      char tmp[300];
      transfer t;
      bool fetched;
      snprintf(tmp, sizeof tmp, "%s.tmp", dest);
      LightLock_Lock(&g_lock);
      g_st.file_index = (unsigned)slot;
      LightLock_Unlock(&g_lock);
      publish(AUR_DOWNLOADING, "");
      ensure_parent(slot); /* the .tmp file below lands in the same (possibly not-yet-created) folder as dest */
      memset(&t, 0, sizeof t);
      t.expected = g_rel.files[slot].size;
      t.io = malloc(IO_SIZE);
      t.file = t.io ? fopen(tmp, "wb") : NULL;
      if (!t.file) { free(t.io); publish(AUR_ERROR, "cannot write to the SD card"); all_ok = false; break; }
      fetched = fetch(g_rel.files[slot].url, &t);
      if (fetched) fetched = flush_io(&t) && t.size == t.expected;
      if (fclose(t.file) != 0) fetched = false;
      free(t.io);
      if (!fetched) { remove(tmp); all_ok = false; break; }
      publish(AUR_VERIFYING, "");
      if (!verify_file(tmp, g_rel.files[slot].size, g_rel.files[slot].sha256)) {
        remove(tmp); publish(AUR_ERROR, "download check failed"); all_ok = false; break;
      }
      if (cancelled()) { remove(tmp); all_ok = false; break; }
      publish(AUR_INSTALLING, "");
      remove(dest);
      if (rename(tmp, dest) != 0) { remove(tmp); publish(AUR_ERROR, "cannot write to the SD card"); all_ok = false; break; }
    }
    if (all_ok) {
      write_marker(g_rel.tag, g_rel.published_at);
      LightLock_Lock(&g_lock);
      snprintf(g_st.installed_tag, sizeof g_st.installed_tag, "%s", g_rel.tag);
      g_st.is_update = false;
      LightLock_Unlock(&g_lock);
      publish(AUR_DONE, "");
      ok = true;
      alog("Aurora: %s installed", g_rel.tag);
    }
  }
done:
  if (curl_ready) curl_global_cleanup();
  {
    aur_status s;
    aurora_get(&s);
    if (!ok && s.state != AUR_ERROR) publish(AUR_ERROR, cancelled() ? "cancelled" : "connection failed");
  }
  __atomic_store_n(&g_busy, false, __ATOMIC_RELEASE);
}

static void start(bool installing) {
  s32 prio = 0x30;
  int net_prio;
  if (!g_init || aurora_busy()) return; /* a second press while our own job is running is a no-op */
  if (installer_busy() || updater_busy() || tr_busy() || src_busy() || port_busy()) {
    publish(AUR_ERROR, "another download or install is running");
    return;
  }
  if (g_worker) { threadJoin(g_worker, UINT64_MAX); threadFree(g_worker); g_worker = NULL; }
  if (installing) {
    aur_status s;
    aurora_get(&s);
    if (s.state != AUR_READY) return;
  }
  g_installing = installing;
  __atomic_store_n(&g_cancel, false, __ATOMIC_RELEASE);
  __atomic_store_n(&g_busy, true, __ATOMIC_RELEASE);
  publish(installing ? AUR_DOWNLOADING : AUR_CHECKING, "");
  svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
  net_prio = prio > 0x18 ? prio - 1 : prio;
  g_worker = threadCreate(run_job, NULL, 96 * 1024, net_prio, 0, false);
  if (!g_worker) { __atomic_store_n(&g_busy, false, __ATOMIC_RELEASE); publish(AUR_ERROR, "cannot start the install"); }
}

void aurora_check(void) { start(false); }
void aurora_install(void) { start(true); }
void aurora_cancel(void) { __atomic_store_n(&g_cancel, true, __ATOMIC_RELEASE); }

void aurora_dismiss(void) {
  aur_status s;
  aurora_get(&s);
  if (s.state == AUR_DONE || s.state == AUR_ERROR) publish(s.latest_tag[0] ? AUR_READY : AUR_IDLE, "");
}

void aurora_init(void) {
  char tag[32], pub[32];
  if (g_init) return;
  LightLock_Init(&g_lock);
  memset(&g_st, 0, sizeof g_st);
  if (read_marker(tag, sizeof tag, pub, sizeof pub))
    snprintf(g_st.installed_tag, sizeof g_st.installed_tag, "%s", tag);
  g_init = true;
}

void aurora_shutdown(void) {
  if (!g_init) return;
  __atomic_store_n(&g_cancel, true, __ATOMIC_RELEASE);
  if (g_worker) { threadJoin(g_worker, UINT64_MAX); threadFree(g_worker); g_worker = NULL; }
  g_init = false;
}
#endif /* !AGENT_TEXT_UI */
