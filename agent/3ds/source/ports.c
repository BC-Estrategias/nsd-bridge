#include "ports.h"

#pragma GCC diagnostic ignored "-Wformat-truncation"

#include <3ds.h>
#include <curl/curl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "alog.h"
#include "nettune.h"
#include "ndp/ndp_defs.h"
#include "installer.h"
#include "updater.h"
#include "aurora.h"
#include "sources.h"
#include "translations.h"
#include "trpack.h"
#include "portpack.h"
#include "ui_internal.h"

#ifndef NSD_DEFAULT_PORTS_URL
#define NSD_DEFAULT_PORTS_URL ""
#endif

#define CONFIG_PATH "sdmc:/3ds/nintendo-dev-agent/config/ports-url"
#define PORTS_MAX 64
#define IO_SIZE (128u * 1024u)

extern const char nsd_ca_pem[], nsd_ca_pem_end[]; /* the Mozilla CA bundle, linked in by updater.c */

static bool g_init, g_cfg, g_link_default;
static char g_link[300], g_base[200], g_token[80];
static LightLock g_lock;
static prt_status g_st;
static port_entry g_ports[PORTS_MAX];
static int g_np;
static Thread g_worker;
static volatile bool g_busy, g_cancel;

static bool cancelled(void) { return __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE) || aptShouldClose(); }
static void touch(void) { g_st.revision++; }
static void set_state(prt_state s) { LightLock_Lock(&g_lock); g_st.state = s; touch(); LightLock_Unlock(&g_lock); }

/* ------------------------------------------------------------------------------------------------ config */
static bool slurp(const char *path, char *out, size_t cap) {
  FILE *f = fopen(path, "rb");
  size_t n;
  if (!f) return false;
  n = fread(out, 1, cap - 1, f);
  fclose(f);
  out[n] = '\0';
  return true;
}

/* The link in config/ports-url wins; without one the link this build ships with (NDEV_PORTS_URL) is used. */
static void load_config(void) {
  char line[300];
  size_t i;
  g_cfg = false;
  g_link_default = false;
  g_link[0] = g_base[0] = g_token[0] = '\0';
  if (slurp(CONFIG_PATH, line, sizeof line)) {
    for (i = 0; line[i]; i++) if (line[i] == '\r' || line[i] == '\n') { line[i] = '\0'; break; }
    if (tr_parse_share(line, g_base, sizeof g_base, g_token, sizeof g_token)) {
      snprintf(g_link, sizeof g_link, "%s", line);
      g_cfg = true;
      return;
    }
  }
  if (NSD_DEFAULT_PORTS_URL[0] && tr_parse_share(NSD_DEFAULT_PORTS_URL, g_base, sizeof g_base, g_token, sizeof g_token)) {
    snprintf(g_link, sizeof g_link, "%s", NSD_DEFAULT_PORTS_URL);
    g_cfg = true;
    g_link_default = true;
  }
}

bool port_configured(void) { return g_cfg; }

/* ------------------------------------------------------------------------------------------------ HTTP */
typedef struct { char *p; size_t n, cap, max; bool over; } buf;
static size_t sink_buf(char *ptr, size_t a, size_t b, void *ud) {
  buf *x = ud;
  size_t n = a * b;
  if (cancelled()) return 0;
  if (x->n + n + 1 > x->cap) {
    size_t nc = x->cap ? x->cap * 2 : 16384;
    char *np;
    while (nc < x->n + n + 1) nc *= 2;
    if (nc > x->max + 1) nc = x->max + 1;
    if (x->n + n + 1 > nc) { x->over = true; return 0; }
    np = realloc(x->p, nc);
    if (!np) { x->over = true; return 0; }
    x->p = np;
    x->cap = nc;
  }
  memcpy(x->p + x->n, ptr, n);
  x->n += n;
  x->p[x->n] = '\0';
  return n;
}

static CURL *g_c;
static CURLM *g_mh;
static int g_net_code;
static long g_http_code;
static char g_resp_etag[96];
static bool g_capture;
static long g_resp_status;

static const char PROPFIND_BODY[] =
    "<?xml version=\"1.0\"?><d:propfind xmlns:d=\"DAV:\"><d:prop><d:resourcetype/><d:getcontentlength/></d:prop></d:propfind>";

static size_t on_header(char *p, size_t a, size_t b, void *ud) {
  size_t n = a * b;
  (void)ud;
  if (n > 12 && !strncmp(p, "HTTP/", 5)) g_resp_status = strtol(p + 9, NULL, 10);
  else if (n > 6 && !strncasecmp(p, "ETag:", 5)) {
    const char *v = p + 5;
    size_t l;
    while (*v == ' ') v++;
    l = n - (size_t)(v - p);
    while (l && (v[l - 1] == '\r' || v[l - 1] == '\n' || v[l - 1] == ' ')) l--;
    if (l && l < sizeof g_resp_etag) { memcpy(g_resp_etag, v, l); g_resp_etag[l] = '\0'; }
  }
  return n;
}

static void apply_opts(CURL *c, const char *method, const char *path) {
  static char url[1000], enc[700], userpwd[100];
  static struct curl_blob ca;
  url_encode_path(path, enc, sizeof enc);
  snprintf(url, sizeof url, "%s/public.php/webdav/%s", g_base, enc);
  snprintf(userpwd, sizeof userpwd, "%s:", g_token);
  ca.data = (void *)nsd_ca_pem;
  ca.len = (size_t)(nsd_ca_pem_end - nsd_ca_pem);
  ca.flags = CURL_BLOB_NOCOPY;
  curl_easy_setopt(c, CURLOPT_URL, url);
  curl_easy_setopt(c, CURLOPT_USERAGENT, "NSD-Bridge/" NDP_AGENT_VERSION);
  curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
  curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(c, CURLOPT_CAINFO_BLOB, &ca);
  curl_easy_setopt(c, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 30L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 128L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_BUFFERSIZE, (long)IO_SIZE);
  curl_easy_setopt(c, CURLOPT_USERPWD, userpwd);
  curl_easy_setopt(c, CURLOPT_HTTPAUTH, (long)CURLAUTH_BASIC);
  if (method) curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
  curl_easy_setopt(c, CURLOPT_SOCKOPTFUNCTION, nsd_sockopt);
}

static bool http(const char *method, const char *path, const char *depth, const char *body, bool capture_etag, curl_write_callback sink, void *ud) {
  struct curl_slist *hdr = NULL;
  CURLcode code = CURLE_FAILED_INIT;
  int running = 1;
  long http_code = 0;
  curl_easy_reset(g_c);
  apply_opts(g_c, method, path);
  curl_easy_setopt(g_c, CURLOPT_WRITEFUNCTION, sink);
  curl_easy_setopt(g_c, CURLOPT_WRITEDATA, ud);
  if (depth) { static char dh[24]; snprintf(dh, sizeof dh, "Depth: %s", depth); hdr = curl_slist_append(hdr, dh); }
  if (body) {
    hdr = curl_slist_append(hdr, "Content-Type: application/xml");
    curl_easy_setopt(g_c, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(g_c, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
  }
  g_capture = capture_etag;
  if (g_capture) {
    g_resp_status = 0;
    g_resp_etag[0] = '\0';
    curl_easy_setopt(g_c, CURLOPT_HEADERFUNCTION, on_header);
  }
  if (hdr) curl_easy_setopt(g_c, CURLOPT_HTTPHEADER, hdr);
  curl_multi_add_handle(g_mh, g_c);
  while (running) {
    if (curl_multi_perform(g_mh, &running) != CURLM_OK) break;
    if (running) curl_multi_poll(g_mh, NULL, 0, 50, NULL);
    if (cancelled()) { code = CURLE_ABORTED_BY_CALLBACK; running = -1; break; }
  }
  if (running != -1) {
    CURLMsg *msg;
    int left;
    code = CURLE_RECV_ERROR;
    while ((msg = curl_multi_info_read(g_mh, &left)) != NULL) if (msg->msg == CURLMSG_DONE) code = msg->data.result;
  }
  curl_easy_getinfo(g_c, CURLINFO_RESPONSE_CODE, &http_code);
  curl_multi_remove_handle(g_mh, g_c);
  curl_slist_free_all(hdr);
  g_net_code = (int)code;
  g_http_code = http_code;
  return code == CURLE_OK && http_code > 0 && http_code < 400;
}

static void net_fail(const char *what) {
  alog("Ports: %s failed (curl %d, HTTP %ld)", what, g_net_code, g_http_code);
  set_state(PRT_ERROR);
}

static dav_entry *g_es;
#define ES_MAX 400
static int list_dir(const char *path) {
  static char p[420];
  buf b = {0, 0, 0, 2u * 1024u * 1024u, false};
  int n;
  if (path[0]) snprintf(p, sizeof p, "%s/", path);
  else p[0] = '\0';
  if (!http("PROPFIND", p, "1", PROPFIND_BODY, false, sink_buf, &b)) { free(b.p); return -1; }
  n = b.p ? dav_parse(b.p, b.n, g_es, ES_MAX) : 0;
  free(b.p);
  return n;
}

/* Fetches a small text file whole (markers, equipe.md, versao.txt, ...). Empty string on failure. */
static bool fetch_text(const char *path, char *out, size_t cap) {
  buf b = {0, 0, 0, 65536, false};
  bool ok = http("GET", path, NULL, NULL, false, sink_buf, &b);
  if (ok && b.p) snprintf(out, cap, "%s", b.p);
  else out[0] = '\0';
  free(b.p);
  return ok && b.p != NULL;
}

static void trim_newline(char *s) {
  size_t l = strlen(s);
  while (l && (s[l - 1] == '\n' || s[l - 1] == '\r' || s[l - 1] == ' ')) s[--l] = '\0';
}

/* ------------------------------------------------------------------------------------------------ catalog scan */
static bool looks_like_version_folder(const char *name) {
  const char *dot;
  if (name[0] != 'v' || !isdigit((unsigned char)name[1])) return false;
  dot = strchr(name, '.');
  if (!dot || !isdigit((unsigned char)dot[1])) return false;
  return true;
}

static void scan_game(const char *game_path, const char *visible_name, bool hidden) {
  static char p1[420], p2[420];
  static dav_entry top[ES_MAX];
  int ntop, i;
  char active3ds[16] = "", active_new3ds[16] = "";
  bool has_repo = false, has_any_version = false;
  char repo_text[400] = "";
  char best_version_name[32] = "";
  bool have_valid_version = false;
  port_entry e;

  ntop = list_dir(game_path);
  if (ntop < 0) { net_fail("listing a port"); return; }
  if (ntop > ES_MAX) ntop = ES_MAX;
  memcpy(top, g_es, sizeof top[0] * (size_t)ntop);

  memset(&e, 0, sizeof e);
  snprintf(e.name, sizeof e.name, "%s", visible_name);
  e.hidden = hidden;

  for (i = 0; i < ntop; i++) {
    if (top[i].is_dir) {
      if (!strcmp(top[i].name, "arquivos extras")) {
        char obr[16] = "";
        snprintf(p1, sizeof p1, "%s/arquivos extras/obrigatorio.md", game_path);
        fetch_text(p1, obr, sizeof obr);
        snprintf(p1, sizeof p1, "%s/arquivos extras/pacote.md", game_path);
        fetch_text(p1, e.extras_desc, sizeof e.extras_desc);
        e.has_extras = true;
        e.extras_mandatory = port_extras_mandatory(obr);
      } else if (looks_like_version_folder(top[i].name)) {
        has_any_version = true;
        snprintf(p1, sizeof p1, "%s/%s/versao.txt", game_path, top[i].name);
        {
          char vtext[600] = "";
          port_version pv;
          if (fetch_text(p1, vtext, sizeof vtext) && port_parse_versao(vtext, &pv)) {
            if (!have_valid_version || tr_version_cmp(top[i].name, best_version_name) > 0) {
              snprintf(best_version_name, sizeof best_version_name, "%s", top[i].name);
              have_valid_version = true;
              snprintf(e.version, sizeof e.version, "%s", pv.version);
              snprintf(e.cia_url, sizeof e.cia_url, "%s/public.php/webdav/%s/%s/%s/%s",
                       g_base, "", game_path, top[i].name, pv.cia.name); /* resolved further below once chosen */
              e.has_sha256 = pv.cia.has_sha256;
              memcpy(e.sha256, pv.cia.sha256, sizeof e.sha256);
            }
          }
          /* a malformed versao.txt just means this folder is skipped - Review Focus: fall back to the next-highest valid one */
        }
      }
    } else {
      if (!strcmp(top[i].name, "repositório.md")) { fetch_text(game_path, repo_text, sizeof repo_text); has_repo = true; }
      else if (!strcmp(top[i].name, "3ds.md")) { snprintf(p1, sizeof p1, "%s/3ds.md", game_path); fetch_text(p1, active3ds, sizeof active3ds); }
      else if (!strcmp(top[i].name, "new 3ds.md")) { snprintf(p1, sizeof p1, "%s/new 3ds.md", game_path); fetch_text(p1, active_new3ds, sizeof active_new3ds); }
      else if (!strcmp(top[i].name, "equipe.md")) { snprintf(p1, sizeof p1, "%s/equipe.md", game_path); fetch_text(p1, e.team, sizeof e.team); trim_newline(e.team); }
      else if (!strcmp(top[i].name, "instrução.md")) { snprintf(e.instr_path, sizeof e.instr_path, "%s/instrução.md", game_path); }
    }
  }

  if (port_prefers_github(has_repo, has_any_version)) {
    /* the repositório.md line is "<url>" or <url>; port_parse_versao/port_hex32_to_bytes don't apply here */
    char *lt, *gt;
    trim_newline(repo_text);
    lt = strchr(repo_text, '<');
    gt = strrchr(repo_text, '>');
    if (lt && gt && gt > lt) { *gt = '\0'; snprintf(e.cia_url, sizeof e.cia_url, "%s", lt + 1); }
    else snprintf(e.cia_url, sizeof e.cia_url, "%s", repo_text);
    e.from_github = true;
    snprintf(e.version, sizeof e.version, "latest");
    e.has_sha256 = false;
  } else if (have_valid_version) {
    snprintf(p2, sizeof p2, "%s/%s/%s", game_path, best_version_name, strrchr(e.cia_url, '/') ? strrchr(e.cia_url, '/') + 1 : "");
    /* resolve the final WebDAV URL for the chosen Nextcloud version's .cia */
    snprintf(e.cia_url, sizeof e.cia_url, "%s/public.php/webdav/%s", g_base, p2);
  } else {
    return; /* neither a usable GitHub source nor a usable Nextcloud version: nothing to install, skip this port */
  }

  trim_newline(active3ds);
  trim_newline(active_new3ds);
  if (!(device_is_new3ds() ? port_marker_active(active_new3ds) : port_marker_active(active3ds))) return;

  if (g_np < PORTS_MAX) g_ports[g_np++] = e;
}

static void scan_catalog(void) {
  static dav_entry root[ES_MAX];
  int nroot, g;
  g_np = 0;
  nroot = list_dir("");
  if (nroot < 0) { net_fail("listing the catalog"); return; }
  if (nroot > ES_MAX) nroot = ES_MAX;
  memcpy(root, g_es, sizeof root[0] * (size_t)nroot);
  for (g = 0; g < nroot && !cancelled(); g++) {
    if (!root[g].is_dir) continue;
    if (tr_name_hidden(root[g].name) && !tr_hidden_mode_get()) continue;
    scan_game(root[g].name, tr_visible_name(root[g].name), tr_name_hidden(root[g].name));
  }
}

/* ------------------------------------------------------------------------------------------------ worker thread */
static bool other_feature_busy(void) { return installer_busy() || updater_busy() || tr_busy() || aurora_busy() || src_busy(); }

static void run(void *arg) {
  (void)arg;
  set_state(PRT_LISTING);
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) { set_state(PRT_ERROR); goto done; }
  g_c = curl_easy_init();
  g_mh = curl_multi_init();
  g_es = malloc(ES_MAX * sizeof *g_es);
  if (!g_c || !g_mh || !g_es) { set_state(PRT_ERROR); goto cleanup; }
  scan_catalog();
  if (g_st.state != PRT_ERROR) set_state(PRT_READY);
cleanup:
  if (g_c) curl_easy_cleanup(g_c);
  if (g_mh) curl_multi_cleanup(g_mh);
  g_c = NULL;
  g_mh = NULL;
  free(g_es);
  g_es = NULL;
  curl_global_cleanup();
done:
  __atomic_store_n(&g_busy, false, __ATOMIC_RELEASE);
}

static bool start(void) {
  s32 prio = 0x30;
  if (!g_init || !g_cfg || __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE) || other_feature_busy()) return false;
  if (g_worker) { threadJoin(g_worker, UINT64_MAX); threadFree(g_worker); g_worker = NULL; }
  __atomic_store_n(&g_cancel, false, __ATOMIC_RELEASE);
  __atomic_store_n(&g_busy, true, __ATOMIC_RELEASE);
  svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
  g_worker = threadCreate(run, NULL, 96 * 1024, prio > 0x18 ? prio - 1 : prio, 0, false);
  if (!g_worker) { __atomic_store_n(&g_busy, false, __ATOMIC_RELEASE); return false; }
  return true;
}

bool port_busy(void) { return __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE); }

void port_list(bool force) {
  (void)force; /* no on-disk cache for the ports catalog yet: every call does a live scan - see the ledgered Ruling */
  g_st.active_index = -1;
  g_st.extras_state = PRT_EXTRAS_NONE;
  start();
}

void port_get(prt_status *out) {
  if (!g_init) { memset(out, 0, sizeof *out); out->active_index = -1; return; }
  LightLock_Lock(&g_lock);
  *out = g_st;
  LightLock_Unlock(&g_lock);
}

int port_count(void) { return g_np; }
const port_entry *port_at(int i) { return i >= 0 && i < g_np ? &g_ports[i] : NULL; }

void port_init(void) {
  if (g_init) return;
  LightLock_Init(&g_lock);
  g_st.active_index = -1;
  load_config();
  g_init = true;
}

void port_shutdown(void) {
  if (!g_init) return;
  __atomic_store_n(&g_cancel, true, __ATOMIC_RELEASE);
  if (g_worker) { threadJoin(g_worker, UINT64_MAX); threadFree(g_worker); g_worker = NULL; }
  g_init = false;
}
