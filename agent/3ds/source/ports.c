#include "ports.h"

#pragma GCC diagnostic ignored "-Wformat-truncation"

#include <3ds.h>
#include <curl/curl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <zlib.h>

#include "alog.h"
#include "nettune.h"
#include "ndp/ndp_defs.h"
#include "installer.h"
#include "updater.h"
#include "aurora.h"
#include "sources.h"
#include "translations.h"
#include "trpack.h"
#include "tzip.h"
#include "portpack.h"
#include "ui_internal.h"

#ifndef NSD_DEFAULT_PORTS_URL
#define NSD_DEFAULT_PORTS_URL ""
#endif

#define CONFIG_PATH "sdmc:/3ds/nintendo-dev-agent/config/ports-url"
#define PORTS_CACHE_PATH "sdmc:/3ds/nintendo-dev-agent/cache/ports.txt"
#define PORTS_MAX 64
#define IO_SIZE (128u * 1024u)

extern const char nsd_ca_pem[], nsd_ca_pem_end[]; /* the Mozilla CA bundle, linked in by updater.c */

static bool g_init, g_cfg, g_link_default;
static char g_link[300], g_base[200], g_token[80];
static char g_catalog_etag[72]; /* the share root's etag when the saved catalog was made */
static LightLock g_lock;
static prt_status g_st;
static port_entry g_ports[PORTS_MAX];
static int g_np;
static Thread g_worker;
static volatile bool g_busy, g_cancel, g_net_busy;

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

static bool http(const char *method, const char *path, const char *depth, const char *body, bool capture_etag, bool nobody, curl_write_callback sink, void *ud) {
  struct curl_slist *hdr = NULL;
  CURLcode code = CURLE_FAILED_INIT;
  int running = 1;
  long http_code = 0;
  curl_easy_reset(g_c);
  apply_opts(g_c, method, path);
  if (nobody) curl_easy_setopt(g_c, CURLOPT_NOBODY, 1L); /* a true HEAD: no response body at all, not just a discarded one */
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

/* A URL installer_enqueue_url() can use directly: the share's token embedded as the Basic-auth user
 * (https://TOKEN:@host/public.php/webdav/path), the same pattern sources.c's own src_entry_url()
 * uses for the same reason - installer.c's downloader has no idea this module even has a token. */
static bool webdav_url_with_token(const char *rel, char *out, size_t cap) {
  char enc[700];
  const char *host = strstr(g_base, "://");
  if (!host) return false;
  host += 3;
  url_encode_path(rel, enc, sizeof enc);
  snprintf(out, cap, "https://%s:@%s/public.php/webdav/%s", g_token, host, enc);
  return true;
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
  if (!http("PROPFIND", p, "1", PROPFIND_BODY, false, false, sink_buf, &b)) { free(b.p); return -1; }
  n = b.p ? dav_parse(b.p, b.n, g_es, ES_MAX) : 0;
  free(b.p);
  return n;
}

/* Fetches a small text file whole (markers, equipe.md, versao.txt, ...). Empty string on failure. */
static bool fetch_text(const char *path, char *out, size_t cap) {
  buf b = {0, 0, 0, 65536, false};
  bool ok = http("GET", path, NULL, NULL, false, false, sink_buf, &b);
  if (ok && b.p) snprintf(out, cap, "%s", b.p);
  else out[0] = '\0';
  free(b.p);
  return ok && b.p != NULL;
}

static void trim_newline(char *s) {
  size_t l = strlen(s);
  while (l && (s[l - 1] == '\n' || s[l - 1] == '\r' || s[l - 1] == ' ')) s[--l] = '\0';
}

/* A HEAD-equivalent: a GET whose body we discard, keeping only the ETag header. */
static size_t sink_discard(char *ptr, size_t a, size_t b, void *ud) { (void)ptr; (void)ud; return a * b; }
static bool fetch_etag(const char *path, char *out, size_t cap) {
  bool ok = http("HEAD", path, NULL, NULL, true, true, sink_discard, NULL);
  if (ok) snprintf(out, cap, "%s", g_resp_etag);
  else out[0] = '\0';
  return ok;
}

static const char ETAG_BODY[] =
    "<?xml version=\"1.0\"?><d:propfind xmlns:d=\"DAV:\"><d:prop><d:getetag/></d:prop></d:propfind>";

/* A folder's etag changes whenever anything inside it does (Nextcloud), so one small request tells
 * whether the saved catalog is still current - mirrors translations.c's own fetch_etag(). Distinct
 * from the per-file fetch_etag() above: Nextcloud's PROPFIND answer carries the etag in the XML
 * body, not as a plain HTTP response header, so this reads the body instead of on_header(). */
static bool fetch_root_etag(char *out, size_t cap) {
  buf b = {0, 0, 0, 8191, false};
  const char *e;
  size_t n = 0;
  out[0] = '\0';
  if (!http("PROPFIND", "", "0", ETAG_BODY, false, false, sink_buf, &b) || !b.p) { free(b.p); return false; }
  e = strstr(b.p, "getetag>");
  if (e) {
    for (e += 8; *e && *e != '<' && n + 1 < cap; e++)
      if ((*e >= '0' && *e <= '9') || (*e >= 'a' && *e <= 'z') || (*e >= 'A' && *e <= 'Z') || *e == '-' || *e == '_') out[n++] = *e;
    out[n] = '\0';
  }
  free(b.p);
  return n > 0;
}

static void clean_field(char *t) { for (; *t; t++) if (*t == '\t' || *t == '\n' || *t == '\r') *t = ' '; }

/* ------------------------------------------------------------------------------------------------ catalog scan */
/* Strict on purpose: only "v" followed by digits and dots (e.g. "v1.2"), nothing else - a name
 * like "v1.0 antigo" or "v1.0-beta" must never reach tr_version_cmp as a version folder. */
static bool looks_like_version_folder(const char *name) {
  const char *p = name;
  bool saw_digit = false;
  if (*p != 'v') return false;
  for (p++; *p; p++) {
    if (isdigit((unsigned char)*p)) saw_digit = true;
    else if (*p != '.') return false;
  }
  return saw_digit;
}

static void scan_game(const char *game_path, const char *visible_name, bool hidden) {
  static char p1[420], p2[420];
  static dav_entry top[ES_MAX];
  int ntop, i;
  char active3ds[16] = "", active_new3ds[16] = "";
  bool has_repo = false, has_any_version = false;
  char repo_text[400] = "";
  char best_version_name[32] = "", best_cia_name[64] = "";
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
        trim_newline(e.extras_desc);
        clean_field(e.extras_desc); /* goes into the tab-delimited cache file - a stray tab/newline would corrupt it */
        e.has_extras = true;
        e.extras_mandatory = port_extras_mandatory(obr);
        snprintf(e.extras_path, sizeof e.extras_path, "%s/arquivos extras/pacote.zip", game_path);
      } else if (looks_like_version_folder(top[i].name)) {
        has_any_version = true;
        snprintf(p1, sizeof p1, "%s/%s/versao.txt", game_path, top[i].name);
        {
          char vtext[600] = "";
          port_version pv;
          if (fetch_text(p1, vtext, sizeof vtext) && port_parse_versao(vtext, &pv)) {
            if (!have_valid_version || tr_version_cmp(top[i].name, best_version_name) > 0) {
              snprintf(best_version_name, sizeof best_version_name, "%s", top[i].name);
              snprintf(best_cia_name, sizeof best_cia_name, "%s", pv.cia.name);
              have_valid_version = true;
              snprintf(e.version, sizeof e.version, "%s", pv.version);
              e.has_sha256 = pv.cia.has_sha256;
              memcpy(e.sha256, pv.cia.sha256, sizeof e.sha256);
            }
          }
          /* a malformed versao.txt just means this folder is skipped - Review Focus: fall back to the next-highest valid one */
        }
      }
    } else {
      if (!strcmp(top[i].name, "repositório.md")) { snprintf(p1, sizeof p1, "%s/repositório.md", game_path); fetch_text(p1, repo_text, sizeof repo_text); has_repo = true; }
      else if (!strcmp(top[i].name, "3ds.md")) { snprintf(p1, sizeof p1, "%s/3ds.md", game_path); fetch_text(p1, active3ds, sizeof active3ds); }
      else if (!strcmp(top[i].name, "new 3ds.md")) { snprintf(p1, sizeof p1, "%s/new 3ds.md", game_path); fetch_text(p1, active_new3ds, sizeof active_new3ds); }
      else if (!strcmp(top[i].name, "equipe.md")) { snprintf(p1, sizeof p1, "%s/equipe.md", game_path); fetch_text(p1, e.team, sizeof e.team); trim_newline(e.team); clean_field(e.team); }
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
    snprintf(p2, sizeof p2, "%s/%s/%s", game_path, best_version_name, best_cia_name);
    if (!webdav_url_with_token(p2, e.cia_url, sizeof e.cia_url)) return;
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

/* ------------------------------------------------------------------------------------------------ on-disk cache */
/* Mirrors translations.c's own save_cache()/load_cache(): a tab-delimited line per port_entry, a
 * header line tying the file to the configured catalog link (so a changed ports-url config can't
 * read a stale cache written for a different share), and the share root's etag so a cheap PROPFIND
 * can tell whether anything changed before doing a full re-scan. */
static void save_cache(void) {
  FILE *f;
  int i;
  mkdir("sdmc:/3ds/nintendo-dev-agent/cache", 0777);
  f = fopen(PORTS_CACHE_PATH, "wb");
  if (!f) return;
  fprintf(f, "# %s\n~ %s\n", g_link, g_catalog_etag);
  for (i = 0; i < g_np; i++) {
    const port_entry *e = &g_ports[i];
    char hex[65] = "";
    if (e->has_sha256) { int j; for (j = 0; j < 32; j++) snprintf(hex + j * 2, 3, "%02x", e->sha256[j]); }
    fprintf(f, "%s\t%d\t%s\t%s\t%d\t%s\t%d\t%s\t%d\t%s\t%d\t%s\t%s\n",
            e->name, e->hidden, e->team, e->version, e->from_github, e->cia_url,
            e->has_sha256, hex, e->has_extras, e->extras_path, e->extras_mandatory, e->extras_desc, e->instr_path);
  }
  fclose(f);
}

static bool load_cache(void) {
  FILE *f = fopen(PORTS_CACHE_PATH, "rb");
  static char line[2048];
  bool ok = false;
  if (!f) return false;
  if (fgets(line, sizeof line, f) && line[0] == '#' && line[1] == ' ') {
    size_t l = strlen(line);
    while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
    ok = !strcmp(line + 2, g_link);
  }
  g_np = 0;
  g_catalog_etag[0] = '\0';
  if (ok) {
    ok = fgets(line, sizeof line, f) && line[0] == '~' && line[1] == ' ';
    if (ok) {
      size_t l = strlen(line);
      while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
      snprintf(g_catalog_etag, sizeof g_catalog_etag, "%s", line + 2);
    }
  }
  while (ok && g_np < PORTS_MAX && fgets(line, sizeof line, f)) {
    char *fields[13], *p = line;
    int nf = 0;
    port_entry e;
    size_t l = strlen(line);
    while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
    while (nf < 13) {
      char *t = strchr(p, '\t');
      fields[nf++] = p;
      if (!t) break;
      *t = '\0';
      p = t + 1;
    }
    if (nf < 13) continue; /* a malformed/truncated line: skip it, keep the rest of the cache */
    memset(&e, 0, sizeof e);
    snprintf(e.name, sizeof e.name, "%s", fields[0]);
    e.hidden = atoi(fields[1]) != 0;
    snprintf(e.team, sizeof e.team, "%s", fields[2]);
    snprintf(e.version, sizeof e.version, "%s", fields[3]);
    e.from_github = atoi(fields[4]) != 0;
    snprintf(e.cia_url, sizeof e.cia_url, "%s", fields[5]);
    e.has_sha256 = atoi(fields[6]) != 0 && port_hex32_to_bytes(fields[7], e.sha256);
    e.has_extras = atoi(fields[8]) != 0;
    snprintf(e.extras_path, sizeof e.extras_path, "%s", fields[9]);
    e.extras_mandatory = atoi(fields[10]) != 0;
    snprintf(e.extras_desc, sizeof e.extras_desc, "%s", fields[11]);
    snprintf(e.instr_path, sizeof e.instr_path, "%s", fields[12]);
    g_ports[g_np++] = e;
  }
  fclose(f);
  if (!ok) g_np = 0;
  return ok && g_np > 0;
}

/* ------------------------------------------------------------------------------------------------ worker thread */
/* ------------------------------------------------------------------------------------------------ extras (arquivos extras/pacote.zip) */
#define EXTRAS_DIR "sdmc:/3ds/nintendo-dev-agent/cache"
#define ZBUF (32u * 1024u)

static void extras_sidecar_path(const char *name, char *out, size_t cap) {
  size_t i, n = strlen(name);
  char slug[96];
  if (n >= sizeof slug) n = sizeof slug - 1;
  for (i = 0; i < n; i++) slug[i] = isalnum((unsigned char)name[i]) ? name[i] : '_';
  slug[n] = '\0';
  snprintf(out, cap, EXTRAS_DIR "/ports-extras-%s.txt", slug);
}

static void set_extras_state(prt_extras_state s) { LightLock_Lock(&g_lock); g_st.extras_state = s; touch(); LightLock_Unlock(&g_lock); }

static bool extras_mkdir_p(const char *rel_dir) {
  static char path[340];
  const char *s = rel_dir;
  while (*s) {
    const char *e = strchr(s, '/');
    size_t l = (size_t)((e ? e : s + strlen(s)) - rel_dir);
    snprintf(path, sizeof path, "sdmc:/%.*s", (int)l, rel_dir);
    mkdir(path, 0777);
    if (!e) break;
    s = e + 1;
  }
  return true;
}

/* Streams straight to the open temp file instead of buffering the whole body in RAM - a large
 * extras package could otherwise exceed a 3DS's total memory before a single byte reaches disk. */
typedef struct { FILE *f; uint64_t got, max; bool over; } file_sink;
static size_t sink_file(char *ptr, size_t a, size_t b, void *ud) {
  file_sink *x = ud;
  size_t n = a * b;
  if (cancelled()) return 0;
  if (x->got + n > x->max) { x->over = true; return 0; }
  if (fwrite(ptr, 1, n, x->f) != n) return 0;
  x->got += n;
  return n;
}

/* Downloads the whole zip to a temp file, then extracts entries under "3ds/" (no ".." component)
 * straight onto the SD card. Returns false on any failure, leaving no sidecar (so it retries). */
static bool extras_download_and_extract(const char *zip_path) {
  static char tmp[320];
  FILE *zf;
  uint8_t *tail = NULL, *cd = NULL, *in = NULL, *out = NULL;
  uint32_t cdoff = 0, cdsize = 0, cdcount = 0;
  size_t tn, pos = 0;
  struct stat sb;
  bool ok = false;

  snprintf(tmp, sizeof tmp, EXTRAS_DIR "/pacote.zip.tmp");
  mkdir(EXTRAS_DIR, 0777);
  set_extras_state(PRT_EXTRAS_DOWNLOADING);
  {
    FILE *f = fopen(tmp, "wb");
    file_sink fs = {NULL, 0, 512ull * 1024u * 1024u, false};
    bool got;
    if (!f) return false;
    fs.f = f;
    got = http("GET", zip_path, NULL, NULL, false, false, sink_file, &fs);
    fclose(f);
    if (!got || cancelled() || fs.over) { remove(tmp); return false; }
  }

  set_extras_state(PRT_EXTRAS_EXTRACTING);
  zf = fopen(tmp, "rb");
  if (!zf || stat(tmp, &sb) != 0) goto done;
  tn = (size_t)sb.st_size < 65557u ? (size_t)sb.st_size : 65557u;
  tail = malloc(tn);
  if (!tail || fseeko(zf, sb.st_size - (off_t)tn, SEEK_SET) != 0 || fread(tail, 1, tn, zf) != tn) goto done;
  if (tzip_eocd(tail, tn, (uint64_t)sb.st_size, &cdoff, &cdsize, &cdcount) != 0 || cdsize > 8u * 1024u * 1024u) goto done;
  cd = malloc(cdsize ? cdsize : 1);
  if (!cd || fseeko(zf, (off_t)cdoff, SEEK_SET) != 0 || (cdsize && fread(cd, 1, cdsize, zf) != cdsize)) goto done;
  in = malloc(ZBUF);
  out = malloc(ZBUF);
  if (!in || !out) goto done;

  {
    tzip_ent e;
    int r;
    static char rel[400], dst[420], wtmp[440];
    while ((r = tzip_next(cd, cdsize, &pos, &e)) == TZIP_ENTRY) {
      FILE *wf;
      uint8_t lh[30];
      size_t hl;
      uint64_t remaining = e.csize, produced = 0;
      uint32_t crc = crc32(0L, Z_NULL, 0);
      const char *slash, *base;
      if (e.name_len == 0 || e.name_len >= sizeof rel) goto done;
      memcpy(rel, e.name, e.name_len);
      rel[e.name_len] = '\0';
      if (rel[e.name_len - 1] == '/') continue; /* a folder entry */
      /* macOS's own "Compress" always adds a __MACOSX/ sibling tree - skip it, never abort the
       * whole extraction over it, same as translations.c's own zip loader does. */
      if (!strncmp(rel, "__MACOSX/", 9)) continue;
      base = strrchr(rel, '/'); base = base ? base + 1 : rel;
      if (tr_skip_name(base)) continue; /* .DS_Store, Thumbs.db, AppleDouble ._x, ... */
      if (strncmp(rel, "3ds/", 4) != 0 || !tr_path_ok(rel)) goto done; /* path-safety: only under 3ds/, never ".." */
      slash = strrchr(rel, '/');
      if (slash) { char dirrel[400]; snprintf(dirrel, sizeof dirrel, "%.*s", (int)(slash - rel), rel); extras_mkdir_p(dirrel); }
      snprintf(dst, sizeof dst, "sdmc:/%s", rel);
      snprintf(wtmp, sizeof wtmp, "%s.nsdtmp", dst);
      wf = fopen(wtmp, "wb");
      if (!wf) goto done;
      if (fseeko(zf, (off_t)e.lho, SEEK_SET) != 0 || fread(lh, 1, 30, zf) != 30 || tzip_local_len(lh, 30, &hl) != 0 ||
          fseeko(zf, (off_t)(e.lho + hl), SEEK_SET) != 0) { fclose(wf); remove(wtmp); goto done; }
      if (e.method == 0) {
        while (remaining && !cancelled()) {
          size_t n = remaining < ZBUF ? (size_t)remaining : ZBUF;
          if (fread(in, 1, n, zf) != n) { fclose(wf); remove(wtmp); goto done; }
          crc = crc32(crc, in, (uInt)n);
          if (fwrite(in, 1, n, wf) != n) { fclose(wf); remove(wtmp); goto done; }
          remaining -= n;
          produced += n;
        }
      } else {
        z_stream z;
        int zr = Z_OK;
        memset(&z, 0, sizeof z);
        if (inflateInit2(&z, -15) != Z_OK) { fclose(wf); remove(wtmp); goto done; }
        while (zr != Z_STREAM_END && !cancelled()) {
          size_t got;
          if (z.avail_in == 0) {
            size_t n = remaining < ZBUF ? (size_t)remaining : ZBUF;
            if (n == 0 || fread(in, 1, n, zf) != n) { inflateEnd(&z); fclose(wf); remove(wtmp); goto done; }
            z.next_in = in;
            z.avail_in = (uInt)n;
            remaining -= n;
          }
          z.next_out = out;
          z.avail_out = ZBUF;
          zr = inflate(&z, Z_NO_FLUSH);
          if (zr != Z_OK && zr != Z_STREAM_END) { inflateEnd(&z); fclose(wf); remove(wtmp); goto done; }
          got = ZBUF - z.avail_out;
          if (got) {
            produced += got;
            if (produced > e.usize) { inflateEnd(&z); fclose(wf); remove(wtmp); goto done; } /* more than the index says: refuse */
            crc = crc32(crc, out, (uInt)got);
            if (fwrite(out, 1, got, wf) != got) { inflateEnd(&z); fclose(wf); remove(wtmp); goto done; }
          }
        }
        inflateEnd(&z);
      }
      fclose(wf);
      if (cancelled() || produced != e.usize || crc != e.crc) { remove(wtmp); goto done; }
      remove(dst);
      if (rename(wtmp, dst) != 0) { remove(wtmp); goto done; }
    }
    if (r != TZIP_END) goto done;
  }
  ok = true;
done:
  if (zf) fclose(zf);
  free(tail);
  free(cd);
  free(in);
  free(out);
  remove(tmp);
  return ok;
}

static int g_install_index = -1;

static void run_extras_job(void) {
  const port_entry *e = port_at(g_install_index);
  char sidecar[360], stored_etag[96] = "", fresh_etag[96] = "";
  int stall_polls = 0;
  uint64_t last_done = 0;
  if (!e) { set_extras_state(PRT_EXTRAS_ERROR); return; }
  set_extras_state(PRT_EXTRAS_CHECKING);
  for (;;) {
    ins_status is;
    installer_get(&is);
    if (is.state == INS_DONE) break;
    if (is.state == INS_ERROR || cancelled()) { set_extras_state(PRT_EXTRAS_ERROR); return; }
    /* only a real stall - the install running but making zero byte progress - counts, not elapsed
     * time: a normal multi-hundred-MB CIA over 3DS Wi-Fi routinely takes several minutes and must
     * not be mistaken for a stall (Final finding 8). INS_PROBING/INS_CONFIRM can sit indefinitely
     * waiting on the user's own confirm tap, which is never a stall either. */
    if (is.state == INS_INSTALLING) {
      if (is.done != last_done) { last_done = is.done; stall_polls = 0; }
      else if (++stall_polls > 600) { set_extras_state(PRT_EXTRAS_ERROR); return; } /* ~60s with no byte progress at all */
    } else {
      stall_polls = 0;
      last_done = 0;
    }
    svcSleepThread(100000000LL);
  }
  /* Only from here does this job do any network work of its own - port_busy() (and therefore every
   * other feature's own busy-check) must not see the wait above as "Ports is busy": installer.c's
   * own queue_advance() checks port_busy() too, and a queued job behind the one just enqueued could
   * otherwise never start while this very wait loop is waiting on the installer itself (Final
   * finding 1). See the matching start()/g_net_busy split below. */
  __atomic_store_n(&g_net_busy, true, __ATOMIC_RELEASE);
  extras_sidecar_path(e->name, sidecar, sizeof sidecar);
  slurp(sidecar, stored_etag, sizeof stored_etag);
  trim_newline(stored_etag);
  if (!fetch_etag(e->extras_path, fresh_etag, sizeof fresh_etag)) { set_extras_state(PRT_EXTRAS_ERROR); return; }
  if (port_extras_up_to_date(stored_etag, fresh_etag)) { set_extras_state(PRT_EXTRAS_DONE); return; }
  if (!extras_download_and_extract(e->extras_path)) { set_extras_state(PRT_EXTRAS_ERROR); return; }
  /* the sidecar is written only now, after extraction fully finished - Review Focus: never trust a stored
   * ETag for an extraction that didn't complete */
  {
    FILE *f = fopen(sidecar, "wb");
    if (f) { fprintf(f, "%s\n", fresh_etag); fclose(f); }
  }
  set_extras_state(PRT_EXTRAS_DONE);
}

typedef enum { PJOB_LIST, PJOB_CHECK, PJOB_EXTRAS } pjob_t;
static pjob_t g_job;

static bool other_feature_busy(void) { return installer_busy() || updater_busy() || tr_busy() || aurora_busy() || src_busy(); }

static void run(void *arg) {
  (void)arg;
  if (g_job == PJOB_LIST) set_state(PRT_LISTING);
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) { if (g_job != PJOB_EXTRAS) set_state(PRT_ERROR); else set_extras_state(PRT_EXTRAS_ERROR); goto done; }
  g_c = curl_easy_init();
  g_mh = curl_multi_init();
  g_es = malloc(ES_MAX * sizeof *g_es);
  if (!g_c || !g_mh || !g_es) { if (g_job != PJOB_EXTRAS) set_state(PRT_ERROR); else set_extras_state(PRT_EXTRAS_ERROR); goto cleanup; }
  if (g_job == PJOB_LIST) {
    __atomic_store_n(&g_net_busy, true, __ATOMIC_RELEASE);
    fetch_root_etag(g_catalog_etag, sizeof g_catalog_etag); /* best-effort: an empty etag just means the next PJOB_CHECK always re-scans */
    scan_catalog();
    if (g_st.state != PRT_ERROR) { save_cache(); set_state(PRT_READY); }
  } else if (g_job == PJOB_CHECK) {
    /* a quiet background refresh: load_cache() already put something on screen, so only switch to
     * PRT_LISTING (and touch the screen at all) if the catalog actually changed */
    char now[sizeof g_catalog_etag];
    __atomic_store_n(&g_net_busy, true, __ATOMIC_RELEASE);
    if (fetch_root_etag(now, sizeof now) && (!g_catalog_etag[0] || strcmp(now, g_catalog_etag))) {
      snprintf(g_catalog_etag, sizeof g_catalog_etag, "%s", now);
      set_state(PRT_LISTING);
      scan_catalog();
      if (g_st.state != PRT_ERROR) { save_cache(); set_state(PRT_READY); }
    } /* unreachable, or unchanged: keep showing the cached list, say nothing */
  } else {
    run_extras_job();
  }
cleanup:
  if (g_c) curl_easy_cleanup(g_c);
  if (g_mh) curl_multi_cleanup(g_mh);
  g_c = NULL;
  g_mh = NULL;
  free(g_es);
  g_es = NULL;
  curl_global_cleanup();
done:
  __atomic_store_n(&g_net_busy, false, __ATOMIC_RELEASE);
  __atomic_store_n(&g_busy, false, __ATOMIC_RELEASE);
}

static bool start(pjob_t job) {
  s32 prio = 0x30;
  /* PJOB_LIST does its own network work from the first instant (the catalog scan), so it must wait
   * its turn like every other feature. PJOB_EXTRAS starts by waiting on the installer job Ports
   * itself just enqueued and does no network work of its own until that wait ends (see g_net_busy
   * above) - gating it on other_feature_busy() here is exactly the Final finding 1 deadlock: the
   * installer may already be busy with the very job this thread exists to watch. */
  bool need_other_idle = (job == PJOB_LIST || job == PJOB_CHECK);
  if (!g_init || !g_cfg || __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE) || (need_other_idle && other_feature_busy())) return false;
  if (g_worker) { threadJoin(g_worker, UINT64_MAX); threadFree(g_worker); g_worker = NULL; }
  g_job = job;
  __atomic_store_n(&g_cancel, false, __ATOMIC_RELEASE);
  __atomic_store_n(&g_busy, true, __ATOMIC_RELEASE);
  svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
  g_worker = threadCreate(run, NULL, 96 * 1024, prio > 0x18 ? prio - 1 : prio, 0, false);
  if (!g_worker) { __atomic_store_n(&g_busy, false, __ATOMIC_RELEASE); return false; }
  return true;
}

/* What other features see: busy only while this module is actually doing its own network work
 * (a catalog scan, or the download/extract phase of an extras job) - not while merely waiting on
 * another feature's job, which g_busy alone would also report (Final finding 1). */
bool port_busy(void) { return __atomic_load_n(&g_net_busy, __ATOMIC_ACQUIRE); }

void port_list(bool force) {
  if (!g_init || !g_cfg || __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE)) return;
  if (!force && load_cache()) {
    g_st.active_index = -1;
    g_st.extras_state = PRT_EXTRAS_NONE;
    set_state(PRT_READY);
    start(PJOB_CHECK); /* best-effort background refresh; silently skipped if another feature is busy */
    return;
  }
  g_st.active_index = -1;
  g_st.extras_state = PRT_EXTRAS_NONE;
  start(PJOB_LIST);
}

void port_install(int i, bool include_extras) {
  const port_entry *e = port_at(i);
  /* re-entrancy guard: this module's own worker thread, not port_busy() - a prior install's
   * extras job may still be in its wait-on-the-installer phase (g_net_busy false there on
   * purpose, see port_busy() above), and a second port_install() call racing in then would
   * stomp g_install_index out from under it. */
  if (!e || __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE)) return;
  if (!installer_enqueue_url(e->cia_url, e->has_sha256 ? e->sha256 : NULL, NULL)) return;
  g_st.active_index = i;
  if (e->has_extras && (e->extras_mandatory || include_extras)) {
    g_install_index = i;
    start(PJOB_EXTRAS);
  } else {
    g_st.extras_state = PRT_EXTRAS_NONE;
  }
}

bool port_fetch_instructions(int i, char *out, size_t cap) {
  const port_entry *e = port_at(i);
  bool ok;
  /* same re-entrancy reasoning as port_install() above, plus other_feature_busy(): this call does
   * its own curl_global_init()/socket use synchronously on the calling thread (Final finding 7's
   * network-contention half - the UI-thread-blocking half is deferred, see the ledgered Ruling). */
  if (!e || e->instr_path[0] == '\0' || __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE) || other_feature_busy()) { out[0] = '\0'; return false; }
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) { out[0] = '\0'; return false; }
  g_c = curl_easy_init();
  g_mh = curl_multi_init();
  ok = g_c && g_mh && fetch_text(e->instr_path, out, cap);
  if (g_c) curl_easy_cleanup(g_c);
  if (g_mh) curl_multi_cleanup(g_mh);
  g_c = NULL;
  g_mh = NULL;
  curl_global_cleanup();
  return ok;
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
