#ifndef JH_COMPONENT_ARCHIVE_H
#define JH_COMPONENT_ARCHIVE_H

#include "jh_cli_internal.h"

/* Original HAL layout, also used for private --dir installations. A bare
 * name must be unique. A path is relative to directory with '/' separators.
 * NULL selects the directory itself. exclusions is NULL or a NULL-terminated
 * array of archive member names. stamp is optional, as is a custom CA file. */
typedef struct {
  const char *root, *directory, *name, *url, *sha256, *stamp;
  const char *const *exclusions;
  bool check;
  const char *ca_file;
  /* Optional read-only check, also run before publishing a new tree. */
  bool (*verify)(void *context, const char *path);
  void *context;
} jh_component_archive_t;

/* Check or create metadata in tree. On success path names the final
 * location in spec->directory, even while tree is private staging.
 * A NULL url checks only the manifest (jh components check-manifest). */
hal_status_t jh_component_manifest(jh_cli_t *ctx,
                                   const jh_component_archive_t *spec,
                                   const char *tree, bool write,
                                   const char **path);

/* Hash a regular file. If copy is set, store the exact bytes hashed in
 * private staging so extraction never has to reopen the input. */
hal_status_t jh_component_digest(const char *file, const char *copy,
                                 uint64_t limit, char hex[65]);

#ifdef JH_WITH_INSTALLER
/* Return the selected path, owned by ctx, or NULL with ctx->failure set.
 * A successful write sets changed only when it replaced the tree. */
const char *jh_component_archive(jh_cli_t *ctx,
                                 const jh_component_archive_t *spec,
                                 bool *changed);
#endif

#endif
