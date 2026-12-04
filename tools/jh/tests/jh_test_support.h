#ifndef JH_TEST_SUPPORT_H
#define JH_TEST_SUPPORT_H

/* Checks and the serial port fixture shared by the C tests of jh. Each test
 * executable links its own copy, so the failure count and the fixture ports
 * belong to that test. C11. */
#include <jb/serial.h>
#include <stdbool.h>
#include <stddef.h>

/* Count a failure and print description when condition is false. Returns
 * condition. */
bool expect(bool condition, const char *description);
/* Count a failure and print both texts when actual differs from wanted.
 * Returns whether they are equal. */
bool expect_text(const char *actual, const char *wanted,
                 const char *description);
/* Print the number of failures, if any, and return the exit status of the
 * test: 0 when every check held, 1 otherwise. */
int expect_exit_status(void);

/* Make fixture_visit report the count ports of ports, borrowed until the next
 * call; count 0 reports none and ports may then be NULL. */
void fixture_ports(const jb_serial_port_info_t *ports, size_t count);
/* A jb_serial_visit replacement for jh_serial_source_t: visits the fixture
 * ports in order and stops at the first status other than HAL_OK. */
hal_status_t fixture_visit(jb_serial_port_fn visit, void *context);

#endif
