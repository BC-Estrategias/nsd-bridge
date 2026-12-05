#ifndef AGENT_TEXT_UI
/* The AuroraOS screen: one status panel (not a catalog -- there is exactly one project), A to
 * install/update, B to cancel/leave. The work is in aurora.c; this only draws and reads buttons. */
#include <stdio.h>

#include "aurora.h"
#include "ui_internal.h"

static bool g_checked;
static unsigned built_rev = ~0u;

void uiaur_open(void) {
  built_rev = ~0u;
  if (!g_checked) { aurora_check(); g_checked = true; }
}

static bool tap_in(const touchPosition *t, int x0, int y0, int x1, int y1) { return t->px >= x0 && t->px < x1 && t->py >= y0 && t->py < y1; }

static bool busy_state(aur_state st) { return st == AUR_CHECKING || st == AUR_DOWNLOADING || st == AUR_VERIFYING || st == AUR_INSTALLING; }

/* ------------------------------------------------------------------------------------------------ input */
ui_action uiaur_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave) {
  aur_status s;
  (void)held;
  *leave = false;
  aurora_get(&s);
  if (s.revision != built_rev) { built_rev = s.revision; *redraw = true; }
  if (s.state == AUR_READY) {
    if (down & KEY_A) { aurora_install(); *redraw = true; }
    else if ((down & KEY_B) || ((down & KEY_TOUCH) && tap_in(touch, 165, 145, 310, 195))) { *leave = true; *redraw = true; }
    else if ((down & KEY_TOUCH) && tap_in(touch, 10, 145, 155, 195)) { aurora_install(); *redraw = true; }
    return UI_NONE;
  }
  if (s.state == AUR_IDLE) {
    /* nothing checked yet, or the last check failed/was refused/was cancelled: never a dead end --
     * B always leaves, Y (or the left button) always retries, mirroring Translations' Y:Refresh. */
    if ((down & KEY_B) || ((down & KEY_TOUCH) && tap_in(touch, 165, 145, 310, 195))) { *leave = true; *redraw = true; }
    else if ((down & KEY_Y) || ((down & KEY_TOUCH) && tap_in(touch, 10, 145, 155, 195))) { aurora_check(); *redraw = true; }
    return UI_NONE;
  }
  if (s.state == AUR_DONE || s.state == AUR_ERROR) {
    if ((down & (KEY_A | KEY_B)) || ((down & KEY_TOUCH) && tap_in(touch, 0, 160, 320, 240))) { aurora_dismiss(); *redraw = true; }
    return UI_NONE;
  }
  /* busy: AUR_CHECKING, AUR_DOWNLOADING, AUR_VERIFYING, AUR_INSTALLING */
  if (busy_state(s.state) && ((down & KEY_B) || ((down & KEY_TOUCH) && tap_in(touch, 88, 160, 233, 210)))) { aurora_cancel(); *redraw = true; }
  *redraw = true;
  return UI_NONE;
}

/* ------------------------------------------------------------------------------------------------ drawing */
static void top_header(const ui_model *m) {
  ui_scene_top(COL_TOP_BG);
  ui_rect(0, 0, 400, 24, COL_TOP_HDR);
  ui_text(8, 3, 0.6f, COL_CYAN, 0, "NSD Bridge");
  ui_text(392, 5, 0.45f, m->build_tag[0] ? COL_YELLOW : COL_DIM, UI_RIGHT, "AuroraOS  v%s%s%s", m->version, m->build_tag[0] ? " " : "", m->build_tag);
}

static void button(float x, float y, uint32_t col, const char *label) {
  ui_rect(x, y, 145, 50, col);
  ui_text(x + 72, y + 14, 0.55f, COL_WHITE, UI_CENTER, "%s", label);
}

static void draw_panel(const aur_status *s) {
  float y = 36;
  ui_text(12, y, 0.55f, COL_WHITE, 0, "AuroraOS");
  y += 22;
  ui_text(12, y, 0.42f, COL_WHITE, 0, "%s", s->latest_tag[0] ? s->latest_tag : s->state == AUR_IDLE ? UI_T("(not checked)", "(não verificado)") : UI_T("(checking...)", "(verificando...)"));
  y += 18;
  ui_text(12, y, 0.42f, COL_WHITE, 0, "Team AuroraOS");
  y += 20;
  if (!s->installed_tag[0]) ui_text(12, y, 0.45f, COL_DIM, 0, "%s", UI_T("Not installed", "Não instalado"));
  else if (s->is_update) ui_text(12, y, 0.45f, COL_YELLOW, 0, "%s", UI_T("Update available", "Atualizar"));
  else ui_text(12, y, 0.45f, COL_GREEN, 0, "%s", UI_T("Installed", "Instalado"));
  y += 18;
  if (s->installed_tag[0]) ui_text(12, y, 0.4f, COL_CYAN, 0, "%s", UI_T("Turn the console on with Start + Power to start AuroraOS.", "Ligue o console com Start + Power para iniciar o AuroraOS."));
}

void uiaur_draw(const ui_model *m) {
  aur_status s;
  char line[120];
  aurora_get(&s);
  top_header(m);
  draw_panel(&s);
  if (s.state == AUR_ERROR) ui_text(200, 150, 0.45f, COL_RED, UI_CENTER, "%s: %.40s", UI_T("Failed", "Falhou"), s.message);
  ui_scene_bottom(COL_BOT_BG);
  if (s.state == AUR_READY) {
    ui_bottom_chrome("AuroraOS", s.is_update ? UI_T("Update AuroraOS?", "Atualizar o AuroraOS?") : UI_T("Install AuroraOS?", "Instalar o AuroraOS?"),
                      UI_T("A: Yes   B: Cancel", "A: Sim   B: Cancelar"));
    button(10, 145, UI_RGB(0x4c, 0xaf, 0x50), s.is_update ? UI_T("A: Update", "A: Atualizar") : UI_T("A: Install", "A: Instalar"));
    button(165, 145, UI_RGB(0x42, 0x7a, 0xb8), UI_T("B: Cancel", "B: Cancelar"));
    return;
  }
  if (s.state == AUR_DONE) {
    ui_bottom_chrome("AuroraOS", UI_T("Done", "Concluído"), "A / B: OK");
    button(88, 160, UI_RGB(0x42, 0x7a, 0xb8), "OK");
    return;
  }
  if (s.state == AUR_ERROR) {
    ui_bottom_chrome("AuroraOS", UI_T("Failed", "Falhou"), "A / B: OK");
    button(88, 160, UI_RGB(0x42, 0x7a, 0xb8), "OK");
    return;
  }
  if (s.state == AUR_IDLE) {
    /* nothing checked yet, or the last check failed/was refused/was cancelled -- never a dead end */
    ui_bottom_chrome("AuroraOS", UI_T("Not checked yet", "Ainda não verificado"), UI_T("Y: Check   B: Back", "Y: Verificar   B: Voltar"));
    button(10, 145, UI_RGB(0x42, 0x7a, 0xb8), UI_T("Y: Check", "Y: Verificar"));
    button(165, 145, UI_RGB(0x42, 0x7a, 0xb8), UI_T("B: Back", "B: Voltar"));
    return;
  }
  /* busy: AUR_CHECKING, AUR_DOWNLOADING, AUR_VERIFYING, AUR_INSTALLING */
  {
    const char *phase = s.state == AUR_DOWNLOADING ? UI_T("Downloading", "Baixando") :
                         s.state == AUR_VERIFYING ? UI_T("Verifying", "Verificando") :
                         s.state == AUR_INSTALLING ? UI_T("Installing", "Instalando") : UI_T("Checking...", "Verificando...");
    ui_text(200, 100, 0.6f, COL_YELLOW, UI_CENTER, "%s", phase);
    if (s.state == AUR_DOWNLOADING || s.state == AUR_VERIFYING || s.state == AUR_INSTALLING) {
      float frac = (float)s.progress / 100.0f;
      if (frac > 1.0f) frac = 1.0f;
      ui_rect(30, 130, 340, 14, COL_BAR);
      ui_rect(30, 130, 340.0f * frac, 14, COL_GREEN);
      snprintf(line, sizeof line, "%u%%   %s %u / 3", s.progress, UI_T("file", "arquivo"), s.file_index + 1);
      ui_text(200, 150, 0.42f, COL_WHITE, UI_CENTER, "%s", line);
    }
    ui_bottom_chrome("AuroraOS", UI_T("Please wait", "Aguarde"), UI_T("B: Cancel", "B: Cancelar"));
    button(88, 160, UI_RGB(0xe5, 0x39, 0x35), UI_T("B: Cancel", "B: Cancelar"));
  }
}
#endif /* !AGENT_TEXT_UI */
