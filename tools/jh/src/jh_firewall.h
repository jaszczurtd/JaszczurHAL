#ifndef JH_FIREWALL_H
#define JH_FIREWALL_H

#include "jh_host_tools.h"

typedef struct {
  uint32_t address, network;
  unsigned prefix;
} jh_ipv4_lan_t;

typedef struct {
  const char *interface_name, *network, *port;
  bool check, dry_run, yes;
} jh_firewall_options_t;

typedef struct {
  const char *interface_name;
  jh_ipv4_lan_t lan;
} jh_firewall_scope_t;

bool jh_firewall_private_lan(const char *text, jh_ipv4_lan_t *lan);
bool jh_firewall_covers(jh_ipv4_lan_t lan, uint32_t address);
const char *jh_firewall_cidr(jh_cli_t *ctx, jh_ipv4_lan_t lan);
const char *jh_firewall_ipv4(jh_cli_t *ctx, uint32_t address);
const char *jh_firewall_field(jh_cli_t *ctx, jb_json_span_t line,
                              const char *word);
bool jh_firewall_matches_line(const char *text, const char *const *terms,
                              size_t count);
jb_json_span_t jh_firewall_trim(jb_json_span_t text);
bool jh_firewall_error(jh_cli_t *ctx, const char *text);
void jh_firewall_result(jh_cli_t *ctx, jh_firewall_scope_t scope,
                        const char *backend, const char *port,
                        const char *outcome);
int jh_firewall_linux(jh_cli_t *ctx, const jh_firewall_options_t *options);
int jh_firewall_windows(jh_cli_t *ctx, const jh_firewall_options_t *options);
#endif
