/* Drive the real archive installer against two local HTTPS servers. The
 * router counts requests so the final file alone cannot hide a bad retry. */
#include "https_fixture.h"
#include <jb/file.h>
#include <jb/filesystem.h>
#include <jb/process.h>
#include <stdio.h>
#include <string.h>

typedef struct {
  const char *jh, *root, *work, *sha;
  hf_server_t *crl, *router;
  hf_tls_t *good, *failed;
} fixture_t;

static bool serve_crl(hf_server_t *server) {
  jb_file_data_t data = {0};
  if (jb_file_read("root.crl", 1u << 20, &data) != HAL_OK)
    return false;
  const bool ready = hf_http_set(server, "/root.crl", data.data, data.length);
  jb_file_release(&data);
  return ready;
}

static bool start(fixture_t *f, const char *openssl) {
  static char diagnostics[4096];
  static char good[4096], failed[4096];
  size_t required = 0;
  if (jb_fs_path_join(f->work, "good", good, sizeof good, &required) !=
          HAL_OK ||
      jb_fs_path_join(f->work, "failed", failed, sizeof failed, &required) !=
          HAL_OK)
    return false;
  f->crl = hf_http_start();
  f->router = hf_router_start();
  if (!f->crl || !f->router)
    return false;
  const uint16_t port = hf_server_port(f->crl);
  if (hf_pki_create(openssl, f->work, port, port, diagnostics,
                    sizeof diagnostics) == HAL_OK &&
      serve_crl(f->crl)) {
    f->good = hf_tls_start(openssl, good, "../leaf.pem", "../leaf.key", NULL,
                           diagnostics, sizeof diagnostics);
    f->failed = hf_tls_start(openssl, failed, "../leaf.pem", "../leaf.key",
                             NULL, diagnostics, sizeof diagnostics);
    if (f->good && f->failed)
      return true;
  }
  fprintf(stderr, "Cannot start local TLS fixture: %s\n", diagnostics);
  return false;
}

static hal_status_t report(void *context, jb_process_stream_t stream,
                           const unsigned char *data, size_t length) {
  (void)context;
  (void)stream;
  return fwrite(data, 1, length, stderr) == length ? HAL_OK : HAL_EIO;
}

static bool transfer(fixture_t *f, const char *name, bool recovers,
                     unsigned attempts) {
  const hf_action_t fail = {HF_FORWARD, hf_tls_port(f->failed), 0};
  const hf_action_t ok = {HF_FORWARD, hf_tls_port(f->good), 0};
  const uint32_t before = hf_server_connections(f->router);
  hf_router_plan(f->router, &fail, 1, recovers ? ok : fail);
  char url[128];
  (void)snprintf(url, sizeof url, "https://localhost:%u/%s.zip",
                 (unsigned)hf_server_port(f->router), name);
  const char *args[] = {"components",
                        "install-archive",
                        "--root",
                        f->root,
                        "--component-dir",
                        name,
                        "--url",
                        url,
                        "--sha256",
                        f->sha,
                        "--name",
                        "payload.txt",
                        "--stamp",
                        "release",
                        "--ca-file",
                        "root.pem",
                        NULL};
  const jb_process_options_t options = {.executable = f->jh,
                                        .arguments = args,
                                        .working_directory = f->work,
                                        .output = report,
                                        .timeout_ms = 45000};
  jb_process_result_t result = {0};
  const hal_status_t rc = jb_process_run(&options, &result);
  const uint32_t count = hf_server_connections(f->router) - before;
  if (rc != HAL_OK || !result.exited || result.term_signal ||
      result.exit_code != (recovers ? 0u : 3u) || count != attempts) {
    fprintf(stderr, "%s: status %d, exit %u, %u instead of %u attempts\n", name,
            (int)rc, (unsigned)result.exit_code, (unsigned)count, attempts);
    return false;
  }
  return true;
}

/* The fixture ZIPs are small and unencrypted. Clear the Unix mode in each
 * central header. An otherwise uncreatable Windows name must match in both
 * the local and central headers before testing the explicit exclusion. */
static int zip_fixture(const char *path) {
  static const char placeholder[] = "!invalid!.cfg";
  jb_file_data_t zip = {0};
  if (jb_file_read(path, 1u << 20, &zip) != HAL_OK)
    return 1;
  bool found = false, changed = false;
  for (size_t i = 0; i + sizeof placeholder - 1 <= zip.length; ++i) {
    unsigned char *p = zip.data + i;
    if (i + 46 <= zip.length && memcmp(p, "PK\x01\x02", 4) == 0) {
      p[5] = 0;
      memset(p + 38, 0, 4);
      found = true;
    }
    if (memcmp(p, placeholder, sizeof placeholder - 1) == 0)
      p[0] = p[8] = '?';
  }
  const bool ok = found && jb_file_write_atomic(path, zip.data, zip.length,
                                                false, &changed) == HAL_OK;
  jb_file_release(&zip);
  return ok && changed ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "zip") == 0)
    return zip_fixture(argv[2]);
  if (argc != 6 || !hf_init())
    return 1;
  fixture_t f = {
      .jh = argv[1], .root = argv[2], .work = argv[3], .sha = argv[4]};
  const bool ok = start(&f, argv[5]) && transfer(&f, "short", true, 2) &&
                  transfer(&f, "busy", true, 2) &&
                  transfer(&f, "missing", false, 1) &&
                  transfer(&f, "exhausted", false, 4);
  hf_tls_stop(&f.good);
  hf_tls_stop(&f.failed);
  hf_server_stop(&f.router);
  hf_server_stop(&f.crl);
  hf_shutdown();
  return ok ? 0 : 1;
}
