#ifndef JH_VERIFY_MATCH_H
#define JH_VERIFY_MATCH_H
/** @file jh_verify_match.h
 * Report lines of hardware fixtures matched as bytes, as re.fullmatch() with
 * a bytes pattern: \d and \w are ASCII and the pattern must cover the whole
 * line. C11. */
#include <jb/json.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Match pattern against all of subject. matched tells whether it matched;
 * then groups[i] holds capture group i + 1, or {NULL, 0} for a group that
 * took no part. count must equal the number of groups of pattern.
 * PCRE2 allocates through jb_heap_allocator(). HAL_EINVAL for an invalid
 * pattern or a wrong count, HAL_ENOMEM when an allocation fails, HAL_EIO for
 * another match error. */
hal_status_t jh_verify_fullmatch(const char *pattern, jb_json_span_t subject,
                                 jb_json_span_t *groups, size_t count,
                                 bool *matched);

/** Parse each of count groups as an optionally negative decimal integer, as
 * int() of a "-?\d+" capture. HAL_EINVAL for another text and HAL_EOVERFLOW
 * outside int64_t. */
hal_status_t jh_verify_integers(const jb_json_span_t *groups, size_t count,
                                int64_t *values);

/** One kind of report line: its pattern, the number of its capture groups
 * and the groups first .. first + numbers - 1 that hold integers. */
typedef struct {
  const char *pattern;
  size_t groups, first, numbers;
} jh_verify_report_t;

/** jh_verify_fullmatch of line against report, then jh_verify_integers of
 * its number groups into values. groups holds report->groups spans. A
 * number outside int64_t leaves matched false, as a line that does not
 * match. */
hal_status_t jh_verify_match_report(const jh_verify_report_t *report,
                                    jb_json_span_t line, jb_json_span_t *groups,
                                    int64_t *values, bool *matched);

#ifdef __cplusplus
}
#endif

#endif
