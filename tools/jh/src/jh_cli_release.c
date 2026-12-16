#include "jh_host_tools.h"
#include <jb/file.h>
#include <jb/unicode.h>
#include <jb/utf8.h>
#include <string.h>

/* Preserve the single version=<value> line rule, including text checkouts
 * with CRLF line endings. */
static jb_json_span_t version_value(jb_json_span_t contents) {
  const jb_json_span_t prefix = jh_span("version=");
  if (contents.length <= prefix.length ||
      memcmp(contents.data, prefix.data, prefix.length) != 0)
    return jh_span("");
  contents.data += prefix.length;
  contents.length -= prefix.length;
  if (contents.data[contents.length - 1] == '\n')
    --contents.length;
  if (contents.length != 0 && contents.data[contents.length - 1] == '\r')
    --contents.length;
  for (size_t offset = 0; offset < contents.length;) {
    uint32_t scalar = 0;
    size_t width = 0;
    jb_unicode_properties_t properties;
    if (jb_utf8_decode(contents.data + offset, contents.length - offset,
                       &scalar, &width) != HAL_OK ||
        scalar == 0 || jb_unicode_properties(scalar, &properties) != HAL_OK ||
        properties.whitespace)
      return jh_span("");
    offset += width;
  }
  return contents;
}

static void check_sbom_version(jh_cli_t *ctx, const char *root,
                               jb_json_span_t version) {
  const char *path = jh_cli_path(ctx, "security/sbom.cdx.json", root, false);
  if (ctx->failure.status != HAL_OK)
    return;
  jb_json_tree_t *tree = NULL;
  jb_json_tree_view_t sbom = {0};
  const hal_status_t status = jh_check_load_object(path, jh_cli_limit(ctx),
                                                   &tree, &sbom, &ctx->failure);
  /* Configuration errors in a release file fail the check, like a mismatch. */
  if (status == HAL_ECONFIG)
    ctx->failure.exit_code = 1;
  if (jh_cli_ok(ctx, status)) {
    const jb_json_tree_view_t component =
        jh_json_field(jh_json_field(sbom, "metadata"), "component");
    jb_json_span_t found = {0};
    if (jh_cli_require(
            ctx,
            jh_json_string(jh_json_field(component, "version"), &found)
                ? HAL_OK
                : HAL_ECONFIG,
            1, "security/sbom.cdx.json has no project version") &&
        !jh_span_equal(version, found))
      (void)jh_cli_error(ctx, HAL_ECONFIG, 1,
                         JH_PARTS(jh_span("security/sbom.cdx.json version "),
                                  jh_cli_repr(ctx, found),
                                  jh_span(" does not match VERSION "),
                                  jh_cli_repr(ctx, version)));
  }
  jb_json_tree_destroy(tree);
}

static const char *release_commit(jh_cli_t *ctx, const char *git,
                                  const char *root, const char *ref, bool tag) {
  const char *expression =
      jh_cli_text(ctx, JH_PARTS(jh_span(tag ? "refs/tags/" : ""), jh_span(ref),
                                jh_span("^{commit}")));
  if (ctx->failure.status != HAL_OK)
    return NULL;
  const char *const args[] = {"rev-parse", "--verify", "--end-of-options",
                              expression, NULL};
  uint32_t code = 0;
  const char *output = jh_host_output(ctx, git, root, args, 0, &code);
  if (code != 0) {
    (void)jh_cli_error(ctx, HAL_ECONFIG, 1,
                       JH_PARTS(jh_span(tag ? "tag " : "release ref "),
                                jh_cli_repr(ctx, jh_span(ref)),
                                jh_span(tag ? " is not present in the checkout"
                                            : " is not present")));
    return NULL;
  }
  return jh_cli_text(
      ctx, JH_PARTS(((jb_json_span_t){output, strcspn(output, "\r\n")})));
}

static void check_release_tag(jh_cli_t *ctx, const char *root,
                              jb_json_span_t version) {
  const char *tag = ctx->args.values[opt_tag];
  const char *ref = ctx->args.values[opt_release_ref];
  const bool has_tag = tag != NULL && tag[0] != '\0';
  const bool has_ref = ref != NULL && ref[0] != '\0';
  if (!jh_cli_require(ctx, has_tag == has_ref ? HAL_OK : HAL_EINVAL, 1,
                      "--tag and --release-ref must be supplied together") ||
      !has_tag)
    return;
  if (!jh_span_equal(jh_span(tag), version)) {
    (void)jh_cli_error(ctx, HAL_ECONFIG, 1,
                       JH_PARTS(jh_span("tag "), jh_cli_repr(ctx, jh_span(tag)),
                                jh_span(" does not match VERSION "),
                                jh_cli_repr(ctx, version)));
    return;
  }
  const char *git = jh_host_program(ctx, "git");
  if (!jh_cli_require(ctx, git != NULL ? HAL_OK : HAL_ENOENT, 1,
                      "Git is required to verify release ancestry") ||
      !jh_cli_install_cancellation(ctx))
    return;
  const char *tag_commit = release_commit(ctx, git, root, tag, true);
  if (tag_commit == NULL || ctx->failure.status != HAL_OK)
    return;
  const char *branch_commit = release_commit(ctx, git, root, ref, false);
  if (branch_commit == NULL || ctx->failure.status != HAL_OK)
    return;
  const char *const args[] = {"merge-base", "--is-ancestor", tag_commit,
                              branch_commit, NULL};
  uint32_t code = 0;
  (void)jh_host_output(ctx, git, root, args, 0, &code);
  if (code != 0)
    (void)jh_cli_error(ctx, HAL_ECONFIG, 1,
                       JH_PARTS(jh_span("tag "), jh_cli_repr(ctx, jh_span(tag)),
                                jh_span(" is not an ancestor of release ref "),
                                jh_cli_repr(ctx, jh_span(ref))));
}

int jh_cli_release(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_root, "release check requires --root"))
    return 0;
  const char *root = jh_cli_checkout(ctx);
  const char *path = jh_cli_path(ctx, "VERSION", root, false);
  jb_file_data_t contents = {0};
  if (ctx->failure.status == HAL_OK &&
      jh_cli_require(ctx, jb_file_read(path, 4096, &contents), 1,
                     "cannot read VERSION")) {
    const jb_json_span_t version = version_value(
        (jb_json_span_t){(const char *)contents.data, contents.length});
    if (jh_cli_require(ctx, version.length != 0 ? HAL_OK : HAL_ECONFIG, 1,
                       "VERSION must contain exactly version=<value>"))
      check_sbom_version(ctx, root, version);
    if (ctx->failure.status == HAL_OK)
      check_release_tag(ctx, root, version);
    if (ctx->failure.status == HAL_OK && ctx->json) {
      jh_result_begin(ctx, 6 * version.length + 256, 8);
      jh_result_text(ctx, "command", "release.check");
      jh_result_text(ctx, "status", "HAL_OK");
      jh_result_text(ctx, "version", jh_cli_text(ctx, JH_PARTS(version)));
      (void)jh_result_finish(ctx);
    } else if (ctx->failure.status == HAL_OK)
      (void)jh_cli_stdout(
          ctx, jh_cli_join(
                   ctx, JH_PARTS(jh_span("Release metadata is consistent for "),
                                 version, jh_span(".\n"))));
  }
  jb_file_release(&contents);
  return 0;
}
