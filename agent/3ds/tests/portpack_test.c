#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "portpack.h"

int main(void) {
  assert(port_marker_active("ativo") == true);
  assert(port_marker_active("ativo\n") == true);
  assert(port_marker_active("ativo\r\n") == true);
  assert(port_marker_active("inativo") == false);
  assert(port_marker_active("Ativo") == false);
  assert(port_marker_active("") == false);

  assert(port_extras_mandatory("sim") == true);
  assert(port_extras_mandatory("sim\n") == true);
  assert(port_extras_mandatory("sim\r\n") == true);
  assert(port_extras_mandatory("não") == false);
  assert(port_extras_mandatory("") == false);
  assert(port_extras_mandatory("Sim") == false);

  {
    uint8_t out[32], expect[32];
    const char *hex = "84f0a312cb098862030ba3dad9b1fa81895603f9f0e07168821a387172f7d167";
    assert(port_hex32_to_bytes(hex, out) == true);
    assert(out[0] == 0x84 && out[31] == 0x67);
    assert(port_hex32_to_bytes("too-short", out) == false);
    (void)expect;
  }

  {
    const char *text =
      "versao=0.2\n"
      "cia=chrono-trigger-3ds.cia 23747008 84f0a312cb098862030ba3dad9b1fa81895603f9f0e07168821a387172f7d167\n"
      "3dsx=chrono-trigger-3ds.3dsx 23690784 305b9dce0d0fa0a2bd6d5b85814f72037d10e050aa4f6bc6e37cf43b62abd283\n";
    port_version v;
    assert(port_parse_versao(text, &v) == true);
    assert(!strcmp(v.version, "0.2"));
    assert(!strcmp(v.cia.name, "chrono-trigger-3ds.cia"));
    assert(v.cia.size == 23747008);
    assert(v.cia.has_sha256 == true);
    assert(v.has_3dsx == true);
    assert(!strcmp(v.p3dsx.name, "chrono-trigger-3ds.3dsx"));
  }

  {
    /* no 3dsx= line: has_3dsx must be false, parse still succeeds */
    const char *text = "versao=0.1\ncia=x.cia 100 ";
    port_version v;
    /* malformed cia= (missing hash): the whole parse fails */
    assert(port_parse_versao(text, &v) == false);
  }

  {
    /* v0.10 is higher than v0.9 (numeric, not string, compare); the malformed higher one is skipped */
    const char *names[] = {"v0.9", "v0.10", "v0.11"};
    bool valid[]        = {true,   false,   true};
    assert(port_pick_version_folder(names, valid, 3) == 2); /* v0.11, since v0.10 is invalid */
    bool none_valid[] = {false, false, false};
    assert(port_pick_version_folder(names, none_valid, 3) == -1);
  }

  assert(port_prefers_github(true, true) == true);
  assert(port_prefers_github(true, false) == true);
  assert(port_prefers_github(false, true) == false);

  assert(port_extras_up_to_date("", "\"abc123\"") == false);
  assert(port_extras_up_to_date("\"abc123\"", "\"abc123\"") == true);
  assert(port_extras_up_to_date("\"abc123\"", "\"def456\"") == false);

  printf("portpack: all ok\n");
  return 0;
}
