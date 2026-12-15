#if defined(__linux__)
#define _POSIX_C_SOURCE 200809L
#include "jh_firewall.h"
#include <string.h>
#include <unistd.h>

#define ARGS(...) ((const char *const[]){__VA_ARGS__, NULL})

typedef struct {
  jh_cli_t *ctx;
  const jh_firewall_options_t *options;
  jh_firewall_scope_t scope;
  const char *cidr;
  const char *env_program;
} firewall_t;

typedef enum {
  FIREWALL_UNKNOWN,
  FIREWALL_UFW,
  FIREWALLD,
  FIREWALL_IPTABLES
} fw_backend_t;
typedef struct {
  fw_backend_t backend;
  const char *label, *program, *zone;
  bool configured, persistence;
} fw_state_t;

typedef struct {
  const char *text;
  uint32_t code;
  hal_status_t status;
} reply_t;

static const char *const protocols[] = {"tcp", "udp"};
static const char *const comments[] = {"JaszczurHAL OTA callback",
                                       "JaszczurHAL OTA discovery"};

typedef enum {
  FIREWALL_COMMAND,
  FIREWALL_ROLLBACK,
  FIREWALL_PACKAGE
} execution_t;

static reply_t execute(firewall_t *fw, bool privileged,
                       const char *const *command, execution_t execution) {
  const bool elevate = privileged && geteuid() != 0;
  const char *argv[40] = {"LC_ALL=C"};
  size_t used = 1;
  if (elevate) {
    argv[used++] = "sudo";
    argv[used++] = "-n";
    argv[used++] = "--";
  }
  for (size_t i = 0; command[i] != NULL && used + 1 < COUNTOF(argv); ++i)
    argv[used++] = command[i];
  argv[used] = NULL;
  jh_process_capture_t output = {0};
  reply_t reply = {.code = UINT32_MAX};
  const uint32_t timeout = execution == FIREWALL_PACKAGE    ? 0
                           : execution == FIREWALL_ROLLBACK ? 30000
                                                            : 600000;
  reply.status = jh_host_capture_with_cancel(
      fw->env_program, fw->ctx->base, argv, timeout,
      execution == FIREWALL_COMMAND ? jh_cli_canceled : NULL,
      execution == FIREWALL_PACKAGE, &output, &reply.code);
  const jb_json_span_t out = jh_string_span(&output.out);
  const jb_json_span_t err = jh_string_span(&output.error);
  reply.text = jh_cli_text(
      fw->ctx,
      JH_PARTS(jh_firewall_trim(reply.code == 0 || !err.length ? out : err)));
  jh_host_capture_destroy(&output);
  if (execution == FIREWALL_ROLLBACK &&
      (reply.status != HAL_OK || reply.code != 0))
    fprintf(stderr, "OTA firewall rollback failed: %s (%s)\n", command[0],
            reply.status == HAL_OK ? reply.text
                                   : hal_status_to_string(reply.status));
  return reply;
}

static reply_t run(firewall_t *fw, bool privileged,
                   const char *const *command) {
  return execute(fw, privileged, command, FIREWALL_COMMAND);
}

static bool require_command(firewall_t *fw, reply_t reply, const char *label) {
  if (reply.status == HAL_OK && reply.code == 0)
    return true;
  const hal_status_t status = reply.status == HAL_OK ? HAL_EIO : reply.status;
  return jh_cli_error(
      fw->ctx, status, status == HAL_ECANCELED ? 130 : 1,
      JH_PARTS(
          jh_span(label), jh_span(": "),
          jh_span(reply.text[0] ? reply.text : hal_status_to_string(status))));
}

static bool is_interface(const char *text) {
  static const char allowed[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.:@";
  return text[0] && text[0] != '-' && strlen(text) <= 15 &&
         strspn(text, allowed) == strlen(text);
}

static bool discover_scopes(firewall_t *fw, const char *text,
                            const char *interface, bool from_address,
                            size_t *matches) {
  for (const char *p = text; *p;) {
    const char *end = p + strcspn(p, "\n");
    const jb_json_span_t line = {p, (size_t)(end - p)};
    const char *device =
        from_address ? interface : jh_firewall_field(fw->ctx, line, "dev");
    if (is_interface(device) &&
        (!*interface || strcmp(device, interface) == 0)) {
      const char *network =
          jh_firewall_field(fw->ctx, line, from_address ? "inet" : "");
      jh_ipv4_lan_t lan;
      if (jh_firewall_private_lan(network, &lan)) {
        if (*matches && (strcmp(fw->scope.interface_name, device) != 0 ||
                         fw->scope.lan.network != lan.network ||
                         fw->scope.lan.prefix != lan.prefix))
          return jh_firewall_error(fw->ctx,
                                   "multiple OTA LAN candidates were detected; "
                                   "pass --interface and --network");
        fw->scope = (jh_firewall_scope_t){device, lan};
        *matches = 1;
      }
    }
    p = *end ? end + 1 : end;
  }
  return fw->ctx->failure.status == HAL_OK;
}

static bool discover(firewall_t *fw) {
  if (!jh_host_program(fw->ctx, "ip"))
    return jh_firewall_error(
        fw->ctx, "iproute2 is required to determine the OTA LAN scope");
  const char *interface = fw->options->interface_name;
  if (*interface && !is_interface(interface))
    return jh_firewall_error(fw->ctx, "invalid interface name");
  if (!*interface) {
    const reply_t routes =
        run(fw, false, ARGS("ip", "-4", "route", "show", "default"));
    interface = jh_firewall_field(fw->ctx, jh_span(routes.text), "dev");
  }
  if (*fw->options->network) {
    if (!is_interface(interface))
      return jh_firewall_error(
          fw->ctx,
          "--interface is required when no default route is available");
    if (!jh_firewall_private_lan(fw->options->network, &fw->scope.lan))
      return jh_firewall_error(
          fw->ctx, "OTA firewall network must be RFC1918 private IPv4");
    fw->scope.interface_name = interface;
    return true;
  }
  size_t matches = 0;
  const reply_t routes =
      run(fw, false, ARGS("ip", "-4", "route", "show", "scope", "link"));
  if (!discover_scopes(fw, routes.text, interface, false, &matches))
    return false;
  if (!matches && *interface) {
    const reply_t addresses = run(fw, false,
                                  ARGS("ip", "-4", "-o", "addr", "show", "dev",
                                       interface, "scope", "global"));
    if (!discover_scopes(fw, addresses.text, interface, true, &matches))
      return false;
  }
  return matches ? true
                 : jh_firewall_error(fw->ctx, "no RFC1918 LAN was detected; "
                                              "pass --interface and --network");
}

static reply_t iprule(firewall_t *fw, const char *program, const char *action,
                      size_t protocol) {
  const char *args[25] = {program, "-t", "filter", action, "INPUT"};
  size_t n = 5;
  if (strcmp(action, "-I") == 0)
    args[n++] = "1";
  const char *const tail[] = {"-i",        fw->scope.interface_name,
                              "-s",        fw->cidr,
                              "-p",        protocols[protocol],
                              "--dport",   fw->options->port,
                              "-m",        "conntrack",
                              "--ctstate", "NEW",
                              "-m",        "comment",
                              "--comment", comments[protocol],
                              "-j",        "ACCEPT",
                              NULL};
  memcpy(args + n, tail, sizeof tail);
  return execute(fw, true, args,
                 strcmp(action, "-D") == 0 ? FIREWALL_ROLLBACK
                                           : FIREWALL_COMMAND);
}

static const char *rich_rule(firewall_t *fw, size_t protocol) {
  return jh_cli_text(
      fw->ctx, JH_PARTS(jh_span("rule family=\"ipv4\" source address=\""),
                        jh_span(fw->cidr), jh_span("\" port port=\""),
                        jh_span(fw->options->port), jh_span("\" protocol=\""),
                        jh_span(protocols[protocol]), jh_span("\" accept")));
}

static reply_t firewalld(firewall_t *fw, const char *zone, bool permanent,
                         const char *action, const char *rule) {
  return permanent ? execute(fw, true,
                             ARGS("firewall-cmd", "--permanent", "--zone", zone,
                                  action, rule),
                             strcmp(action, "--remove-rich-rule") == 0
                                 ? FIREWALL_ROLLBACK
                                 : FIREWALL_COMMAND)
                   : run(fw, true,
                         ARGS("firewall-cmd", "--zone", zone, action, rule));
}

static bool ufw_has_rules(firewall_t *fw) {
  const reply_t added = run(fw, true, ARGS("ufw", "show", "added"));
  for (size_t i = 0; added.code == 0 && i < COUNTOF(protocols); ++i) {
    const char *terms[] = {
        jh_cli_text(fw->ctx, JH_PARTS(jh_span("on "),
                                      jh_span(fw->scope.interface_name))),
        jh_cli_text(fw->ctx, JH_PARTS(jh_span("from "), jh_span(fw->cidr))),
        jh_cli_text(fw->ctx,
                    JH_PARTS(jh_span("port "), jh_span(fw->options->port))),
        jh_cli_text(fw->ctx,
                    JH_PARTS(jh_span("proto "), jh_span(protocols[i])))};
    if (!jh_firewall_matches_line(added.text, terms, COUNTOF(terms)))
      return false;
  }
  return added.code == 0;
}

static bool iptables_configured(firewall_t *fw, const char *command) {
  if (jh_host_program(fw->ctx, "systemctl") &&
      run(fw, true,
          ARGS("systemctl", "is-enabled", "netfilter-persistent.service"))
              .code != 0)
    return false;
  const reply_t saved = run(fw, true, ARGS("cat", "/etc/iptables/rules.v4"));
  if (saved.code != 0)
    return false;
  for (size_t i = 0; i < COUNTOF(protocols); ++i) {
    const char *terms[] = {
        "-A INPUT",
        jh_cli_text(fw->ctx, JH_PARTS(jh_span("-i "),
                                      jh_span(fw->scope.interface_name))),
        jh_cli_text(fw->ctx, JH_PARTS(jh_span("-s "), jh_span(fw->cidr))),
        jh_cli_text(fw->ctx, JH_PARTS(jh_span("-p "), jh_span(protocols[i]))),
        jh_cli_text(fw->ctx,
                    JH_PARTS(jh_span("--dport "), jh_span(fw->options->port))),
        comments[i],
        "-j ACCEPT"};
    if (iprule(fw, command, "-C", i).code != 0 ||
        !jh_firewall_matches_line(saved.text, terms, COUNTOF(terms)))
      return false;
  }
  return true;
}

static bool nft_blocks(const char *text) {
  static const char *const words[] = {"drop", "reject"};
  for (size_t i = 0; i < COUNTOF(words); ++i) {
    const char *p = text;
    const size_t length = strlen(words[i]);
    while ((p = strstr(p, words[i]))) {
      if ((p == text || strchr(" \t\r\n{}", p[-1])) &&
          strchr(" \t\r\n{};,", p[length]))
        return true;
      ++p;
    }
  }
  return false;
}

static fw_state_t detect(firewall_t *fw) {
  jh_cli_t *ctx = fw->ctx;
  if (jh_host_program(ctx, "ufw")) {
    const reply_t status = run(fw, true, ARGS("ufw", "status"));
    if (status.code == 0 && strstr(status.text, "Status: active"))
      return (fw_state_t){FIREWALL_UFW,      "ufw", "ufw", NULL,
                          ufw_has_rules(fw), true};
  }
  if (jh_host_program(ctx, "firewall-cmd")) {
    const reply_t status = run(fw, true, ARGS("firewall-cmd", "--state"));
    if (status.code == 0 &&
        jh_span_equal(jh_firewall_trim(jh_span(status.text)),
                      jh_span("running"))) {
      reply_t query = run(fw, true,
                          ARGS("firewall-cmd", "--get-zone-of-interface",
                               fw->scope.interface_name));
      jb_json_span_t zone = jh_firewall_trim(jh_span(query.text));
      if (query.code || !zone.length ||
          jh_span_equal(zone, jh_span("no zone"))) {
        query = run(fw, true, ARGS("firewall-cmd", "--get-default-zone"));
        zone = jh_firewall_trim(jh_span(query.text));
      }
      const char *name = jh_cli_text(ctx, JH_PARTS(zone));
      if (query.code || !name[0] || name[0] == '-' ||
          strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz012"
                       "3456789-_.") != strlen(name)) {
        (void)jh_firewall_error(ctx, "cannot determine firewalld zone");
        return (fw_state_t){0};
      }
      bool configured = true;
      for (size_t i = 0; i < COUNTOF(protocols) && configured; ++i) {
        const char *rule = rich_rule(fw, i);
        configured =
            firewalld(fw, name, false, "--query-rich-rule", rule).code == 0 &&
            firewalld(fw, name, true, "--query-rich-rule", rule).code == 0;
      }
      return (fw_state_t){FIREWALLD, "firewalld", "firewall-cmd",
                          name,      configured,  true};
    }
  }
  const char *iptables = jh_host_program(ctx, "iptables")       ? "iptables"
                         : jh_host_program(ctx, "iptables-nft") ? "iptables-nft"
                                                                : NULL;
  const bool nft = jh_host_program(ctx, "nft") != NULL;
  if (!iptables) {
    if (nft) {
      const reply_t rules = run(fw, true, ARGS("nft", "list", "ruleset"));
      if (rules.code || jh_firewall_trim(jh_span(rules.text)).length) {
        (void)jh_firewall_error(
            ctx,
            "an unmanaged native nftables ruleset is active or unreadable");
        return (fw_state_t){0};
      }
    }
    return (fw_state_t){
        FIREWALL_IPTABLES, "iptables", NULL, NULL, false, false};
  }
  if (!require_command(
          fw,
          run(fw, true, ARGS(iptables, "-t", "filter", "-n", "-L", "INPUT")),
          "cannot inspect the iptables INPUT chain"))
    return (fw_state_t){0};
  const reply_t input =
      run(fw, true, ARGS(iptables, "-t", "filter", "-S", "INPUT"));
  if (input.code == 0 && jh_span_equal(jh_firewall_trim(jh_span(input.text)),
                                       jh_span("-P INPUT ACCEPT"))) {
    const reply_t rules = nft ? run(fw, true, ARGS("nft", "list", "ruleset"))
                              : (reply_t){.text = "", .code = 0};
    if (rules.code == 0 && !nft_blocks(rules.text))
      return (fw_state_t){
          FIREWALL_IPTABLES, "iptables-permissive", iptables, NULL, true, true};
  }
  const bool persistence = jh_host_program(ctx, "netfilter-persistent") != NULL;
  return (fw_state_t){FIREWALL_IPTABLES,
                      "iptables",
                      iptables,
                      NULL,
                      persistence && iptables_configured(fw, iptables),
                      persistence};
}

static bool apply_firewalld(firewall_t *fw, fw_state_t state) {
  for (size_t i = 0; i < COUNTOF(protocols); ++i) {
    const char *rule = rich_rule(fw, i);
    bool added = false;
    if (firewalld(fw, state.zone, true, "--query-rich-rule", rule).code) {
      if (!require_command(
              fw, firewalld(fw, state.zone, true, "--add-rich-rule", rule),
              "cannot add permanent firewalld rule"))
        return false;
      added = true;
    }
    if (firewalld(fw, state.zone, false, "--query-rich-rule", rule).code) {
      const reply_t result =
          firewalld(fw, state.zone, false, "--add-rich-rule", rule);
      if (result.code) {
        if (added)
          (void)firewalld(fw, state.zone, true, "--remove-rich-rule", rule);
        return require_command(fw, result, "cannot add runtime firewalld rule");
      }
    }
  }
  return true;
}

static bool apply_iptables(firewall_t *fw, fw_state_t state) {
  jh_cli_t *ctx = fw->ctx;
  if (!state.persistence) {
    if (!jh_host_program(ctx, "apt-get"))
      return jh_firewall_error(
          ctx, "iptables persistence is unavailable and apt-get was not found");
    /* apt can be running dpkg as root. Wait for it before acting on Ctrl+C. */
    if (!jh_cli_require(ctx, jh_cli_canceled(NULL) ? HAL_ECANCELED : HAL_OK,
                        130, "firewall setup canceled") ||
        !require_command(
            fw, execute(fw, true, ARGS("apt-get", "update"), FIREWALL_PACKAGE),
            "cannot update package lists") ||
        !jh_cli_require(ctx, jh_cli_canceled(NULL) ? HAL_ECANCELED : HAL_OK,
                        130, "firewall setup canceled") ||
        !require_command(
            fw,
            execute(fw, true,
                    ARGS("env", "DEBIAN_FRONTEND=noninteractive", "apt-get",
                         "install", "-y", "iptables-persistent"),
                    FIREWALL_PACKAGE),
            "cannot install iptables persistence") ||
        !jh_cli_require(ctx, jh_cli_canceled(NULL) ? HAL_ECANCELED : HAL_OK,
                        130, "firewall setup canceled"))
      return false;
    state = detect(fw);
    if (state.backend != FIREWALL_IPTABLES || !state.persistence ||
        !state.program)
      return jh_firewall_error(
          ctx, "the iptables backend changed during package installation");
    if (state.configured)
      return true;
  }
  const char *save = strcmp(state.program, "iptables-nft") == 0 &&
                             jh_host_program(ctx, "iptables-nft-save")
                         ? "iptables-nft-save"
                         : "iptables-save";
  if (!jh_host_program(ctx, save))
    return jh_firewall_error(
        ctx, "iptables-save is required for IPv4 rule persistence");
  if (jh_host_program(ctx, "systemctl") &&
      !require_command(
          fw,
          run(fw, true,
              ARGS("systemctl", "enable", "netfilter-persistent.service")),
          "cannot enable netfilter persistence"))
    return false;
  bool inserted[COUNTOF(protocols)] = {false};
  reply_t result = {.text = "", .code = 0};
  for (size_t i = 0; i < COUNTOF(protocols) && result.code == 0; ++i) {
    if (iprule(fw, state.program, "-C", i).code) {
      result = iprule(fw, state.program, "-I", i);
      inserted[i] = result.status == HAL_OK && result.code == 0;
    }
  }
  if (!result.code)
    result = run(fw, true, ARGS(save, "-f", "/etc/iptables/rules.v4"));
  if (result.code)
    for (size_t i = 0; i < COUNTOF(protocols); ++i)
      if (inserted[i])
        (void)iprule(fw, state.program, "-D", i);
  return require_command(fw, result,
                         "cannot install persistent iptables rules");
}

static bool apply(firewall_t *fw, fw_state_t state) {
  if (state.backend == FIREWALLD)
    return apply_firewalld(fw, state);
  if (state.backend == FIREWALL_IPTABLES)
    return apply_iptables(fw, state);
  if (state.backend == FIREWALL_UFW) {
    for (size_t i = 0; i < COUNTOF(protocols); ++i)
      if (!require_command(
              fw,
              run(fw, true,
                  ARGS("ufw", "allow", "in", "on", fw->scope.interface_name,
                       "proto", protocols[i], "from", fw->cidr, "to", "any",
                       "port", fw->options->port, "comment", comments[i])),
              "cannot add ufw rule"))
        return false;
    return true;
  }
  return jh_firewall_error(fw->ctx,
                           "no supported firewall backend was detected");
}

static bool ports_available(firewall_t *fw) {
  if (!jh_host_program(fw->ctx, "ss"))
    return true;
  const char *filter = jh_cli_text(
      fw->ctx, JH_PARTS(jh_span("sport = :"), jh_span(fw->options->port)));
  const char *options[] = {"-ltn", "-lun"};
  for (size_t i = 0; i < COUNTOF(options); ++i) {
    const reply_t sockets =
        run(fw, false, ARGS("ss", "-H", options[i], filter));
    if (sockets.code == 0 && jh_firewall_trim(jh_span(sockets.text)).length)
      return jh_firewall_error(fw->ctx, "an OTA port is already in use");
  }
  return true;
}

int jh_firewall_linux(jh_cli_t *ctx, const jh_firewall_options_t *options) {
  firewall_t fw = {.ctx = ctx, .options = options};
  FILE *output = ctx->json ? stderr : stdout;
  fw.env_program = jh_host_program(ctx, "env");
  if (!fw.env_program) {
    (void)jh_firewall_error(
        ctx, "env is required to run firewall commands in the C locale");
    return 0;
  }
  if (!discover(&fw))
    return 0;
  fw.cidr = jh_firewall_cidr(ctx, fw.scope.lan);
  const bool root = geteuid() == 0;
  const bool has_sudo = !root && jh_host_program(ctx, "sudo");
  const reply_t credentials =
      has_sudo ? run(&fw, true, ARGS("true")) : (reply_t){0};
  if (has_sudo && credentials.status == HAL_ECANCELED) {
    (void)require_command(&fw, credentials, "firewall inspection canceled");
    return 0;
  }
  const bool ready = root || (has_sudo && credentials.status == HAL_OK &&
                              credentials.code == 0);
  fw_state_t state = ready ? detect(&fw) : (fw_state_t){0};
  if (ctx->failure.status != HAL_OK)
    return 0;
  if (state.configured) {
    fprintf(
        output,
        "OTA firewall already allows TCP/%s and UDP/%s from %s on %s (%s).\n",
        options->port, options->port, fw.cidr, fw.scope.interface_name,
        state.label);
    jh_firewall_result(ctx, fw.scope, state.label, options->port, "configured");
    return 0;
  }
  if (options->check) {
    if (!ready) {
      (void)jh_cli_require(ctx, HAL_EPERM, 2,
                           has_sudo
                               ? "Run sudo -v in your terminal, then retry."
                               : "Firewall inspection requires root or sudo.");
      return 0;
    }
    (void)jh_firewall_error(ctx, "OTA firewall rules are missing.");
    return 0;
  }
  if (!ports_available(&fw))
    return 0;
  fprintf(output,
          "Linux firewall OTA plan:\n  interface: %s\n  source:    %s\n"
          "  ports:     TCP/%s callback, UDP/%s discovery replies\n"
          "  lifetime:  persistent across reboot\n  backend:   %s\n",
          fw.scope.interface_name, fw.cidr, options->port, options->port,
          state.label ? state.label
                      : "inspection needs cached sudo credentials");
  if (!ready || state.backend == FIREWALL_IPTABLES) {
    if (!state.persistence)
      fputs("  package:   iptables-persistent may be installed if required\n",
            output);
    fputs("  storage:   iptables-save writes the active IPv4 ruleset to "
          "/etc/iptables/rules.v4"
          "\n  boot:      netfilter-persistent.service is enabled when "
          "systemctl is available\n",
          output);
  }
  if (options->dry_run) {
    fputs("Dry run: no firewall changes were made.\n", output);
    jh_firewall_result(ctx, fw.scope, state.label ? state.label : "unknown",
                       options->port, "dry-run");
    return 0;
  }
  if (!ready) {
    (void)jh_cli_require(ctx, HAL_EPERM, 2,
                         has_sudo ? "Run sudo -v in your terminal, then retry."
                                  : "Firewall setup requires root or sudo.");
    return 0;
  }
  if (!options->yes &&
      !jh_host_confirm(ctx, "Allow these LAN-scoped OTA rules? [y/N] ")) {
    if (ctx->failure.status == HAL_OK) {
      fputs(
          "OTA firewall setup skipped. Re-run this helper before using OTA.\n",
          output);
      jh_firewall_result(ctx, fw.scope, state.label ? state.label : "unknown",
                         options->port, "skipped");
    }
    return 0;
  }
  if (ctx->failure.status != HAL_OK)
    return 0;
  if (!state.configured && !apply(&fw, state))
    return 0;
  state = detect(&fw);
  if (!state.configured)
    (void)jh_firewall_error(
        ctx, "the OTA firewall rules could not be verified as persistent");
  else {
    fprintf(output,
            "Configured persistent OTA access: TCP/%s and UDP/%s from %s on %s "
            "(%s).\n",
            options->port, options->port, fw.cidr, fw.scope.interface_name,
            state.label);
    jh_firewall_result(ctx, fw.scope, state.label, options->port, "applied");
  }
  return 0;
}
#elif !defined(_WIN32)
#include "jh_firewall.h"
int jh_firewall_linux(jh_cli_t *ctx, const jh_firewall_options_t *options) {
  (void)options;
  (void)jh_firewall_error(ctx, "the Linux OTA firewall backend requires Linux");
  return 0;
}
#else
typedef int jh_firewall_linux_not_used_on_windows;
#endif
