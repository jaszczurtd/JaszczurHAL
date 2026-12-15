#include "jh_firewall.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static bool decimal(const char **cursor, unsigned maximum, unsigned *out) {
  const char *p = *cursor;
  unsigned value = 0;
  if (!jh_ascii_is_digit(*p))
    return false;
  do {
    const unsigned digit = (unsigned)(*p++ - '0');
    if (digit > maximum || value > (maximum - digit) / 10u)
      return false;
    value = value * 10u + digit;
  } while (jh_ascii_is_digit(*p));
  *cursor = p;
  *out = value;
  return true;
}

static uint32_t mask(unsigned prefix) {
  return prefix ? UINT32_MAX << (32u - prefix) : 0u;
}

static bool ipv4_address(const char **cursor, uint32_t *out) {
  const char *text = *cursor;
  uint32_t address = 0;
  for (size_t i = 0; i < 4; ++i) {
    unsigned octet = 0;
    if (*text == '0' && jh_ascii_is_digit(text[1]))
      return false;
    if (!decimal(&text, 255, &octet) || (i < 3 && *text++ != '.'))
      return false;
    address = (address << 8) | octet;
  }
  *out = address;
  *cursor = text;
  return true;
}

bool jh_firewall_private_lan(const char *text, jh_ipv4_lan_t *lan) {
  uint32_t address = 0;
  unsigned prefix = 32;
  if (!ipv4_address(&text, &address))
    return false;
  if (*text == '/') {
    ++text;
    if (strchr(text, '.')) {
      uint32_t netmask = 0;
      if (!ipv4_address(&text, &netmask))
        return false;
      if (netmask && (netmask & UINT32_C(0x80000000)) == 0)
        netmask = ~netmask;
      while (prefix && mask(prefix) != netmask)
        --prefix;
      if (mask(prefix) != netmask)
        return false;
    } else if (!decimal(&text, 32, &prefix)) {
      return false;
    }
  }
  if (*text)
    return false;
  const uint32_t network = address & mask(prefix);
  if (!((prefix >= 8 && (network >> 24) == 10) ||
        (prefix >= 12 && (network >> 20) == 0xac1) ||
        (prefix >= 16 && (network >> 16) == 0xc0a8)))
    return false;
  *lan = (jh_ipv4_lan_t){address, network, prefix};
  return true;
}

bool jh_firewall_covers(jh_ipv4_lan_t lan, uint32_t address) {
  return (address & mask(lan.prefix)) == lan.network;
}

const char *jh_firewall_ipv4(jh_cli_t *ctx, uint32_t address) {
  char text[16];
  (void)snprintf(text, sizeof text, "%u.%u.%u.%u", (unsigned)(address >> 24),
                 (unsigned)((address >> 16) & 255),
                 (unsigned)((address >> 8) & 255), (unsigned)(address & 255));
  return jh_cli_text(ctx, JH_PARTS(jh_span(text)));
}

const char *jh_firewall_cidr(jh_cli_t *ctx, jh_ipv4_lan_t lan) {
  const char *address = jh_firewall_ipv4(ctx, lan.network);
  const char *prefix = jh_cli_size(ctx, lan.prefix);
  return jh_cli_text(ctx,
                     JH_PARTS(jh_span(address), jh_span("/"), jh_span(prefix)));
}

jb_json_span_t jh_firewall_trim(jb_json_span_t text) {
  while (text.length && isspace((unsigned char)text.data[0])) {
    ++text.data;
    --text.length;
  }
  while (text.length && isspace((unsigned char)text.data[text.length - 1]))
    --text.length;
  return text;
}

static jb_json_span_t word_at(jb_json_span_t *line) {
  *line = jh_firewall_trim(*line);
  size_t end = 0;
  while (end < line->length && !isspace((unsigned char)line->data[end]))
    ++end;
  const jb_json_span_t result = {line->data, end};
  line->data += end;
  line->length -= end;
  return result;
}

const char *jh_firewall_field(jh_cli_t *ctx, jb_json_span_t line,
                              const char *word) {
  const jb_json_span_t wanted = jh_span(word);
  if (*word)
    while (line.length)
      if (jh_span_equal(word_at(&line), wanted))
        return jh_cli_text(ctx, JH_PARTS(word_at(&line)));
  return jh_cli_text(ctx, JH_PARTS(word_at(&line)));
}

bool jh_firewall_matches_line(const char *text, const char *const *terms,
                              size_t count) {
  for (const char *line = text; *line;) {
    const char *end = line + strcspn(line, "\n");
    bool matches = true;
    for (size_t i = 0; i < count && matches; ++i) {
      const size_t n = strlen(terms[i]);
      const char *at = line;
      bool found = false;
      while ((at = strstr(at, terms[i])) && at < end &&
             (size_t)(end - at) >= n) {
        const bool start =
            at == line || isspace((unsigned char)at[-1]) || at[-1] == '"';
        const bool finish =
            at + n == end || isspace((unsigned char)at[n]) || at[n] == '"';
        if (start && finish) {
          found = true;
          break;
        }
        ++at;
      }
      matches = found;
    }
    if (matches)
      return true;
    line = *end ? end + 1 : end;
  }
  return false;
}

bool jh_firewall_error(jh_cli_t *ctx, const char *text) {
  return jh_cli_require(ctx, HAL_ECONFIG, 1, text);
}

void jh_firewall_result(jh_cli_t *ctx, jh_firewall_scope_t scope,
                        const char *backend, const char *port,
                        const char *outcome) {
  if (!ctx->json || ctx->failure.status != HAL_OK)
    return;
  const char *network = jh_firewall_cidr(ctx, scope.lan);
  jh_result_begin(ctx, 1024 + 6 * strlen(scope.interface_name), 16);
  jh_result_text(ctx, "command", "ota.firewall");
  jh_result_text(ctx, "status", "HAL_OK");
  jh_result_text(ctx, "outcome", outcome);
  jh_result_text(ctx, "backend", backend);
  jh_result_text(ctx, "interface", scope.interface_name);
  jh_result_text(ctx, "network", network);
  jh_result_number(ctx, "port", (uint64_t)strtoul(port, NULL, 10));
  (void)jh_result_finish(ctx);
}

int jh_cli_ota_firewall(jh_cli_t *ctx) {
  const bool check = ctx->args.present[opt_check];
  const bool dry_run = ctx->args.present[opt_dry_run];
  const bool yes = ctx->args.present[opt_yes];
  const char *interface = ctx->args.values[opt_probe_interface];
  const char *network = ctx->args.values[opt_network];
  const size_t port = jh_cli_count(ctx, opt_port, 8266, 65535,
                                   "--port must be in range 1..65535");
  if (!jh_cli_require(ctx, port ? HAL_OK : HAL_EINVAL, 2,
                      "--port must be in range 1..65535") ||
      !jh_cli_require(ctx, !(check && dry_run) ? HAL_OK : HAL_EINVAL, 2,
                      "--check and --dry-run are mutually exclusive") ||
      !jh_cli_require(
          ctx, !yes || (interface[0] && network[0]) ? HAL_OK : HAL_EINVAL, 2,
          "--yes requires explicit --interface and --network") ||
      !jh_cli_install_cancellation(ctx))
    return 0;
  const jh_firewall_options_t options = {
      interface, network, jh_cli_size(ctx, port), check, dry_run, yes};
#ifdef _WIN32
  return jh_firewall_windows(ctx, &options);
#else
  return jh_firewall_linux(ctx, &options);
#endif
}
