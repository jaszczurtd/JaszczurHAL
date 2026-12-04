/* Checks and the serial port fixture shared by the C tests of jh. */
#include "jh_test_support.h"
#include <stdio.h>
#include <string.h>

static unsigned failures;
/* The ports jb_serial_visit would report. */
static const jb_serial_port_info_t *visit_ports;
static size_t visit_count;

bool expect(bool condition, const char *description) {
  if (!condition) {
    fprintf(stderr, "FAIL: %s\n", description);
    ++failures;
  }
  return condition;
}

bool expect_text(const char *actual, const char *wanted,
                 const char *description) {
  const bool same = strcmp(actual, wanted) == 0;
  if (!same) {
    fprintf(stderr, "FAIL: %s\n  got:    %s\n  wanted: %s\n", description,
            actual, wanted);
    ++failures;
  }
  return same;
}

int expect_exit_status(void) {
  if (failures != 0)
    fprintf(stderr, "%u failures\n", failures);
  return failures != 0;
}

void fixture_ports(const jb_serial_port_info_t *ports, size_t count) {
  visit_ports = ports;
  visit_count = count;
}

hal_status_t fixture_visit(jb_serial_port_fn visit, void *context) {
  for (size_t i = 0; i < visit_count; ++i) {
    const hal_status_t status = visit(context, &visit_ports[i]);
    if (status != HAL_OK)
      return status;
  }
  return HAL_OK;
}
