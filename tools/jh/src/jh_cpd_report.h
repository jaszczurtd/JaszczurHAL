#ifndef JH_CPD_REPORT_H
#define JH_CPD_REPORT_H

#include "jh_cli_internal.h"
#include "jh_esp_internal.h"

typedef struct {
  const char *path;
  size_t tokens;
} cpd_file_t;

typedef struct {
  size_t file, line, begin, end;
} cpd_location_t;

typedef struct {
  size_t tokens, first, count;
} cpd_group_t;

typedef struct {
  jb_vector_t files, groups, locations;
} cpd_report_t;

bool jh_cpd_read_report(jh_esp_t *e, const char *path, cpd_report_t *report);
bool jh_cpd_scan_report(jh_esp_t *e, const char *pmd, const char *source_list,
                        const char *report, const char *language,
                        size_t minimum);
int jh_cli_cpd_gate(jh_cli_t *ctx);

#endif
