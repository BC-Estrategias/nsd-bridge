/* Shared by ui.c and ui_inst.c (the installer screens): colors and the list row helper. */
#ifndef UI_INTERNAL_H
#define UI_INTERNAL_H

#include "ui.h"

#define COL_TOP_BG UI_RGB(0x2b, 0x2d, 0x33)
#define COL_TOP_HDR UI_RGB(0x1b, 0x1c, 0x20)
#define COL_BAR UI_RGB(0x3f, 0x41, 0x47)
#define COL_BOT_BG UI_RGB(0xe8, 0xe8, 0xe8)
#define COL_TITLE UI_RGB(0xcf, 0xcf, 0xcf)
#define COL_SEL UI_RGB(0xb4, 0xb4, 0xb4)
#define COL_INK UI_RGB(0x22, 0x22, 0x22)
#define COL_WHITE UI_RGB(0xff, 0xff, 0xff)
#define COL_DIM UI_RGB(0x9a, 0xa0, 0xaa)
#define COL_GREEN UI_RGB(0x6b, 0xd0, 0x6b)
#define COL_YELLOW UI_RGB(0xf0, 0xc8, 0x3c)
#define COL_RED UI_RGB(0xf0, 0x5a, 0x50)
#define COL_CYAN UI_RGB(0x6a, 0xc8, 0xf0)
#define COL_INK_RED UI_RGB(0xb0, 0x20, 0x20)
#define COL_INK_GREEN UI_RGB(0x1b, 0x7a, 0x2b)

/* One list row on the bottom screen: highlight when i == sel, name left, value right. */
void ui_list_row(int i, int sel, int top, const char *name, const char *val, uint32_t ink);

/* ---- installer screens (ui_inst.c) ---- */
void uii_sd_open(void);                                   /* start the SD browser at /cias (or the root) */
/* The SD browser: returns UI_INST_SD with ui_arg_str() = the chosen path; *leave = true when B left the browser. */
ui_action uii_sd_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave);
void uii_sd_draw(void);
void uii_recv_draw(const ui_model *m);                    /* "waiting for a URL" (bottom screen) */
/* The install flow (probe / confirm / progress / result) takes over both screens for every state
 * except INS_INSTALLING, where it is only shown again after uii_flow_show() (the rest of the app is
 * free to navigate while a confirmed job downloads/installs in the background; see draw_install_chip()
 * in ui.c for the persistent status note shown elsewhere meanwhile). */
bool uii_flow_active(const ui_model *m);
ui_action uii_flow_handle(u32 down, const touchPosition *touch, const ui_model *m, bool *redraw);
void uii_flow_draw(const ui_model *m);
void uii_flow_show(void);  /* re-open the full screen while INS_INSTALLING (tapping the status chip) */
void uii_flow_hide(void);  /* back to the background (title-bar tap or START, while re-opened) */

/* ---- titles screens (ui_titles.c) ---- */
void uit_open(void);
void uit_shutdown(void);
void uit_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave);
void uit_draw(const ui_model *m);   /* draws both screens */

/* ---- translations screens (ui_trans.c) ---- */
void uitr_open(int kind);   /* 0 translations, 1 mods */
bool uitr_flow_active(void);
ui_action uitr_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave);
void uitr_draw(const ui_model *m);   /* draws both screens */
void uitr_set_message(const char *m);

/* ---- ports screen (ui_ports.c) ---- */
void uiports_open(void);
ui_action uiports_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave);
void uiports_draw(const ui_model *m);

/* ---- AuroraOS screen (ui_aurora.c) ---- */
void uiaur_open(void);
void uiaur_draw(const ui_model *m);
ui_action uiaur_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave);

/* ---- Sources screen (ui_sources.c) ---- */
void uisrc_open_manage(void); /* Settings: just the link */
void uisrc_open_browse(void); /* Installer: the file picker */
bool uisrc_is_browsing(void); /* which of the two is currently open (for where B/START should leave to) */
ui_action uisrc_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave);
void uisrc_draw(const ui_model *m);
const char *uisrc_dest_path(void);       /* the "/roms/gba" folder the destination browser is showing */
void uisrc_dest_refresh(const char *select); /* re-reads it (e.g. after a folder was created) and selects `select` */
void uisrc_set_message(const char *m);   /* shown under the "type the link" / destination screens */

/* ---- exported by main.c: true when `path` ("/roms", no "sdmc:") is open for writing ---- */
bool nsd_write_allowed(const char *path);

/* ---- exported by main.c: true on a New 3DS/New 2DS (APT_CheckNew3DS), false on an Old 3DS/2DS ---- */
bool device_is_new3ds(void);

#endif
