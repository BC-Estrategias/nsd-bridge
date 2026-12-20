#ifndef AGENT_TEXT_UI
/* The Ports screen: a list of game ports, and a confirm screen showing the port's instrução.md
 * and (when offered) a toggle for its optional "arquivos extras". The .cia install itself is the
 * same installer.c/ui_inst.c flow every other install path in this app already uses - this screen
 * only calls port_install() and otherwise stays out of the way. The extras step has no equivalent
 * elsewhere, so this screen shows its own progress line for it. */
#include <stdio.h>
#include <string.h>

#include "ports.h"
#include "translations.h"
#include "ui_internal.h"

enum { PX_LIST, PX_CONFIRM };

static int st = PX_LIST, sel, top;
static unsigned built_rev = ~0u;
static bool chosen_extras;
static char instr_text[2048];
static bool instr_loaded;

void uiports_open(void) {
  st = PX_LIST;
  sel = top = 0;
  built_rev = ~0u;
  port_init();
  port_list(false);
}

static bool tap_in(const touchPosition *t, int x0, int y0, int x1, int y1) { return t->px >= x0 && t->px < x1 && t->py >= y0 && t->py < y1; }

/* ------------------------------------------------------------------------------------------------ input */
ui_action uiports_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave) {
  prt_status s;
  int n = port_count(), max;
  int step;
  *leave = false;
  port_get(&s);
  if ((held & KEY_L) && (down & KEY_Y)) { tr_hidden_mode_set(!tr_hidden_mode_get()); *redraw = true; return UI_NONE; }
  if (s.revision != built_rev && s.state == PRT_READY) {
    built_rev = s.revision;
    if (sel >= n) sel = n ? n - 1 : 0;
    *redraw = true;
  }
  if (st == PX_CONFIRM) {
    const port_entry *e = port_at(sel);
    if ((down & KEY_B) || ((down & KEY_TOUCH) && tap_in(touch, 0, 20, 320, 40))) { st = PX_LIST; *redraw = true; return UI_NONE; }
    if (e && e->has_extras && !e->extras_mandatory && (down & KEY_X)) { chosen_extras = !chosen_extras; *redraw = true; return UI_NONE; }
    if ((down & KEY_A) || ((down & KEY_TOUCH) && tap_in(touch, 10, 145, 155, 195))) {
      if (e) port_install(sel, chosen_extras);
      st = PX_LIST;
      *redraw = true;
    }
    return UI_NONE;
  }
  /* the list */
  if ((down & (KEY_B | KEY_START)) || ((down & KEY_TOUCH) && tap_in(touch, 0, 20, 320, 40))) { *leave = true; *redraw = true; return UI_NONE; }
  if (down & KEY_Y) { port_list(true); *redraw = true; return UI_NONE; }
  max = n > UI_LIST_ROWS ? n - UI_LIST_ROWS : 0;
  step = ui_drag_rows(down, held, touch);
  if (step) { top += step; if (top < 0) top = 0; if (top > max) top = max; if (sel < top) sel = top; if (sel >= top + UI_LIST_ROWS) sel = top + UI_LIST_ROWS - 1; *redraw = true; }
  if (down & (KEY_DDOWN | KEY_CPAD_DOWN)) { if (n) sel = (sel + 1) % n; *redraw = true; }
  else if (down & (KEY_DUP | KEY_CPAD_UP)) { if (n) sel = (sel + n - 1) % n; *redraw = true; }
  else if ((down & KEY_TOUCH) && touch->py >= UI_LIST_Y) {
    int r = ui_row_at(touch->py);
    if (r >= 0 && top + r < n) {
      *redraw = true;
      if (top + r == sel) down |= KEY_A;
      else sel = top + r;
    }
  }
  if (sel < top) top = sel;
  if (sel >= top + UI_LIST_ROWS) top = sel - UI_LIST_ROWS + 1;
  if ((down & KEY_A) && n) {
    const port_entry *e = port_at(sel);
    chosen_extras = e && e->extras_mandatory;
    instr_text[0] = '\0';
    instr_loaded = port_fetch_instructions(sel, instr_text, sizeof instr_text);
    st = PX_CONFIRM;
    *redraw = true;
  }
  return UI_NONE;
}

/* ------------------------------------------------------------------------------------------------ drawing */
static void top_header(const ui_model *m) {
  ui_scene_top(COL_TOP_BG);
  ui_rect(0, 0, 400, 24, COL_TOP_HDR);
  ui_text(8, 3, 0.6f, COL_CYAN, 0, "NSD Bridge");
  ui_text(392, 5, 0.45f, m->build_tag[0] ? COL_YELLOW : COL_DIM, UI_RIGHT, "%s  v%s%s%s", UI_T("Ports", "Ports"), m->version, m->build_tag[0] ? " " : "", m->build_tag);
}

static void button(float x, float y, uint32_t col, const char *label) {
  ui_rect(x, y, 145, 50, col);
  ui_text(x + 72, y + 14, 0.55f, COL_WHITE, UI_CENTER, "%s", label);
}

static float draw_wrapped(float x, float y, float scale, uint32_t col, int cols, int max_lines, const char *s) {
  int lines = 0;
  while (*s && lines < max_lines) {
    int n, cut;
    char line[100];
    const char *nl;
    while (*s == '\n') s++; /* a blank line between paragraphs: skip it, it costs no visible line */
    if (!*s) break;
    n = (int)strlen(s);
    nl = strchr(s, '\n');
    if (nl && (int)(nl - s) <= cols) {
      /* a literal newline inside the text (e.g. a paragraph break) is a mandatory break - it must
       * never end up copied into `line` itself, or C2D_DrawText renders it as its own internal
       * multi-line block all starting at this same y, stacking right on top of the next call */
      cut = (int)(nl - s);
    } else if (n > cols) {
      cut = cols;
      while (cut > cols / 2 && s[cut] != ' ') cut--;
      if (s[cut] != ' ') cut = cols;
    } else {
      cut = n;
    }
    if (cut > (int)sizeof line - 1) cut = (int)sizeof line - 1;
    memcpy(line, s, (size_t)cut);
    line[cut] = '\0';
    if (lines == max_lines - 1 && s[cut] != '\0') { if (cut > 3) { line[cut - 3] = '.'; line[cut - 2] = '.'; line[cut - 1] = '.'; } }
    ui_text(x, y, scale, col, 0, "%s", line);
    y += scale * 34.0f;
    s += cut;
    while (*s == ' ' || *s == '\n') s++;
    lines++;
  }
  return y;
}

static const char *extras_status_text(prt_extras_state es) {
  switch (es) {
    case PRT_EXTRAS_CHECKING: return UI_T("Checking optional extras...", "Verificando itens extras...");
    case PRT_EXTRAS_DOWNLOADING: return UI_T("Downloading optional extras...", "Baixando itens extras...");
    case PRT_EXTRAS_EXTRACTING: return UI_T("Unpacking optional extras...", "Descompactando itens extras...");
    case PRT_EXTRAS_ERROR: return UI_T("Optional extras failed - the port itself still installed.", "Itens extras falharam - o port em si foi instalado.");
    default: return "";
  }
}

void uiports_draw(const ui_model *m) {
  prt_status s;
  char val[48];
  int i, n = port_count();
  port_get(&s);
  top_header(m);
  if (st == PX_CONFIRM) {
    const port_entry *e = port_at(sel);
    if (e) {
      float y = 36;
      ui_text(12, y, 0.5f, COL_WHITE, 0, "%.40s", e->name);
      y += 20;
      ui_text(12, y, 0.4f, COL_DIM, 0, "%s  %s", e->team, e->version);
      y += 18;
      if (instr_loaded && instr_text[0]) y = draw_wrapped(12, y, 0.38f, COL_WHITE, 66, 5, instr_text);
      else ui_text(12, y, 0.38f, COL_DIM, 0, "%s", UI_T("No install notes for this port.", "Sem instruções de instalação para este port."));
      if (e->has_extras) {
        y += 8;
        if (e->extras_mandatory) ui_text(12, y, 0.38f, COL_YELLOW, 0, "%s", UI_T("Includes required extra files.", "Inclui arquivos extras obrigatórios."));
        else ui_text(12, y, 0.38f, chosen_extras ? COL_GREEN : COL_DIM, 0, "%s %.48s", chosen_extras ? "[X]" : "[ ]", e->extras_desc);
      }
    }
    ui_scene_bottom(COL_BOT_BG);
    ui_bottom_chrome(UI_T("Ports", "Ports"), UI_T("Install this port?", "Instalar este port?"),
                      (e && e->has_extras && !e->extras_mandatory) ? UI_T("A: Install  X: Extras  B: Cancel", "A: Instalar  X: Extras  B: Cancelar") : UI_T("A: Install   B: Cancel", "A: Instalar   B: Cancelar"));
    button(10, 145, UI_RGB(0x4c, 0xaf, 0x50), UI_T("A: Install", "A: Instalar"));
    button(165, 145, UI_RGB(0x42, 0x7a, 0xb8), UI_T("B: Cancel", "B: Cancelar"));
    return;
  }
  /* ---- the list ---- */
  if (s.extras_state != PRT_EXTRAS_NONE && s.extras_state != PRT_EXTRAS_DONE) {
    const port_entry *active = port_at(s.active_index);
    if (s.extras_state == PRT_EXTRAS_DOWNLOADING && (s.extras_done || s.extras_total)) {
      /* a slow home network can make this phase take a long time (see the ETag check above the
       * download starting it only once) - a bare "Downloading..." with no number left the user
       * unable to tell a stalled transfer from a slow one. */
      char buf[80];
      double done_mb = (double)s.extras_done / (1024.0 * 1024.0);
      if (s.extras_total > 0) {
        unsigned pct = (unsigned)((double)s.extras_done * 100.0 / (double)s.extras_total);
        double total_mb = (double)s.extras_total / (1024.0 * 1024.0);
        if (pct > 100) pct = 100;
        snprintf(buf, sizeof buf, "%s %u%% (%.0f/%.0f MB)", extras_status_text(s.extras_state), pct, done_mb, total_mb);
      } else {
        snprintf(buf, sizeof buf, "%s (%.0f MB)", extras_status_text(s.extras_state), done_mb);
      }
      ui_text(12, 40, 0.45f, COL_YELLOW, 0, "%s", buf);
    } else {
      ui_text(12, 40, 0.45f, s.extras_state == PRT_EXTRAS_ERROR ? COL_RED : COL_YELLOW, 0, "%s", extras_status_text(s.extras_state));
    }
    if (active) ui_text(12, 60, 0.4f, COL_DIM, 0, "%.40s", active->name);
  } else if (n == 0) {
    ui_text(200, 110, 0.5f, COL_DIM, UI_CENTER, "%s", s.state == PRT_LISTING ? UI_T("Reading the catalog...", "Lendo o catálogo...") : UI_T("No ports here (Y: refresh).", "Nenhum port aqui (Y: atualizar)."));
  } else {
    const port_entry *e = port_at(sel);
    if (e) {
      ui_text(12, 40, 0.5f, COL_WHITE, 0, "%.38s", e->name);
      ui_text(12, 62, 0.42f, COL_DIM, 0, "%s  %s", e->team, e->version);
    }
  }
  ui_scene_bottom(COL_BOT_BG);
  ui_bottom_chrome(UI_T("Ports", "Ports"), UI_T("< Back  (B)", "< Voltar  (B)"), UI_T("A: Open   Y: Refresh", "A: Abrir   Y: Atualizar"));
  for (i = top; i < n && i < top + UI_LIST_ROWS; i++) {
    const port_entry *e = port_at(i);
    if (!e) continue;
    snprintf(val, sizeof val, "%s", e->version);
    ui_list_row(i, sel, top, e->name, val, COL_INK);
  }
}
#endif /* !AGENT_TEXT_UI */
