#include "jh_verify_match.h"
#include <jb/allocator.h>
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

static void *regex_allocate(PCRE2_SIZE size, void *context) {
  const jb_allocator_t *heap = context;
  return size != 0 ? heap->allocate(heap->context, size) : NULL;
}

static void regex_release(void *data, void *context) {
  const jb_allocator_t *heap = context;
  if (data != NULL)
    heap->release(heap->context, data);
}

static hal_status_t compile(const char *pattern, pcre2_general_context *general,
                            size_t count, pcre2_code **code) {
  pcre2_compile_context *context = pcre2_compile_context_create(general);
  if (context == NULL)
    return HAL_ENOMEM;
  int error = 0;
  PCRE2_SIZE offset = 0;
  *code = pcre2_compile((PCRE2_SPTR)pattern, PCRE2_ZERO_TERMINATED, 0, &error,
                        &offset, context);
  pcre2_compile_context_free(context);
  if (*code == NULL)
    return error == PCRE2_ERROR_HEAP_FAILED ? HAL_ENOMEM : HAL_EINVAL;
  uint32_t captures = 0;
  return pcre2_pattern_info(*code, PCRE2_INFO_CAPTURECOUNT, &captures) == 0 &&
                 captures == count
             ? HAL_OK
             : HAL_EINVAL;
}

static hal_status_t match(const pcre2_code *code, pcre2_match_data *data,
                          jb_json_span_t subject, jb_json_span_t *groups,
                          size_t count, bool *matched) {
  const int result = pcre2_match(
      code, (PCRE2_SPTR)(subject.data != NULL ? subject.data : ""),
      subject.length, 0, PCRE2_ANCHORED | PCRE2_ENDANCHORED, data, NULL);
  if (result == PCRE2_ERROR_NOMATCH)
    return HAL_OK;
  if (result <= 0)
    return result == PCRE2_ERROR_NOMEMORY ? HAL_ENOMEM : HAL_EIO;
  const PCRE2_SIZE *vector = pcre2_get_ovector_pointer(data);
  for (size_t i = 0; i < count; ++i) {
    const PCRE2_SIZE begin = vector[2 * (i + 1)];
    const PCRE2_SIZE end = vector[2 * (i + 1) + 1];
    groups[i] = begin == PCRE2_UNSET
                    ? (jb_json_span_t){NULL, 0}
                    : (jb_json_span_t){subject.data + begin, end - begin};
  }
  *matched = true;
  return HAL_OK;
}

hal_status_t jh_verify_fullmatch(const char *pattern, jb_json_span_t subject,
                                 jb_json_span_t *groups, size_t count,
                                 bool *matched) {
  *matched = false;
  jb_allocator_t heap = *jb_heap_allocator();
  pcre2_general_context *general =
      pcre2_general_context_create(regex_allocate, regex_release, &heap);
  if (general == NULL)
    return HAL_ENOMEM;
  pcre2_code *code = NULL;
  pcre2_match_data *data = NULL;
  hal_status_t status = compile(pattern, general, count, &code);
  if (status == HAL_OK) {
    data = pcre2_match_data_create_from_pattern(code, general);
    status = data != NULL ? match(code, data, subject, groups, count, matched)
                          : HAL_ENOMEM;
  }
  pcre2_match_data_free(data);
  pcre2_code_free(code);
  pcre2_general_context_free(general);
  return status;
}

static hal_status_t parse_integer(jb_json_span_t text, int64_t *value) {
  size_t i = text.length != 0 && text.data[0] == '-' ? 1u : 0u;
  const bool negative = i == 1u;
  if (i == text.length)
    return HAL_EINVAL;
  /* Accumulate as a negative number so INT64_MIN stays in range. */
  int64_t result = 0;
  for (; i < text.length; ++i) {
    const char digit = text.data[i];
    if (digit < '0' || digit > '9')
      return HAL_EINVAL;
    if (result < (INT64_MIN + (digit - '0')) / 10)
      return HAL_EOVERFLOW;
    result = result * 10 - (digit - '0');
  }
  if (!negative && result == INT64_MIN)
    return HAL_EOVERFLOW;
  *value = negative ? result : -result;
  return HAL_OK;
}

hal_status_t jh_verify_integers(const jb_json_span_t *groups, size_t count,
                                int64_t *values) {
  for (size_t i = 0; i < count; ++i) {
    const hal_status_t status = parse_integer(groups[i], &values[i]);
    if (status != HAL_OK)
      return status;
  }
  return HAL_OK;
}

hal_status_t jh_verify_match_report(const jh_verify_report_t *report,
                                    jb_json_span_t line, jb_json_span_t *groups,
                                    int64_t *values, bool *matched) {
  hal_status_t status = jh_verify_fullmatch(report->pattern, line, groups,
                                            report->groups, matched);
  if (status == HAL_OK && *matched)
    status =
        jh_verify_integers(groups + report->first, report->numbers, values);
  if (status != HAL_EOVERFLOW)
    return status;
  *matched = false;
  return HAL_OK;
}
