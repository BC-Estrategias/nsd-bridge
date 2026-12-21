#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "portpack.h"

/* UTF-8 accented letters below use octal escapes (always exactly 3 digits), not hex: a hex escape
 * is unbounded-length and swallows any following hex digit (e.g. "\xc3\xbado" misparses, since
 * b/a/d are all valid hex digits), which octal's fixed width avoids. */
#define UTF8_a_tilde "\303\243"   /* ã */
#define UTF8_u_acute "\303\272"   /* ú */
#define UTF8_a_acute "\303\241"   /* á */
#define UTF8_i_acute "\303\255"   /* í */
#define UTF8_c_cedilla "\303\247" /* ç */
#define UTF8_o_acute "\303\263"   /* ó */

int main(void) {
  {
    uint8_t out[32];
    const char *hex = "84f0a312cb098862030ba3dad9b1fa81895603f9f0e07168821a387172f7d167";
    assert(port_hex32_to_bytes(hex, out) == true);
    assert(out[0] == 0x84 && out[31] == 0x67);
    assert(port_hex32_to_bytes("too-short", out) == false);
  }

  assert(port_extras_up_to_date("", "\"abc123\"") == false);
  assert(port_extras_up_to_date("\"abc123\"", "\"abc123\"") == true);
  assert(port_extras_up_to_date("\"abc123\"", "\"def456\"") == false);

  {
    /* the per-file sidecar for the loose-files extras sync: "relpath\tetag\n" lines */
    const char *sidecar = "musica/BGM_1.ctm\t\"aaa\"\nmovies/op_ds.ctv\t\"bbb\"\n";
    char etag[96];
    assert(port_sidecar_get(sidecar, "movies/op_ds.ctv", etag, sizeof etag) == true);
    assert(!strcmp(etag, "\"bbb\""));
    assert(port_sidecar_get(sidecar, "musica/BGM_1.ctm", etag, sizeof etag) == true);
    assert(!strcmp(etag, "\"aaa\""));
    assert(port_sidecar_get(sidecar, "musica/BGM_2.ctm", etag, sizeof etag) == false);
    assert(etag[0] == '\0');
    /* a prefix of another entry's name must not false-match ("musica/BGM_1" vs "musica/BGM_11.ctm") */
    assert(port_sidecar_get("musica/BGM_11.ctm\t\"ccc\"\n", "musica/BGM_1", etag, sizeof etag) == false);
    assert(port_sidecar_get("", "musica/BGM_1.ctm", etag, sizeof etag) == false);
  }

  {
    /* the real Chrono Trigger info.md, byte for byte: backslash-escaped brackets, trailing
     * double-space markdown hard breaks, "n" + UTF8_a_tilde + "o" checked for extras mandatoriness */
    const char *text =
      "**Chrono Trigger 3DS**\n"
      "\n"
      "Idioma: EN / PT-BR  \n"
      "Vers" UTF8_a_tilde "o: 0.1  \n"
      "Equipe: Game Again  \n"
      "Pasta: /3ds/chrono-trigger-3ds  \n"
      "Arquivos: \\[x\\]opcional | \\[\\]sim | \\[\\]n" UTF8_a_tilde "o  \n"
      "Conte" UTF8_u_acute "do: " UTF8_a_acute "udio e v" UTF8_i_acute "deo remasterizados  \n"
      "Instala" UTF8_c_cedilla UTF8_a_tilde "o: \\[x\\] cia | \\[\\]github  \n"
      "3DS: \\[\\]sim | \\[x\\] n" UTF8_a_tilde "o  \n"
      "New 3DS: \\[x\\]sim | \\[\\] n" UTF8_a_tilde "o  \n"
      "Libera" UTF8_c_cedilla UTF8_a_tilde "o: \\[x\\]teste | \\[\\]sim | \\[\\]n" UTF8_a_tilde "o";
    port_info info;
    assert(port_parse_info(text, &info) == true);
    assert(!strcmp(info.version, "0.1"));
    assert(!strcmp(info.team, "Game Again"));
    assert(!strcmp(info.folder, "/3ds/chrono-trigger-3ds"));
    assert(!strcmp(info.content_desc, UTF8_a_acute "udio e v" UTF8_i_acute "deo remasterizados"));
    assert(info.has_extras == true);
    assert(info.extras_mandatory == false); /* "opcional" checked, not "sim" */
    assert(info.install_github == false);   /* "cia" checked */
    assert(info.repo_url[0] == '\0');       /* no "Repositorio:" line for a cia source */
    assert(info.works_old3ds == false);     /* "nao" checked */
    assert(info.works_new3ds == true);      /* "sim" checked */
    assert(info.release == PORT_RELEASE_TEST);
  }

  {
    /* plain, non-escaped brackets must parse the same way (a different markdown editor's output) */
    const char *text =
      "Equipe: Solo Dev\n"
      "Vers" UTF8_a_tilde "o: 2.0\n"
      "Pasta: /3ds/example\n"
      "Arquivos: []opcional | [x]sim | []n" UTF8_a_tilde "o\n"
      "Instala" UTF8_c_cedilla UTF8_a_tilde "o: [] cia | [x]github\n"
      "Reposit" UTF8_o_acute "rio: <https://github.com/example/example/releases/latest/download/game.cia>\n"
      "3DS: [x]sim | [] n" UTF8_a_tilde "o\n"
      "New 3DS: [x]sim | [] n" UTF8_a_tilde "o\n"
      "Libera" UTF8_c_cedilla UTF8_a_tilde "o: []teste | [x]sim | []n" UTF8_a_tilde "o\n";
    port_info info;
    assert(port_parse_info(text, &info) == true);
    assert(info.has_extras == true);
    assert(info.extras_mandatory == true); /* "sim" checked, not "opcional" */
    assert(info.install_github == true);
    assert(!strcmp(info.repo_url, "<https://github.com/example/example/releases/latest/download/game.cia>"));
    assert(info.works_old3ds == true);
    assert(info.works_new3ds == true);
    assert(info.release == PORT_RELEASE_PUBLIC);
  }

  {
    /* no recognizable "Equipe:" line at all: not an info.md */
    const char *text = "this is not an info.md\njust some text\n";
    port_info info;
    assert(port_parse_info(text, &info) == false);
  }

  {
    /* missing/unreadable fields default to the safest choice: no extras, incompatible, never
     * listed (not even in the hidden-games mode) - a broken info.md hides the port, never
     * mis-installs it */
    const char *text = "Equipe: Nobody\n";
    port_info info;
    assert(port_parse_info(text, &info) == true);
    assert(info.has_extras == false);
    assert(info.extras_mandatory == false);
    assert(info.install_github == false);
    assert(info.works_old3ds == false);
    assert(info.works_new3ds == false);
    assert(info.release == PORT_RELEASE_OFF);
  }

  printf("portpack: all ok\n");
  return 0;
}
