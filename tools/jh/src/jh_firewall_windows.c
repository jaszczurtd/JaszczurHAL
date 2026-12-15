#ifdef _WIN32
#include "jh_firewall.h"
#include <string.h>
#include <windows.h>

/* NetTCPIP and NetSecurity supply OS records. Network selection, rule shape,
 * consent and application are driven by the C command. */
static const char network_query[] =
    "$defaults=@(Get-NetRoute -AddressFamily IPv4 -DestinationPrefix "
    "'0.0.0.0/0' "
    "-ErrorAction SilentlyContinue | Where-Object NextHop -ne '0.0.0.0' | "
    "Select-Object -ExpandProperty InterfaceIndex -Unique);"
    "$rows=@(foreach($profile in Get-NetConnectionProfile){"
    "$adapter=Get-NetAdapter -InterfaceIndex $profile.InterfaceIndex;"
    "foreach($address in Get-NetIPAddress -InterfaceIndex "
    "$profile.InterfaceIndex "
    "-AddressFamily IPv4 -ErrorAction SilentlyContinue){"
    "[pscustomobject]@{alias=[string]$profile.InterfaceAlias;"
    "address=[string]$address.IPAddress;prefix=[int]$address.PrefixLength;"
    "private=([string]$profile.NetworkCategory -eq 'Private');"
    "up=([string]$adapter.Status -eq 'Up');"
    "preferred=([string]$address.AddressState -eq 'Preferred');"
    "default=($defaults -contains $profile.InterfaceIndex)}}});"
    "ConvertTo-Json -Compress -InputObject $rows";

static bool flag(jb_json_tree_view_t row, const char *key) {
  bool value = false;
  return jb_json_tree_get_bool(jh_json_field(row, key), &value) == HAL_OK &&
         value;
}

static const char *field(jh_cli_t *ctx, jb_json_tree_view_t row,
                         const char *key) {
  jb_json_span_t text = {0};
  return jh_json_string(jh_json_field(row, key), &text) &&
                 !memchr(text.data, '\0', text.length) && text.length
             ? jh_cli_text(ctx, JH_PARTS(text))
             : "";
}

static bool discover(jh_cli_t *ctx, const jh_firewall_options_t *opts,
                     jh_firewall_scope_t *scope) {
  const bool explicit_scope = opts->interface_name[0] || opts->network[0];
  jh_ipv4_lan_t requested = {0};
  if (opts->network[0] && !jh_firewall_private_lan(opts->network, &requested))
    return jh_firewall_error(
        ctx, "OTA firewall network must be RFC1918 private IPv4");
  uint32_t code;
  const char *out = jh_powershell(ctx, network_query, &code);
  jb_json_tree_t *tree = NULL;
  if (code != 0 ||
      jh_json_loads_text(jh_firewall_trim(jh_span(out)), &tree) != HAL_OK)
    return jh_firewall_error(
        ctx, "Windows network discovery returned an error or invalid JSON");
  jb_json_tree_view_t rows = {0};
  (void)jb_json_tree_root(tree, &rows);
  bool preferred = false, ambiguous = false;
  for (size_t i = 0; i < jh_json_count(rows) && ctx->failure.status == HAL_OK;
       ++i) {
    const jb_json_tree_view_t row = jh_json_item(rows, i);
    if (!flag(row, "private") || !flag(row, "up") || !flag(row, "preferred"))
      continue;
    const char *alias = field(ctx, row, "alias");
    if (!*alias ||
        (opts->interface_name[0] && _stricmp(alias, opts->interface_name) != 0))
      continue;
    int64_t prefix = 0;
    if (!jh_json_int64(jh_json_field(row, "prefix"), &prefix) || prefix < 0 ||
        prefix > 32)
      continue;
    const char *ip = field(ctx, row, "address");
    const char *network =
        jh_cli_text(ctx, JH_PARTS(jh_span(ip), jh_span("/"),
                                  jh_span(jh_cli_size(ctx, (size_t)prefix))));
    jh_ipv4_lan_t lan;
    if (!jh_firewall_private_lan(network, &lan))
      continue;
    if (opts->network[0]) {
      if (!jh_firewall_covers(requested, lan.address))
        continue;
      lan = requested;
    }
    const bool is_default = !explicit_scope && flag(row, "default");
    if (is_default && !preferred) {
      preferred = true;
      scope->interface_name = NULL;
      ambiguous = false;
    }
    if (preferred && !is_default)
      continue;
    if (!scope->interface_name)
      *scope = (jh_firewall_scope_t){alias, lan};
    else if (_stricmp(scope->interface_name, alias) != 0 ||
             scope->lan.network != lan.network ||
             scope->lan.prefix != lan.prefix)
      ambiguous = true;
  }
  jb_json_tree_destroy(tree);
  if (!scope->interface_name || ambiguous)
    return jh_firewall_error(
        ctx, ambiguous ? "multiple Private OTA LAN candidates were detected; "
                         "pass --interface and --network"
                       : "no active Private RFC1918 network was detected on "
                         "the requested interface");
  return ctx->failure.status == HAL_OK;
}

static const char *rule_name(jh_cli_t *ctx, const char *port) {
  return jh_cli_text(
      ctx, JH_PARTS(jh_span("JaszczurHAL-OTA-Callback-TCP-"), jh_span(port)));
}

static bool exact_rule(jh_cli_t *ctx, jh_firewall_scope_t scope,
                       const char *port) {
  const char *name = jh_powershell_text(ctx, rule_name(ctx, port));
  const char *cidr = jh_firewall_cidr(ctx, scope.lan);
  const uint32_t mask = UINT32_MAX << (32u - scope.lan.prefix);
  const char *network = jh_firewall_ipv4(ctx, scope.lan.network);
  const char *netmask = jh_firewall_ipv4(ctx, mask);
  const char *end = jh_firewall_ipv4(ctx, scope.lan.network | ~mask);
  const char *dotted = jh_powershell_text(
      ctx, jh_cli_text(ctx, JH_PARTS(jh_span(network), jh_span("/"),
                                     jh_span(netmask))));
  const char *range = jh_powershell_text(
      ctx,
      jh_cli_text(ctx, JH_PARTS(jh_span(network), jh_span("-"), jh_span(end))));
  const char *script = jh_cli_text(
      ctx,
      JH_PARTS(jh_span("$name="), jh_span(name), jh_span(";$cidr="),
               jh_span(jh_powershell_text(ctx, cidr)), jh_span(";$alias="),
               jh_span(jh_powershell_text(ctx, scope.interface_name)),
               jh_span(";$port="), jh_span(jh_powershell_text(ctx, port)),
               jh_span(";$netmask="), jh_span(dotted), jh_span(";$range="),
               jh_span(range),
               jh_span(";foreach($store in @('PersistentStore','ActiveStore')){"
                       "$r=@(Get-NetFirewallRule -PolicyStore $store | "
                       "Where-Object Name -eq $name);"
                       "if($r.Count -ne 1){[Console]::Write('false');exit 0};"
                       "$p=$r|Get-NetFirewallPortFilter;"
                       "$a=$r|Get-NetFirewallAddressFilter;"
                       "$i=$r|Get-NetFirewallInterfaceFilter;"
                       "$ok=([string]$r.Enabled -eq 'True' -and "
                       "[string]$r.Direction -eq 'Inbound' "
                       "-and [string]$r.Action -eq 'Allow' -and "
                       "[string]$r.Profile -eq 'Private' "
                       "-and [string]$p.Protocol -eq 'TCP' -and "
                       "@($p.LocalPort).Count -eq 1 "
                       "-and [string]$p.LocalPort -eq $port -and "
                       "@($a.RemoteAddress).Count -eq 1 "
                       "-and @($cidr,$netmask,$range) -contains "
                       "[string]$a.RemoteAddress "
                       "-and @($i.InterfaceAlias).Count -eq 1 -and "
                       "[string]$i.InterfaceAlias -eq $alias);"
                       "if(-not $ok){[Console]::Write('false');exit "
                       "0}};[Console]::Write('true')")));
  uint32_t code;
  const char *text = jh_powershell(ctx, script, &code);
  if (code != 0 || (strcmp(text, "true") != 0 && strcmp(text, "false") != 0))
    return jh_firewall_error(ctx,
                             "Windows Defender Firewall inspection failed");
  return strcmp(text, "true") == 0;
}

static bool port_available(jh_cli_t *ctx, const char *port) {
  const char *script = jh_cli_text(
      ctx,
      JH_PARTS(jh_span("if(@(Get-NetTCPConnection -State Listen -LocalPort "),
               jh_span(port),
               jh_span(" -ErrorAction "
                       "SilentlyContinue).Count){[Console]::Write('busy')}")));
  uint32_t code;
  const char *text = jh_powershell(ctx, script, &code);
  if (code != 0)
    return jh_firewall_error(ctx, "cannot inspect the OTA callback port");
  return strcmp(text, "busy") != 0 ||
         jh_firewall_error(ctx, "the OTA callback TCP port is already in use");
}

static bool apply(jh_cli_t *ctx, jh_firewall_scope_t scope, const char *port) {
  const char *name = jh_powershell_text(ctx, rule_name(ctx, port));
  const char *network =
      jh_powershell_text(ctx, jh_firewall_cidr(ctx, scope.lan));
  const char *alias = jh_powershell_text(ctx, scope.interface_name);
  const char *display = jh_powershell_text(
      ctx, jh_cli_text(ctx, JH_PARTS(jh_span("JaszczurHAL OTA callback TCP "),
                                     jh_span(port))));
  const char *script = jh_cli_text(
      ctx, JH_PARTS(jh_span("$name="), jh_span(name), jh_span(";$display="),
                    jh_span(display), jh_span(";$cidr="), jh_span(network),
                    jh_span(";$alias="), jh_span(alias),
                    jh_span(";$p=@{PolicyStore='PersistentStore';Name=$name;"),
                    jh_span("Description='JaszczurHAL OTA device-to-host "
                            "callback';Enabled='True';"),
                    jh_span("Profile='Private';Direction='Inbound';Action='"
                            "Allow';Protocol='TCP';LocalPort="),
                    jh_span(port),
                    jh_span(";RemoteAddress=$cidr;InterfaceAlias=$alias};"),
                    jh_span("$old=Get-NetFirewallRule -PolicyStore "
                            "PersistentStore -Name $name "
                            "-ErrorAction SilentlyContinue;"),
                    jh_span("if($old){$p.NewDisplayName=$display;Set-"
                            "NetFirewallRule @p|Out-Null}"
                            "else{$p.DisplayName=$display;New-NetFirewallRule "
                            "@p|Out-Null}")));
  uint32_t code;
  const char *text = jh_powershell(ctx, script, &code);
  return code == 0 ||
         jh_cli_error(
             ctx, HAL_EIO, 1,
             JH_PARTS(jh_span("cannot configure Windows Defender Firewall: "),
                      jh_firewall_trim(jh_span(text))));
}

static bool is_administrator(void) {
  SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
  PSID administrators = NULL;
  BOOL member = FALSE;
  if (AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                               DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                               &administrators)) {
    if (!CheckTokenMembership(NULL, administrators, &member))
      member = FALSE;
    (void)FreeSid(administrators);
  }
  return member != FALSE;
}

int jh_firewall_windows(jh_cli_t *ctx, const jh_firewall_options_t *opts) {
  FILE *output = ctx->json ? stderr : stdout;
  const char *backend = "windows-defender";
  jh_firewall_scope_t scope = {0};
  if (!discover(ctx, opts, &scope))
    return 0;
  const char *cidr = jh_firewall_cidr(ctx, scope.lan);
  if (!opts->dry_run && exact_rule(ctx, scope, opts->port)) {
    fprintf(
        output,
        "OTA firewall already allows TCP/%s from %s on %s (Windows Defender "
        "Firewall, Private).\n",
        opts->port, cidr, scope.interface_name);
    jh_firewall_result(ctx, scope, backend, opts->port, "configured");
    return 0;
  }
  if (ctx->failure.status != HAL_OK)
    return 0;
  if (opts->check) {
    (void)jh_firewall_error(
        ctx,
        "OTA firewall rule is missing (Windows Defender Firewall, Private).");
    return 0;
  }
  if (!port_available(ctx, opts->port))
    return 0;
  if (opts->dry_run || !opts->yes)
    fprintf(output,
            "Windows Defender Firewall OTA callback plan:\n  interface: %s\n"
            "  profile:   Private\n  source:    %s\n  port:      TCP/%s\n"
            "  rule:      %s\n  lifetime:  persistent across reboot\n"
            "  elevation: administrator shell required for the change\n",
            scope.interface_name, cidr, opts->port, rule_name(ctx, opts->port));
  if (opts->dry_run) {
    fputs("Dry run: no firewall changes were made.\n", output);
    jh_firewall_result(ctx, scope, backend, opts->port, "dry-run");
    return 0;
  }
  /* As on Linux: refuse before asking when the change cannot be applied. */
  if (!is_administrator()) {
    (void)jh_cli_require(
        ctx, HAL_EPERM, 2,
        "administrator access is required to update Windows Defender "
        "Firewall; re-run this command from an elevated PowerShell window");
    return 0;
  }
  if (!opts->yes &&
      !jh_host_confirm(
          ctx, "Allow this Private-LAN-scoped OTA callback rule? [y/N] ")) {
    if (ctx->failure.status == HAL_OK) {
      fputs(
          "OTA firewall setup skipped. Re-run this helper before using OTA.\n",
          output);
      jh_firewall_result(ctx, scope, backend, opts->port, "skipped");
    }
    return 0;
  }
  if (apply(ctx, scope, opts->port)) {
    if (exact_rule(ctx, scope, opts->port)) {
      fprintf(output,
              "Configured persistent OTA callback access: TCP/%s from %s on %s "
              "(Windows Defender Firewall, Private).\n",
              opts->port, cidr, scope.interface_name);
      jh_firewall_result(ctx, scope, backend, opts->port, "applied");
    } else
      (void)jh_firewall_error(
          ctx, "the Windows Defender Firewall rule could not be verified");
  }
  return 0;
}
#else
typedef int jh_firewall_windows_not_used_on_posix;
#endif
