#ifndef AGENT_TEXT_UI
#include "aurora.h"
#include "qr.h"
#include "ui_internal.h"

#include <3ds.h>
#include <citro2d.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "alog.h"


static C3D_RenderTarget *g_top, *g_bot;
static C2D_TextBuf g_tb;
static bool g_ready, g_pt;

enum { SCR_MAIN, SCR_LOG, SCR_INST, SCR_SD, SCR_RECV, SCR_QR, SCR_TITLES, SCR_TRANSL, SCR_SETTINGS, SCR_SOURCES, SCR_AURORA, SCR_PORTS, SCR_COUNT };
static int g_screen = SCR_MAIN, g_log_off = 0;
static int g_sel[SCR_COUNT] = {1, 0, 0, 0, 0, 0, 0, 0}; /* the main menu starts on the row after Updates: a stray A never starts an install */
static char g_arg_str[520];
const char *ui_arg_str(void) { return g_arg_str; }
void ui_show_installer_menu(void) { g_screen = SCR_INST; }
void ui_set_arg_str(const char *s) { snprintf(g_arg_str, sizeof g_arg_str, "%s", s); }
static int cur_screen(void) { return (unsigned)g_screen < SCR_COUNT ? g_screen : SCR_MAIN; }

void ui_init(void) {
  u8 lang = 0;
  if (R_SUCCEEDED(cfguInit())) {
    if (R_SUCCEEDED(CFGU_GetSystemLanguage(&lang))) g_pt = (lang == CFG_LANGUAGE_PT);
    cfguExit();
  }
  C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
  C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
  C2D_Prepare();
  g_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
  g_bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
  g_tb = C2D_TextBufNew(8192);
  g_ready = true;
}

void ui_exit(void) {
  if (!g_ready) return;
  uit_shutdown();
  C2D_TextBufDelete(g_tb);
  C2D_Fini();
  C3D_Fini();
  g_ready = false;
}

bool ui_pt(void) { return g_pt; }

void ui_begin(void) {
  C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
  C2D_TextBufClear(g_tb);
}
void ui_end(void) { C3D_FrameEnd(0); }
void ui_scene_top(uint32_t bg) {
  C2D_TargetClear(g_top, bg);
  C2D_SceneBegin(g_top);
}
void ui_scene_bottom(uint32_t bg) {
  C2D_TargetClear(g_bot, bg);
  C2D_SceneBegin(g_bot);
}
void ui_battery(float x, float y, int percent, bool charging, bool adapter) {
  /* green while charging; when the charger is in but it is not charging (full), say so instead of showing nothing */
  const char *state = charging ? UI_T("charging", "carregando") : adapter ? UI_T("plugged in", "na tomada") : "";
  uint32_t col = charging || adapter ? UI_RGB(0x6b, 0xd0, 0x6b) : percent < 15 ? UI_RGB(0xf0, 0x5a, 0x50) : percent < 30 ? UI_RGB(0xf0, 0xc8, 0x3c) : UI_RGB(0xb8, 0xc0, 0xcc);
  if (percent < 0) return;
  ui_text(x, y, 0.45f, col, UI_RIGHT, "%s %d%%%s%s", UI_T("Battery", "Bateria"), percent, state[0] ? "  " : "", state);
}

void ui_rect(float x, float y, float w, float h, uint32_t color) { C2D_DrawRectSolid(x, y, 0.5f, w, h, color); }

void ui_text(float x, float y, float scale, uint32_t color, int flags, const char *fmt, ...) {
  char buf[200];
  C2D_Text t;
  va_list ap;
  u32 f = C2D_WithColor;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  C2D_TextParse(&t, g_tb, buf);
  C2D_TextOptimize(&t);
  if (flags == UI_RIGHT) f |= C2D_AlignRight;
  else if (flags == UI_CENTER) f |= C2D_AlignCenter;
  C2D_DrawText(&t, f, x, y, 0.5f, scale, scale, color);
}

void ui_bottom_chrome(const char *info, const char *title, const char *hint) {
  ui_rect(0, 0, 320, 20, COL_BAR);
  ui_text(6, 2, 0.45f, COL_WHITE, 0, "%s", info);
  ui_rect(0, 20, 320, 20, COL_TITLE);
  ui_text(6, 22, 0.45f, COL_INK, 0, "%s", title);
  ui_rect(0, 220, 320, 20, COL_BAR);
  ui_text(6, 222, 0.45f, COL_WHITE, 0, "%s", hint);
}

int ui_row_at(int y) {
  int r;
  if (y < UI_LIST_Y) return -1;
  r = (y - UI_LIST_Y) / UI_ROW_H;
  return r < UI_LIST_ROWS ? r : -1;
}

int ui_drag_rows(u32 down, u32 held, const touchPosition *touch) {
  static int last_y = -1, acc = 0;
  if (down & KEY_TOUCH) { last_y = touch->py; acc = 0; return 0; }
  if (!(held & KEY_TOUCH)) { last_y = -1; return 0; }
  if (last_y < 0) return 0;
  acc += last_y - touch->py; /* finger up -> content goes towards the end */
  last_y = touch->py;
  if (acc >= UI_ROW_H) { acc -= UI_ROW_H; return 1; }
  if (acc <= -UI_ROW_H) { acc += UI_ROW_H; return -1; }
  return 0;
}

/* ---- the screens: main menu -> Settings (folders, mode, web page, sources, log) ---- */
/* the main menu: START leaves the app, so there is no "Exit" row; the rarely used rows live under Settings */
enum { IT_UPDATE, IT_SETTINGS, IT_TITLES, IT_TRANSL, IT_MODS, IT_PORTS, IT_INSTALLER, IT_COUNT };
enum { SS_FOLDERS, SS_MODE, SS_WEB, SS_SOURCES, SS_LOG, SS_COUNT };
enum { SI_SD, SI_URL, SI_RECV, SI_QR, SI_PENDING, SI_SOURCE, SI_AURORA, SI_SEEDS, SI_COUNT };

static const char *item_name(int i) {
  switch (i) {
    case IT_UPDATE: return UI_T("Updates", "Atualizações");
    case IT_SETTINGS: return UI_T("Settings", "Configurações");
    case IT_TITLES: return UI_T("Titles", "Títulos");
    case IT_TRANSL: return UI_T("Translations", "Traduções");
    case IT_MODS: return "Mods";
    case IT_PORTS: return "Ports";
    default: return UI_T("Installer", "Instalador");
  }
}

static const char *settings_name(int i) {
  switch (i) {
    case SS_FOLDERS: return UI_T("Open folders", "Pastas liberadas");
    case SS_MODE: return UI_T("Mode", "Modo");
    case SS_WEB: return UI_T("Web page", "Página web");
    case SS_SOURCES: return UI_T("Download sources", "Fontes de download");
    default: return UI_T("Activity log", "Log de atividade");
  }
}

static int log_count(void) {
  int n = 0;
  while (alog_get(n)) n++;
  return n;
}

/* rows on the current screen */
static int rows_here(const ui_model *m) {
  switch (g_screen) {
    case SCR_MAIN: return IT_COUNT;
    case SCR_SETTINGS: return SS_COUNT;
    case SCR_INST: return m->seeds_dir ? SI_COUNT : SI_COUNT - 1;
    default: return 0;
  }
}

static void go(int screen) { g_screen = screen; }

/* Runs the highlighted row of the current screen. */
static ui_action activate(void) {
  int sel = g_sel[cur_screen()];
  if (g_screen == SCR_MAIN) {
    switch (sel) {
      case IT_UPDATE: return UI_UPDATE;
      case IT_SETTINGS: g_sel[SCR_SETTINGS] = 0; go(SCR_SETTINGS); return UI_NONE;
      case IT_INSTALLER: go(SCR_INST); return UI_NONE;
      case IT_TITLES: uit_open(); go(SCR_TITLES); return UI_NONE;
      case IT_TRANSL: uitr_open(0); go(SCR_TRANSL); return UI_NONE;
      case IT_MODS: uitr_open(1); go(SCR_TRANSL); return UI_NONE;
      case IT_PORTS: uiports_open(); go(SCR_PORTS); return UI_NONE;
      default: break;
    }
    return UI_NONE;
  }
  if (g_screen == SCR_SETTINGS) {
    switch (sel) {
      case SS_FOLDERS: return UI_FOLDERS;
      case SS_MODE: return UI_MODE;
      case SS_WEB: return UI_WEB;
      case SS_SOURCES: uisrc_open_manage(); go(SCR_SOURCES); return UI_SRC_RECV_ON;
      default: g_log_off = 0; go(SCR_LOG); return UI_NONE;
    }
  }
  if (g_screen == SCR_INST) {
    switch (sel) {
      case SI_SD: uii_sd_open(); go(SCR_SD); return UI_NONE;
      case SI_URL: return UI_INST_TYPE_URL;
      case SI_RECV: go(SCR_RECV); return UI_INST_RECV_ON;
      case SI_QR: go(SCR_QR); return UI_INST_QR_ON;
      case SI_PENDING: return UI_INST_CLEAN;
      case SI_SOURCE: uisrc_open_browse(); go(SCR_SOURCES); return UI_SRC_RECV_ON;
      case SI_AURORA: uiaur_open(); go(SCR_AURORA); return UI_NONE;
      default: return UI_INST_SEEDS;
    }
  }
  return UI_NONE;
}

ui_action ui_handle(u32 down, u32 held, const touchPosition *touch, const ui_model *m, bool *redraw) {
  if (uii_flow_active(m)) return uii_flow_handle(down, touch, m, redraw);
  /* the status chip (draw_install_chip()), top-right of every screen's info bar: reopens the full
   * install screen while a confirmed job downloads/installs in the background. Checked ahead of every
   * screen's own touch handling, same as it is drawn on top of every screen. */
  if (m->ins.state == INS_INSTALLING && (down & KEY_TOUCH) && touch->py < 20 && touch->px >= 160) {
    uii_flow_show();
    *redraw = true;
    return UI_NONE;
  }
  if (g_screen == SCR_AURORA) {
    bool leave = false;
    ui_action a = uiaur_handle(down, held, touch, redraw, &leave);
    if (leave) { go(SCR_INST); *redraw = true; }
    return a;
  }
  if (g_screen == SCR_TRANSL) {
    bool leave = false;
    ui_action a = uitr_handle(down, held, touch, redraw, &leave);
    if (leave) { go(SCR_MAIN); *redraw = true; }
    return a;
  }
  if (g_screen == SCR_PORTS) {
    bool leave = false;
    ui_action a = uiports_handle(down, held, touch, redraw, &leave);
    if (leave) { go(SCR_MAIN); *redraw = true; }
    return a;
  }
  if (g_screen == SCR_SOURCES) {
    bool leave = false;
    bool browsing = uisrc_is_browsing();
    ui_action a = uisrc_handle(down, held, touch, redraw, &leave);
    if (leave) { go(browsing ? SCR_INST : SCR_SETTINGS); *redraw = true; return UI_SRC_RECV_OFF; }
    return a;
  }
  if (g_screen == SCR_TITLES) {
    bool leave = false;
    uit_handle(down, held, touch, redraw, &leave);
    if (leave) { go(SCR_MAIN); *redraw = true; }
    return UI_NONE;
  }
  if (g_screen == SCR_SD) {
    bool leave = false;
    ui_action a = uii_sd_handle(down, held, touch, redraw, &leave);
    if (leave) { go(SCR_INST); *redraw = true; }
    return a;
  }
  if (g_screen == SCR_RECV || g_screen == SCR_QR) {
    if (g_screen == SCR_QR && (down & KEY_X)) { *redraw = true; return UI_INST_QR_SWITCH; }
    if ((down & (KEY_B | KEY_START)) || ((down & KEY_TOUCH) && touch->py >= 20 && touch->py < 40)) {
      ui_action off = g_screen == SCR_RECV ? UI_INST_RECV_OFF : UI_INST_QR_OFF;
      go(SCR_INST);
      *redraw = true;
      return off;
    }
    return UI_NONE;
  }
  if (g_screen == SCR_LOG) {
    int n = log_count(), step = ui_drag_rows(down, held, touch);
    int max = n > UI_LIST_ROWS * 2 ? n - UI_LIST_ROWS * 2 : 0;
    if (down & (KEY_DDOWN | KEY_CPAD_DOWN)) step = 1;
    if (down & (KEY_DUP | KEY_CPAD_UP)) step = -1;
    if (down & KEY_R) step = 6;
    if (down & KEY_L) step = -6;
    if (step) {
      g_log_off += step;
      if (g_log_off < 0) g_log_off = 0;
      if (g_log_off > max) g_log_off = max;
      *redraw = true;
    }
  } else {
    int n = rows_here(m), sel = g_sel[cur_screen()];
    if (g_screen == SCR_MAIN) {
      /* the old physical shortcuts, main menu only */
      if (down & KEY_START) return UI_EXIT;
      if (down & KEY_X) return UI_MODE;
      if (down & KEY_R) return UI_WEB;
    }
    if (n > 0 && sel >= n) { g_sel[cur_screen()] = sel = n - 1; *redraw = true; }
    if (down & (KEY_DDOWN | KEY_CPAD_DOWN)) { if (n) g_sel[cur_screen()] = (sel + 1) % n; *redraw = true; }
    else if (down & (KEY_DUP | KEY_CPAD_UP)) { if (n) g_sel[cur_screen()] = (sel + n - 1) % n; *redraw = true; }
    else if ((down & KEY_A) && n > 0) { *redraw = true; return activate(); }
    else if ((down & KEY_TOUCH) && touch->py >= UI_LIST_Y) {
      int r = ui_row_at(touch->py), top = g_screen == SCR_MAIN && sel >= UI_LIST_ROWS ? sel - UI_LIST_ROWS + 1 : 0;
      r = r < 0 ? -1 : r + top;
      if (r >= 0 && r < n) {
        /* the first tap selects, a tap on the selected row runs it (a stray touch never exits or changes the mode) */
        *redraw = true;
        if (r == sel) return activate();
        g_sel[cur_screen()] = r;
      }
    }
  }
  /* B (and START on the sub-screens) goes back one level; a tap on the title bar does too */
  if ((down & KEY_B) || (g_screen != SCR_MAIN && (down & KEY_START)) ||
      ((down & KEY_TOUCH) && touch->py >= 20 && touch->py < 40 && g_screen != SCR_MAIN)) {
    if (g_screen == SCR_LOG) go(SCR_SETTINGS);
    else if (g_screen != SCR_MAIN) go(SCR_MAIN); /* (SCR_INST -> main; SD/RECV/QR have their own handling above) */
    else return UI_NONE;
    *redraw = true;
  }
  return UI_NONE;
}

static void draw_top(const ui_model *m) {
  static const char *const net_en[] = {"STARTING NETWORK", "WAITING FOR Wi-Fi", "NETWORK ERROR", "ONLINE"};
  static const char *const net_pt[] = {"INICIANDO REDE", "AGUARDANDO Wi-Fi", "ERRO DE REDE", "ONLINE"};
  const uint32_t net_col[] = {COL_YELLOW, COL_YELLOW, COL_RED, COL_GREEN};
  ui_scene_top(COL_TOP_BG);
  ui_rect(0, 0, 400, 24, COL_TOP_HDR);
  ui_text(8, 3, 0.6f, COL_CYAN, 0, "NSD Bridge");
  ui_text(392, 5, 0.45f, m->build_tag[0] ? COL_YELLOW : COL_DIM, UI_RIGHT, "v%s%s%s  -  BC Labs", m->version, m->build_tag[0] ? " " : "", m->build_tag);
  ui_battery(392, 28, m->battery, m->charging, m->adapter);

  ui_text(12, 32, 0.7f, net_col[m->net], 0, "%s", ui_pt() ? net_pt[m->net] : net_en[m->net]);
  if (m->net == 3) {
    ui_text(12, 56, 0.45f, COL_WHITE, 0, "IP  %s:%u", m->ip, m->port);
    if (m->web_up) ui_text(12, 72, 0.45f, COL_GREEN, 0, "http://%s:%u", m->ip, m->web_port);
    else ui_text(12, 72, 0.45f, COL_DIM, 0, "%s", m->web_on ? UI_T("web page starting...", "página web iniciando...") : UI_T("web page off", "página web desligada"));
  } else if (m->err && m->err[0]) {
    ui_text(12, 56, 0.45f, COL_RED, 0, "%.60s", m->err);
  }
  ui_text(12, 92, 0.45f, m->read_only ? COL_GREEN : COL_YELLOW, 0, "%s: %s", UI_T("Mode", "Modo"),
          m->read_only ? UI_T("READ-ONLY", "SOMENTE LEITURA") : UI_T("DEVELOPMENT (writes on)", "DESENVOLVIMENTO (escrita ligada)"));
  if (m->whole_sd) ui_text(12, 108, 0.45f, COL_RED, 0, "%s", UI_T("WHOLE SD CARD OPEN", "CARTÃO SD INTEIRO ABERTO"));
  else ui_text(12, 108, 0.45f, COL_DIM, 0, "%s: %d (%d %s)", UI_T("Open folders", "Pastas"), m->open_folders, m->writable_folders, UI_T("writable", "com escrita"));
  if (m->bridge_peer && m->bridge_peer[0]) ui_text(12, 124, 0.45f, COL_GREEN, 0, "Bridge: %s", m->bridge_peer);
  if (m->web_peer && m->web_peer[0]) ui_text(12, 140, 0.45f, COL_GREEN, 0, "%s: %s", UI_T("Browser", "Navegador"), m->web_peer);

  if (m->upd == UPD_AVAILABLE) {
    ui_text(200, 160, 0.55f, COL_YELLOW, UI_CENTER, "%s %s", UI_T("Update available:", "Atualização disponível:"), m->upd_version);
    ui_text(200, 180, 0.4f, COL_DIM, UI_CENTER, "%s", UI_T("Open \"Updates\" in the menu to install it.", "Abra \"Atualizações\" no menu para instalar."));
  } else if (m->upd == UPD_DOWNLOADING || m->upd == UPD_INSTALLING || m->upd == UPD_VERIFYING) {
    ui_text(200, 160, 0.5f, COL_CYAN, UI_CENTER, "%s %s", m->upd == UPD_INSTALLING ? UI_T("Installing", "Instalando") : UI_T("Downloading", "Baixando"), m->upd_version);
    ui_rect(60, 184, 280, 12, COL_BAR);
    ui_rect(60, 184, 280.0f * (float)m->upd_progress / 100.0f, 12, COL_GREEN);
    ui_text(200, 200, 0.4f, COL_DIM, UI_CENTER, "%s", UI_T("Do not turn the console off.", "Não desligue o console."));
  } else if (m->upd == UPD_DONE) {
    ui_text(200, 164, 0.55f, COL_GREEN, UI_CENTER, "%s %s", UI_T("Updated to", "Atualizado para"), m->upd_version);
    ui_text(200, 184, 0.45f, COL_WHITE, UI_CENTER, "%s", UI_T("Press START to close, then open the app again.", "Aperte START para fechar e abra o app de novo."));
  } else if (m->upd == UPD_ERROR) {
    ui_text(200, 168, 0.45f, COL_RED, UI_CENTER, "%s: %.40s", UI_T("Update failed", "Falha na atualização"), m->upd_message);
  }
  ui_rect(0, 220, 400, 20, COL_BAR);
  {
    /* the last log line is on the right and must stop where the counters end (a long one used to be drawn over them) */
    char stats[80];
    int room;
    snprintf(stats, sizeof stats, "%s: %lu    %s: %lu", UI_T("Requests", "Requisições"), m->requests, UI_T("Uptime", "Ativo (min)"), m->uptime_s / 60);
    ui_text(8, 223, 0.4f, COL_WHITE, 0, "%s", stats);
    room = (int)((384.0f - 16.0f - (float)strlen(stats) * 5.6f) / 5.6f);
    if (room > 60) room = 60;
    if (room < 8) room = 8;
    ui_text(392, 223, 0.4f, COL_WHITE, UI_RIGHT, "%.*s", room, alog_get(0) ? alog_get(0) : "");
  }
}

/* One list row: highlight, name on the left, value on the right. */
void ui_list_row(int i, int sel, int top, const char *name, const char *val, uint32_t ink) {
  float y = (float)(UI_LIST_Y + (i - top) * UI_ROW_H);
  if (i == sel) ui_rect(0, y, 320, UI_ROW_H, COL_SEL);
  ui_text(10, y + 3, 0.5f, ink, 0, "%.30s", name);
  if (val && val[0]) ui_text(310, y + 4, 0.45f, ink, UI_RIGHT, "%s", val);
}

static void draw_main(const ui_model *m) {
  int i, main_top;
  char info[80], val[48];
  snprintf(info, sizeof info, "SD: %s %s   %s%s%s", m->sd_free[0] ? m->sd_free : "-", m->sd_free[0] ? UI_T("free", "livres") : "",
           m->net == 3 ? m->ip : "", m->net == 3 ? ":" : "", m->net == 3 ? "6464" : "");
  ui_scene_bottom(COL_BOT_BG);
  ui_bottom_chrome(info, UI_T("Main menu", "Menu principal"), UI_T("A: Select   X: Mode   START: Exit", "A: Selecionar  X: Modo  START: Sair"));
  main_top = g_sel[SCR_MAIN] >= UI_LIST_ROWS ? g_sel[SCR_MAIN] - UI_LIST_ROWS + 1 : 0;
  for (i = main_top; i < IT_COUNT && i < main_top + UI_LIST_ROWS; i++) {
    uint32_t ink = COL_INK;
    val[0] = '\0';
    switch (i) {
      case IT_UPDATE:
        switch (m->upd) {
          case UPD_CHECKING: snprintf(val, sizeof val, "%s", UI_T("checking...", "verificando...")); break;
          case UPD_CURRENT: snprintf(val, sizeof val, "%s", UI_T("up to date", "em dia")); break;
          case UPD_AVAILABLE: snprintf(val, sizeof val, "%s %s", m->upd_version, UI_T("- tap to install", "- instalar")); ink = UI_RGB(0x1b, 0x7a, 0x2b); break;
          case UPD_DOWNLOADING: snprintf(val, sizeof val, "%s %u%%", UI_T("downloading", "baixando"), m->upd_progress); break;
          case UPD_VERIFYING: snprintf(val, sizeof val, "%s", UI_T("verifying...", "conferindo...")); break;
          case UPD_INSTALLING: snprintf(val, sizeof val, "%s %u%%", UI_T("installing", "instalando"), m->upd_progress); break;
          case UPD_DONE: snprintf(val, sizeof val, "%s", UI_T("done - restart", "pronto - reabra")); ink = UI_RGB(0x1b, 0x7a, 0x2b); break;
          case UPD_ERROR: snprintf(val, sizeof val, "%s", UI_T("failed - tap to retry", "falhou - tentar de novo")); ink = COL_INK_RED; break;
          default: snprintf(val, sizeof val, "%s", UI_T("tap to check", "verificar")); break;
        }
        break;
      default: break;
    }
    ui_list_row(i, g_sel[SCR_MAIN], main_top, item_name(i), val, ink);
  }
}

static void draw_settings(const ui_model *m) {
  int i;
  char val[48];
  ui_scene_bottom(COL_BOT_BG);
  ui_bottom_chrome(UI_T("Settings", "Configurações"), UI_T("< Main menu  (B: back)", "< Menu principal  (B: voltar)"), UI_T("A: Select   B: Back", "A: Selecionar   B: Voltar"));
  for (i = 0; i < SS_COUNT; i++) {
    uint32_t ink = COL_INK;
    val[0] = '\0';
    switch (i) {
      case SS_FOLDERS: if (m->whole_sd) { snprintf(val, sizeof val, "%s", UI_T("WHOLE SD", "SD INTEIRO")); ink = COL_INK_RED; } else snprintf(val, sizeof val, "%d", m->open_folders); break;
      case SS_MODE: snprintf(val, sizeof val, "%s", m->read_only ? UI_T("Read-only", "Leitura") : UI_T("Development", "Desenvolvimento")); break;
      case SS_WEB: snprintf(val, sizeof val, "%s", m->web_on ? UI_T("on", "ligada") : UI_T("off", "desligada")); break;
      default: break;
    }
    ui_list_row(i, g_sel[SCR_SETTINGS], 0, settings_name(i), val, ink);
  }
}

static void draw_installer(const ui_model *m) {
  char val[24];
  ui_scene_bottom(COL_BOT_BG);
  ui_bottom_chrome(UI_T("Install CIA files", "Instalar arquivos CIA"), UI_T("< Installer  (B: back)", "< Instalador  (B: voltar)"), UI_T("A: Select   B: Back", "A: Selecionar   B: Voltar"));
  val[0] = '\0';
  ui_list_row(SI_SD, g_sel[SCR_INST], 0, UI_T("Install from the SD card", "Instalar do cartão SD"), val, COL_INK);
  ui_list_row(SI_URL, g_sel[SCR_INST], 0, UI_T("Type a URL", "Digitar URL"), val, COL_INK);
  ui_list_row(SI_RECV, g_sel[SCR_INST], 0, UI_T("Receive from the browser", "Receber do navegador"), val, COL_INK);
  ui_list_row(SI_QR, g_sel[SCR_INST], 0, UI_T("Scan a QR code", "Escanear QR Code"), val, COL_INK);
  ui_list_row(SI_PENDING, g_sel[SCR_INST], 0, UI_T("Clear partial downloads", "Limpar downloads parciais"), m->pending_msg, COL_INK);
  ui_list_row(SI_SOURCE, g_sel[SCR_INST], 0, UI_T("Download from a source", "Baixar de uma fonte"), val, COL_INK);
  {
    aur_status ast;
    aurora_get(&ast);
    snprintf(val, sizeof val, "%s", !ast.installed_tag[0] ? UI_T("Not installed", "Não instalado") : ast.is_update ? UI_T("Update available", "Atualizar") : UI_T("Installed", "Instalado"));
    ui_list_row(SI_AURORA, g_sel[SCR_INST], 0, "AuroraOS", val, COL_INK);
  }
  if (m->seeds_dir) ui_list_row(SI_SEEDS, g_sel[SCR_INST], 0, UI_T("Register seeds (/fbi/seed)", "Registrar seeds (/fbi/seed)"), m->seed_msg, COL_INK);
  ui_text(160, 206, 0.36f, COL_DIM, UI_CENTER, "%s", UI_T("Seeds: the key some newer games need to open.", "Seeds: a chave que alguns jogos mais novos exigem para abrir."));
}

/* The scanner: the camera preview fills the top screen; the bottom screen explains. */
static void draw_qr(const ui_model *m) {
  ui_scene_top(COL_TOP_BG);
  qr_draw_preview(0, 0);
  if (!m->qr_on) {
    ui_text(200, 100, 0.55f, COL_RED, UI_CENTER, "%s", UI_T("Camera not available", "Câmera indisponível"));
    if (m->qr_err[0]) ui_text(200, 124, 0.4f, COL_DIM, UI_CENTER, "%.60s", m->qr_err);
  }
  ui_rect(0, 212, 400, 28, COL_TOP_HDR);
  ui_text(200, 218, 0.45f, m->qr_bad ? COL_YELLOW : COL_WHITE, UI_CENTER, "%s", m->qr_bad ? UI_T("That code is not an http(s) address. Try another.", "Esse código não é um endereço http(s). Tente outro.") : UI_T("Point the camera at a QR code with a CIA address", "Aponte a câmera para um QR code com o endereço de um CIA"));
  ui_scene_bottom(COL_BOT_BG);
  ui_bottom_chrome(UI_T("Scan a QR code", "Escanear QR Code"), UI_T("< Scanning  (B: back)", "< Escaneando  (B: voltar)"), UI_T("X: Switch camera   B: Back", "X: Trocar câmera   B: Voltar"));
  ui_text(160, 70, 0.5f, COL_INK, UI_CENTER, "%s", m->qr_inner ? UI_T("Camera: inner", "Câmera: interna") : UI_T("Camera: outer", "Câmera: externa"));
  ui_text(160, 100, 0.42f, COL_INK, UI_CENTER, "%s", UI_T("Show the QR code on a screen or on paper.", "Mostre o QR code numa tela ou no papel."));
  ui_text(160, 120, 0.42f, COL_INK, UI_CENTER, "%s", UI_T("It must hold an http:// or https:// address.", "Ele precisa conter um endereço http:// ou https://."));
  ui_text(160, 160, 0.4f, COL_DIM, UI_CENTER, "%s", UI_T("Nothing is installed before you confirm.", "Nada é instalado antes de você confirmar."));
}

static void draw_log(void) {
  int i, n = log_count();
  ui_scene_bottom(COL_BOT_BG);
  ui_bottom_chrome(UI_T("Activity log", "Log de atividade"), UI_T("< Back (B)", "< Voltar (B)"), UI_T("D-pad / drag: scroll", "D-pad / arrastar: rolar"));
  for (i = 0; i < UI_LIST_ROWS * 2 && g_log_off + i < n; i++)
    ui_text(4, (float)(UI_LIST_Y + i * 12), 0.36f, COL_INK, 0, "%.68s", alog_get(g_log_off + i));
}

/* A persistent note on every other screen once a confirmed job is downloading/installing in the
 * background (the one state uii_flow_active() no longer takes over the whole UI for -- see
 * ui_internal.h). Drawn last, on top of whatever the screen just drew, in the empty top-right corner
 * of the info bar every ui_bottom_chrome() call already leaves blank; tapping it is handled above in
 * ui_handle(). Relies on the bottom screen still being the active render target when the screen's own
 * draw function returns, true of every one of them (top is always drawn first, if at all). */
static void draw_install_chip(const ui_model *m) {
  char buf[56];
  int queued = installer_queue_count();
  if (m->ins.state != INS_INSTALLING) return;
  if (m->ins.total) {
    unsigned pct = (unsigned)((double)m->ins.done * 100.0 / (double)m->ins.total);
    if (pct > 100) pct = 100;
    snprintf(buf, sizeof buf, queued ? "%s %u%%  +%d" : "%s %u%%", UI_T("Installing", "Instalando"), pct, queued);
  } else {
    snprintf(buf, sizeof buf, queued ? "%s  +%d" : "%s", UI_T("Installing", "Instalando"), queued);
  }
  ui_text(314, 2, 0.45f, UI_RGB(0x6b, 0xd0, 0x9c), UI_RIGHT, "%s", buf);
}

void ui_draw(const ui_model *m) {
  ui_begin();
  if (uii_flow_active(m)) {
    uii_flow_draw(m);
    ui_end();
    return;
  }
  if (g_screen == SCR_AURORA) {
    uiaur_draw(m);
    draw_install_chip(m);
    ui_end();
    return;
  }
  if (g_screen == SCR_TRANSL) {
    uitr_draw(m);
    draw_install_chip(m);
    ui_end();
    return;
  }
  if (g_screen == SCR_PORTS) {
    uiports_draw(m);
    draw_install_chip(m);
    ui_end();
    return;
  }
  if (g_screen == SCR_SOURCES) {
    uisrc_draw(m);
    draw_install_chip(m);
    ui_end();
    return;
  }
  if (g_screen == SCR_TITLES) {
    uit_draw(m);
    draw_install_chip(m);
    ui_end();
    return;
  }
  if (g_screen == SCR_QR) {
    draw_qr(m);
    draw_install_chip(m);
    ui_end();
    return;
  }
  draw_top(m);
  switch (g_screen) {
    case SCR_INST: draw_installer(m); break;
    case SCR_SETTINGS: draw_settings(m); break;
    case SCR_SD: uii_sd_draw(); break;
    case SCR_RECV: uii_recv_draw(m); break;
    case SCR_LOG: draw_log(); break;
    default: draw_main(m); break;
  }
  draw_install_chip(m);
  ui_end();
}
#endif /* !AGENT_TEXT_UI */
