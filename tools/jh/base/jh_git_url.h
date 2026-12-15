#ifndef JH_GIT_URL_H
#define JH_GIT_URL_H

#include <jb/string.h>

/* Git treats a relative submodule URL as a child of the parent repository
 * path, including the repository name. Other URLs are copied unchanged. */
hal_status_t jh_git_relative_url(const char *repository, const char *url,
                                 jb_string_t *out);

#endif
