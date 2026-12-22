/* Only the failure harness compiles the Defender backend here. No PowerShell
 * command or administrator request can reach the machine running the test. */
#include "jh_firewall.h"

static bool elevated, busy_port;
static unsigned inspections, updates, prompts, port_queries;

static BOOL test_membership(HANDLE token, PSID sid, PBOOL member) {
  expect(!token && sid, "membership of the current process");
  *member = elevated ? TRUE : FALSE;
  return TRUE;
}

static bool decline_rule(jh_cli_t *ctx, const char *prompt) {
  (void)ctx;
  expect(strstr(prompt, "[y/N]") != NULL, "decline firewall by default");
  ++prompts;
  return false;
}

static const char *firewall_reply(jh_cli_t *ctx, const char *script,
                                  uint32_t *code) {
  *code = 0;
  if (strstr(script, "Get-NetRoute"))
    return "[{\"alias\":\"VPN\",\"address\":\"10.0.0.8\",\"prefix\":24,"
           "\"private\":true,\"up\":true,\"preferred\":true,\"default\":false},"
           "{\"alias\":\"Wi-Fi\",\"address\":\"192.168.2.7\",\"prefix\":24,"
           "\"private\":true,\"up\":true,\"preferred\":true,\"default\":true}]";
  if (strstr(script, "Get-NetTCPConnection -State Listen -LocalPort 8266")) {
    ++port_queries;
    return busy_port ? "busy" : "";
  }
  expect(strstr(script, jh_powershell_text(ctx, "192.168.2.0/24")) &&
             strstr(script, jh_powershell_text(ctx, "Wi-Fi")),
         "scope the callback to the private default route");
  if (strstr(script, "Get-NetFirewallAddressFilter")) {
    ++inspections;
    expect(strstr(script, "PersistentStore','ActiveStore") &&
               strstr(script,
                      jh_powershell_text(ctx, "192.168.2.0/255.255.255.0")) &&
               strstr(script,
                      jh_powershell_text(ctx, "192.168.2.0-192.168.2.255")) &&
               strstr(script, "@($cidr,$netmask,$range) -contains"),
           "inspect both stores and all three address representations");
    return updates ? "true" : "false";
  }
  ++updates;
  expect(strstr(script, "New-NetFirewallRule") &&
             strstr(script, "Set-NetFirewallRule") &&
             strstr(script,
                    "Profile='Private';Direction='Inbound';Action='Allow';") &&
             strstr(script, "Protocol='TCP';LocalPort=8266;RemoteAddress=$cidr;"
                            "InterfaceAlias=$alias"),
         "apply a persistent private TCP callback rule");
  return "";
}

#define CheckTokenMembership test_membership
#define jh_powershell firewall_reply
#define jh_host_confirm decline_rule
#include "../src/jh_firewall_windows.c"
#undef jh_host_confirm
#undef jh_powershell
#undef CheckTokenMembership

static void check_windows_firewall(void) {
  const char *check[] = {"jh", "ota", "firewall", "--check"};
  const char *apply_args[] = {
      "jh",    "ota",       "firewall",       "--interface",
      "Wi-Fi", "--network", "192.168.2.0/24", "--yes"};
  expect(run(COUNTOF(check), check, false) == 1 && inspections == 1 && !updates,
         "check the default route without changing the firewall");
  expect(run(COUNTOF(apply_args), apply_args, false) == 2 && !updates,
         "refuse firewall changes without administrator rights");
  elevated = true;
  apply_args[7] = "--dry-run";
  expect(run(COUNTOF(apply_args), apply_args, false) == 0 && inspections == 2 &&
             !updates && !prompts,
         "a dry run neither inspects rules nor asks for consent");
  expect(run(COUNTOF(apply_args) - 1, apply_args, false) == 0 && prompts == 1 &&
             !updates,
         "declining a rule leaves it unchanged");
  apply_args[7] = "--yes";
  busy_port = true;
  expect(run(COUNTOF(apply_args), apply_args, false) == 1 && !updates,
         "do not expose an existing TCP listener");
  busy_port = false;
  expect(run(COUNTOF(apply_args), apply_args, false) == 0 && updates == 1,
         "install and verify the private rule");
  const unsigned before = port_queries;
  expect(run(COUNTOF(apply_args), apply_args, false) == 0 && updates == 1 &&
             port_queries == before && inspections == 7,
         "a matching rule requires only discovery and inspection");
}
