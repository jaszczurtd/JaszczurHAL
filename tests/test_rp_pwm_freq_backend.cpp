/* The RP frequency PWM backend on simulated slices: creation as before,
 * frequency changes by period or by divider, duty scaling after a change, the
 * pairing of the two buffered register writes, two channels on one slice and
 * the output inversion of each channel. */
#include "hal/gpio/hal_pwm_freq.h"
#include "hal/gpio/hal_pwm_freq_internal.h"
#include "hal_sync_host.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "rp_pwm_fake.h"
#include "utils/unity.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

extern "C" void hal_derr_limited(const char *, const char *, ...) {}

extern "C" void hal_assert_fail(const char *msg) {
  fprintf(stderr, "unexpected HAL assertion: %s\n", msg);
  abort();
}

namespace {

constexpr uint32_t kClockHz = 150000000u;
constexpr uint8_t kPin = 9u;  /* slice 4, channel B */
constexpr uint8_t kPeer = 8u; /* slice 4, channel A */
constexpr unsigned kSlice = 4u;
constexpr uint32_t kResolution = 2047u;

hal_pwm_freq_channel_t s_channel;

rp_pwm_fake::Slice &slice() { return rp_pwm_fake::slice(kSlice); }

/* Lets the simulated counter wrap so that pending registers become active. */
void run_one_period() {
  rp_pwm_fake::set_counter_step(kSlice, 1024u);
  const uint32_t wraps = slice().wraps;
  for (int i = 0; i < 200 && slice().wraps == wraps; ++i) {
    (void)pwm_get_counter(kSlice);
  }
  rp_pwm_fake::set_counter_step(kSlice, 1u);
}

hal_status_t s_race_status;

void retune_in_the_race(void) {
  s_race_status = hal_pwm_freq_set_frequency(s_channel, 400u);
}

} // namespace

void setUp(void) {
  rp_pwm_fake::reset(kClockHz);
  s_channel = hal_pwm_freq_create(kPin, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(s_channel);
}

void tearDown(void) {
  hal_pwm_freq_destroy(s_channel);
  s_channel = nullptr;
}

/* The 200 Hz configuration an existing application gets must not move. */
static void test_create_and_write_keep_the_known_200hz_registers(void) {
  TEST_ASSERT_EQUAL_UINT32(2931u, slice().div16);
  TEST_ASSERT_EQUAL_UINT16(4093u, slice().top);
  TEST_ASSERT_FALSE(slice().enabled);
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPin));
  TEST_ASSERT_EQUAL_UINT32(4999798u, hal_pwm_freq_get_period_ns(s_channel));

  hal_pwm_freq_write(s_channel, 1000);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_TRUE(rp_pwm_fake::pin_is_pwm(kPin));
  TEST_ASSERT_EQUAL_UINT16(2000u, slice().pending_cc[1]);
  hal_pwm_freq_write(s_channel, (int)kResolution);
  TEST_ASSERT_EQUAL_UINT16(4094u, slice().pending_cc[1]);
  hal_pwm_freq_write(s_channel, -5);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[1]);
}

static void test_doubling_the_frequency_changes_the_period_only(void) {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
  TEST_ASSERT_EQUAL_UINT32(0u, slice().div_writes);
  TEST_ASSERT_EQUAL_UINT32(2931u, slice().div16);
  TEST_ASSERT_EQUAL_UINT16(2046u, slice().pending_top);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[1]);
  /* Until the wrap the running period keeps the old pair. */
  TEST_ASSERT_EQUAL_UINT16(4093u, slice().top);
  TEST_ASSERT_EQUAL_UINT16(2000u, slice().cc[1]);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_EQUAL_UINT32(2499899u, hal_pwm_freq_get_period_ns(s_channel));

  hal_pwm_freq_write(s_channel, 500);
  TEST_ASSERT_EQUAL_UINT16(500u, slice().pending_cc[1]);
  hal_pwm_freq_write(s_channel, (int)kResolution);
  TEST_ASSERT_EQUAL_UINT16(2047u, slice().pending_cc[1]);
}

static void test_period_and_duty_are_written_inside_one_counter_period(void) {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();
  /* Two counts before the wrap: the pair would straddle it. */
  slice().counter = 4092u;
  rp_pwm_fake::set_counter_step(kSlice, 1u);
  const uint32_t wraps = slice().wraps;

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
  TEST_ASSERT_EQUAL_UINT32(wraps + 1u, slice().wraps);
  TEST_ASSERT_TRUE(slice().counter_at_top_write < 16u);
  TEST_ASSERT_EQUAL_UINT32(0u, slice().wraps_between_top_and_cc);
  TEST_ASSERT_TRUE(slice().irq_masked_at_top_write);
  TEST_ASSERT_TRUE(slice().irq_masked_at_cc_write);
  TEST_ASSERT_FALSE(rp_pwm_fake::interrupts_masked());
}

static void test_change_far_from_the_wrap_does_not_wait(void) {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();
  slice().counter = 100u;
  const uint32_t wraps = slice().wraps;

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
  TEST_ASSERT_EQUAL_UINT32(wraps, slice().wraps);
  TEST_ASSERT_UINT16_WITHIN(2u, 101u, slice().counter_at_top_write);
}

static void test_frequency_outside_the_period_range_changes_the_divider(void) {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 600u));
  TEST_ASSERT_EQUAL_UINT32(1u, slice().div_writes);
  TEST_ASSERT_EQUAL_UINT32(1954u, slice().div16);
  TEST_ASSERT_TRUE(slice().irq_masked_at_div_write);
  TEST_ASSERT_EQUAL_UINT16(2046u, slice().pending_top);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[1]);
  TEST_ASSERT_EQUAL_UINT32(1666599u, hal_pwm_freq_get_period_ns(s_channel));
  TEST_ASSERT_FALSE(rp_pwm_fake::interrupts_masked());
}

/* 600 -> 400 Hz keeps the divider; the period is then 1.5 x the resolution
 * and the duty is scaled by a ratio instead of a shift. */
static void test_duty_ratio_survives_a_period_that_is_no_power_of_two(void) {
  hal_pwm_freq_write(s_channel, 1000);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 600u));
  run_one_period();

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
  TEST_ASSERT_EQUAL_UINT32(1u, slice().div_writes);
  TEST_ASSERT_EQUAL_UINT16(3070u, slice().pending_top);
  TEST_ASSERT_EQUAL_UINT16(1500u, slice().pending_cc[1]);

  hal_pwm_freq_write(s_channel, (int)kResolution);
  TEST_ASSERT_EQUAL_UINT16(3071u, slice().pending_cc[1]);
  hal_pwm_freq_write(s_channel, 1);
  TEST_ASSERT_EQUAL_UINT16(2u, slice().pending_cc[1]);
  hal_pwm_freq_write(s_channel, 0);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[1]);

  /* Back to 200 Hz from the 600 Hz divider: 3 x resolution, a ratio again. */
  hal_pwm_freq_write(s_channel, 1000);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 200u));
  TEST_ASSERT_EQUAL_UINT16(6140u, slice().pending_top);
  TEST_ASSERT_EQUAL_UINT16(3000u, slice().pending_cc[1]);
}

static void test_channel_not_started_only_takes_the_new_period(void) {
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
  TEST_ASSERT_FALSE(slice().enabled);
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPin));
  TEST_ASSERT_EQUAL_UINT16(2046u, slice().top);

  hal_pwm_freq_write(s_channel, 1000);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[1]);
}

static void test_same_frequency_touches_no_register(void) {
  hal_pwm_freq_write(s_channel, 1000);
  const uint32_t top_writes = slice().top_writes;
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 200u));
  TEST_ASSERT_EQUAL_UINT32(top_writes, slice().top_writes);
  TEST_ASSERT_EQUAL_UINT32(0u, slice().div_writes);
}

static void test_second_channel_of_the_slice_blocks_the_change(void) {
  hal_pwm_freq_write(s_channel, 1000);
  hal_pwm_freq_channel_t sibling =
      hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(sibling);
  const uint32_t top_writes = slice().top_writes;
  const uint16_t level = slice().pending_cc[1];

  const hal_status_t blocked = hal_pwm_freq_set_frequency(s_channel, 400u);
  const uint32_t top_writes_after = slice().top_writes;
  const uint16_t level_after = slice().pending_cc[1];
  const uint32_t period_after = hal_pwm_freq_get_period_ns(s_channel);
  hal_pwm_freq_destroy(sibling);

  TEST_ASSERT_EQUAL(HAL_EBUSY, blocked);
  TEST_ASSERT_EQUAL_UINT32(top_writes, top_writes_after);
  TEST_ASSERT_EQUAL_UINT16(level, level_after);
  TEST_ASSERT_EQUAL_UINT32(4999798u, period_after);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
}

/* What a second channel must not disturb on a running slice. */
struct SliceSnapshot {
  bool enabled;
  uint32_t div16;
  uint16_t top;
  uint16_t pending_top;
  uint16_t level;
  uint16_t pending_level;
  uint16_t counter;
  uint32_t top_writes;
  uint32_t div_writes;
};

static SliceSnapshot snapshot() {
  const rp_pwm_fake::Slice &s = slice();
  return {s.enabled,       s.div16,   s.top,        s.pending_top, s.cc[1],
          s.pending_cc[1], s.counter, s.top_writes, s.div_writes};
}

static void assert_slice_untouched(const SliceSnapshot &before) {
  const SliceSnapshot now = snapshot();
  TEST_ASSERT_EQUAL(before.enabled, now.enabled);
  TEST_ASSERT_EQUAL_UINT32(before.div16, now.div16);
  TEST_ASSERT_EQUAL_UINT16(before.top, now.top);
  TEST_ASSERT_EQUAL_UINT16(before.pending_top, now.pending_top);
  TEST_ASSERT_EQUAL_UINT16(before.level, now.level);
  TEST_ASSERT_EQUAL_UINT16(before.pending_level, now.pending_level);
  TEST_ASSERT_EQUAL_UINT16(before.counter, now.counter);
  TEST_ASSERT_EQUAL_UINT32(before.top_writes, now.top_writes);
  TEST_ASSERT_EQUAL_UINT32(before.div_writes, now.div_writes);
}

/* Leaves the first channel running in the middle of a period, with the
 * counter held there: reading it moves neither it nor the time. */
static SliceSnapshot start_first_channel() {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();
  slice().counter = 1234u;
  rp_pwm_fake::set_counter_step(kSlice, 0u);
  return snapshot();
}

static void
test_second_channel_joins_a_running_slice_without_touching_it(void) {
  const SliceSnapshot before = start_first_channel();
  TEST_ASSERT_TRUE(before.enabled);
  TEST_ASSERT_EQUAL_UINT16(2000u, before.level);

  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  assert_slice_untouched(before);
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPeer));
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[0]);
  TEST_ASSERT_EQUAL_UINT32(4999798u, hal_pwm_freq_get_period_ns(peer));

  hal_pwm_freq_write(peer, 500);
  TEST_ASSERT_TRUE(rp_pwm_fake::pin_is_pwm(kPeer));
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[0]);
  hal_pwm_freq_write(peer, (int)kResolution);
  TEST_ASSERT_EQUAL_UINT16(4094u, slice().pending_cc[0]);
  assert_slice_untouched(before);

  /* A released channel leaves its duty in the register. The next channel on
   * that output still waits at zero for its first write. */
  hal_pwm_freq_destroy(peer);
  peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[0]);
  assert_slice_untouched(before);

  hal_pwm_freq_destroy(peer);
}

/* Above 73 kHz the counter period is half the resolution and the duty is
 * shifted down. The second channel has to round exactly like the first. */
static void test_joining_channel_with_the_same_resolution_scales_alike(void) {
  hal_pwm_freq_destroy(s_channel);
  s_channel = hal_pwm_freq_create(kPin, 100000u, 2048u);
  TEST_ASSERT_NOT_NULL(s_channel);
  TEST_ASSERT_EQUAL_UINT16(1023u, slice().top);
  hal_pwm_freq_write(s_channel, 1023);
  TEST_ASSERT_EQUAL_UINT16(511u, slice().pending_cc[1]);

  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 100000u, 2048u);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 1023);
  TEST_ASSERT_EQUAL_UINT16(511u, slice().pending_cc[0]);
  hal_pwm_freq_write(peer, 2048);
  TEST_ASSERT_EQUAL_UINT16(1024u, slice().pending_cc[0]);

  hal_pwm_freq_destroy(peer);
}

/* The slice has one period: a channel with another resolution scales its
 * duty onto the period that is already there. */
static void test_joining_channel_scales_its_own_resolution(void) {
  const SliceSnapshot before = start_first_channel();

  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, 1000u);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 500);
  TEST_ASSERT_EQUAL_UINT16(2047u, slice().pending_cc[0]);
  hal_pwm_freq_write(peer, 1);
  TEST_ASSERT_EQUAL_UINT16(4u, slice().pending_cc[0]);
  hal_pwm_freq_write(peer, 1000);
  TEST_ASSERT_EQUAL_UINT16(4094u, slice().pending_cc[0]);
  assert_slice_untouched(before);

  hal_pwm_freq_destroy(peer);
}

static void test_second_channel_at_another_frequency_is_refused(void) {
  const SliceSnapshot before = start_first_channel();

  /* More refusals than the pool has slots: a refused request keeps none. */
  for (int i = 0; i < 64; ++i) {
    TEST_ASSERT_NULL(hal_pwm_freq_create(kPeer, 400u, kResolution));
  }
  hal_pwm_freq_channel_t refused = s_channel;
  TEST_ASSERT_EQUAL(HAL_EBUSY, jh_hal_pwm_freq_try_create(
                                   kPeer, 400u, kResolution, &refused));
  TEST_ASSERT_NULL(refused);
  assert_slice_untouched(before);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[0]);
  TEST_ASSERT_EQUAL_UINT32(4999798u, hal_pwm_freq_get_period_ns(s_channel));

  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_destroy(peer);
}

/* After a retune the slice counts at the new frequency, and that is the one a
 * second channel has to ask for. */
static void test_second_channel_follows_the_retuned_frequency(void) {
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
  const SliceSnapshot before = start_first_channel();

  TEST_ASSERT_NULL(hal_pwm_freq_create(kPeer, 200u, kResolution));
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 400u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  TEST_ASSERT_EQUAL_UINT32(2499899u, hal_pwm_freq_get_period_ns(peer));
  hal_pwm_freq_write(peer, 500);
  TEST_ASSERT_EQUAL_UINT16(500u, slice().pending_cc[0]);
  assert_slice_untouched(before);

  hal_pwm_freq_destroy(peer);
}

static void test_output_that_has_a_channel_is_refused(void) {
  const SliceSnapshot before = start_first_channel();

  TEST_ASSERT_NULL(hal_pwm_freq_create(kPin, 200u, kResolution));
  /* GPIO 25 is the same slice output as GPIO 9. */
  TEST_ASSERT_NULL(hal_pwm_freq_create(25u, 200u, kResolution));
  hal_pwm_freq_channel_t refused = s_channel;
  TEST_ASSERT_EQUAL(
      HAL_EBUSY, jh_hal_pwm_freq_try_create(kPin, 200u, kResolution, &refused));
  TEST_ASSERT_NULL(refused);
  assert_slice_untouched(before);

  hal_pwm_freq_destroy(s_channel);
  s_channel = hal_pwm_freq_create(kPin, 300u, kResolution);
  TEST_ASSERT_NOT_NULL(s_channel);
}

static void test_stop_leaves_the_running_peer_alone(void) {
  const SliceSnapshot before = start_first_channel();
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 500);

  hal_pwm_freq_stop(peer);
  assert_slice_untouched(before);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[0]);

  hal_pwm_freq_write(peer, 500);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[0]);
  hal_pwm_freq_stop(s_channel);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[1]);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[0]);

  /* The last running channel takes the counter with it. */
  hal_pwm_freq_stop(peer);
  TEST_ASSERT_FALSE(slice().enabled);

  hal_pwm_freq_destroy(peer);
}

/* A stopped channel keeps its pin on the slice. Its duty is zero from the
 * stop on, so it stays off when the other output starts the counter again. */
static void test_stopped_channel_does_not_resume_with_its_peer(void) {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();
  TEST_ASSERT_EQUAL_UINT16(2000u, slice().cc[1]);
  hal_pwm_freq_stop(s_channel);
  TEST_ASSERT_FALSE(slice().enabled);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);

  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 500);
  TEST_ASSERT_TRUE(slice().enabled);
  run_one_period();
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().cc[0]);

  hal_pwm_freq_write(s_channel, 1000);
  TEST_ASSERT_EQUAL_UINT16(2000u, slice().pending_cc[1]);

  hal_pwm_freq_destroy(peer);
}

/* A frequency change after a stop keeps the output off, whether it changes
 * the period or the divider, and the stopped output stays off when another
 * channel starts the counter of the slice. */
static void test_stopped_channel_stays_off_through_a_frequency_change(void) {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();
  hal_pwm_freq_stop(s_channel);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
  TEST_ASSERT_EQUAL_UINT32(0u, slice().div_writes);
  TEST_ASSERT_EQUAL_UINT16(2046u, slice().top);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[1]);
  TEST_ASSERT_FALSE(slice().enabled);

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 600u));
  TEST_ASSERT_EQUAL_UINT32(1u, slice().div_writes);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[1]);
  TEST_ASSERT_FALSE(slice().enabled);

  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 600u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 500);
  TEST_ASSERT_TRUE(slice().enabled);
  run_one_period();
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);
  TEST_ASSERT_EQUAL_UINT16(500u, slice().cc[0]);

  /* The next write starts the output again with the new scaling. */
  hal_pwm_freq_write(s_channel, 1000);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[1]);

  hal_pwm_freq_destroy(peer);
}

/* A frequency change that gets its lock between the entry of a write and the
 * lock of that write: the duty must be scaled for the period it finds. */
static void test_write_overtaken_by_a_change_scales_for_the_new_period(void) {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();
  s_race_status = HAL_EINVAL;

  hal_sync_host_before_next_lock(retune_in_the_race);
  hal_pwm_freq_write(s_channel, 500);

  TEST_ASSERT_EQUAL(HAL_OK, s_race_status);
  TEST_ASSERT_EQUAL_UINT16(2046u, slice().pending_top);
  TEST_ASSERT_EQUAL_UINT16(500u, slice().pending_cc[1]);
}

static void test_invalid_requests_leave_the_channel_alone(void) {
  hal_pwm_freq_write(s_channel, 1000);
  const uint32_t top_writes = slice().top_writes;

  TEST_ASSERT_EQUAL(HAL_EINVAL, hal_pwm_freq_set_frequency(nullptr, 400u));
  TEST_ASSERT_EQUAL(HAL_EINVAL, hal_pwm_freq_set_frequency(s_channel, 0u));
  /* Faster than the system clock can count one period of two ticks. */
  TEST_ASSERT_EQUAL(HAL_EINVAL,
                    hal_pwm_freq_set_frequency(s_channel, 400000000u));
  /* A rejected frequency is not remembered as the current one. */
  TEST_ASSERT_EQUAL(HAL_EINVAL,
                    hal_pwm_freq_set_frequency(s_channel, 400000000u));
  TEST_ASSERT_EQUAL_UINT32(top_writes, slice().top_writes);
  TEST_ASSERT_EQUAL_UINT32(0u, slice().div_writes);
  TEST_ASSERT_EQUAL_UINT32(4999798u, hal_pwm_freq_get_period_ns(s_channel));
  TEST_ASSERT_EQUAL_UINT32(0u, hal_pwm_freq_get_period_ns(nullptr));

  hal_pwm_freq_channel_t released = hal_pwm_freq_create(2u, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(released);
  hal_pwm_freq_destroy(released);
  TEST_ASSERT_EQUAL(HAL_EINVAL, hal_pwm_freq_set_frequency(released, 400u));
  TEST_ASSERT_EQUAL_UINT32(0u, hal_pwm_freq_get_period_ns(released));
}

static bool channel_inverted(hal_pwm_freq_channel_t ch) {
  bool inverted = false;
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_get_inverted(ch, &inverted));
  return inverted;
}

/* Each output has its own inversion bit; setting one keeps the other output,
 * the duty and the running counter as they are. */
static void test_inversion_changes_only_the_output_of_the_channel(void) {
  hal_pwm_freq_write(s_channel, 1000);
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  TEST_ASSERT_FALSE(channel_inverted(s_channel));

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  TEST_ASSERT_TRUE(slice().inverted[1]);
  TEST_ASSERT_FALSE(slice().inverted[0]);
  TEST_ASSERT_TRUE(channel_inverted(s_channel));
  TEST_ASSERT_FALSE(channel_inverted(peer));

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(peer, true));
  TEST_ASSERT_TRUE(slice().inverted[0]);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, false));
  TEST_ASSERT_FALSE(slice().inverted[1]);
  TEST_ASSERT_TRUE(slice().inverted[0]);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_EQUAL_UINT16(2000u, slice().pending_cc[1]);

  hal_pwm_freq_destroy(peer);
}

/* A destroyed channel does not hand its inversion to the next channel on
 * its output, whether that channel joins the slice or configures it anew. */
static void test_new_channel_starts_with_a_plain_output(void) {
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(peer, true));
  hal_pwm_freq_destroy(peer);

  peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  TEST_ASSERT_FALSE(slice().inverted[0]);
  TEST_ASSERT_TRUE(slice().inverted[1]);
  TEST_ASSERT_FALSE(channel_inverted(peer));
  hal_pwm_freq_destroy(peer);

  hal_pwm_freq_destroy(s_channel);
  s_channel = hal_pwm_freq_create(kPin, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(s_channel);
  TEST_ASSERT_FALSE(slice().inverted[1]);
  TEST_ASSERT_FALSE(channel_inverted(s_channel));
}

static void test_polarity_requests_on_invalid_handles_change_nothing(void) {
  bool inverted = true;
  TEST_ASSERT_EQUAL(HAL_EINVAL, hal_pwm_freq_set_inverted(nullptr, true));
  TEST_ASSERT_EQUAL(HAL_EINVAL, hal_pwm_freq_get_inverted(nullptr, &inverted));
  TEST_ASSERT_EQUAL(HAL_EINVAL, hal_pwm_freq_get_inverted(s_channel, nullptr));
  TEST_ASSERT_TRUE(inverted);

  /* The current polarity needs no register write. */
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, false));
  TEST_ASSERT_EQUAL_UINT32(0u, slice().polarity_writes);

  hal_pwm_freq_channel_t released = hal_pwm_freq_create(2u, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(released);
  hal_pwm_freq_destroy(released);
  TEST_ASSERT_EQUAL(HAL_EINVAL, hal_pwm_freq_set_inverted(released, true));
  TEST_ASSERT_EQUAL(HAL_EINVAL, hal_pwm_freq_get_inverted(released, &inverted));
  TEST_ASSERT_FALSE(rp_pwm_fake::slice(1u).inverted[0]);
}

/* A destroyed channel takes its pin off the slice. A channel created on the
 * pin later stays off it until its first write, so an inversion set before
 * that write cannot drive the pin, whether the new channel joins a slice
 * that runs for the other output or configures the slice anew. */
static void test_destroyed_channel_takes_its_pin_off_the_slice(void) {
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 1000);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  hal_pwm_freq_write(s_channel, (int)kResolution);
  TEST_ASSERT_TRUE(rp_pwm_fake::pin_is_pwm(kPin));
  const uint16_t peer_level = slice().pending_cc[0];

  hal_pwm_freq_destroy(s_channel);
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPin));
  TEST_ASSERT_FALSE(slice().inverted[1]);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[1]);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_TRUE(rp_pwm_fake::pin_is_pwm(kPeer));
  TEST_ASSERT_EQUAL_UINT16(peer_level, slice().pending_cc[0]);

  s_channel = hal_pwm_freq_create(kPin, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(s_channel);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPin));
  hal_pwm_freq_write(s_channel, (int)kResolution);
  TEST_ASSERT_TRUE(rp_pwm_fake::pin_is_pwm(kPin));

  /* The counter keeps running after the last channel; the next channel
   * configures the slice anew and stays off it until its first write. */
  hal_pwm_freq_destroy(peer);
  hal_pwm_freq_destroy(s_channel);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPin));
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPeer));
  s_channel = hal_pwm_freq_create(kPin, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(s_channel);
  TEST_ASSERT_FALSE(slice().enabled);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPin));
}

/* The compare value of a running slice switches at its wrap. The first write
 * of a channel that joins such a slice applies at once, so the pin does not
 * start with the old compare value, which an inverted output shows high. */
static void test_first_write_on_a_running_slice_applies_at_once(void) {
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 1000);
  run_one_period();
  rp_pwm_fake::set_counter_step(kSlice, 0u);
  const uint16_t peer_level = slice().cc[0];
  const uint16_t counter = slice().counter;

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  hal_pwm_freq_write(s_channel, (int)kResolution);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)slice().top + 1u, slice().cc[1]);
  TEST_ASSERT_TRUE(slice().irq_masked_at_cc_write);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_TRUE(rp_pwm_fake::pin_is_pwm(kPin));
  TEST_ASSERT_EQUAL_UINT16(peer_level, slice().cc[0]);
  TEST_ASSERT_EQUAL_UINT16(counter, slice().counter);

  /* Later writes keep the glitch-free switch at the wrap. */
  hal_pwm_freq_write(s_channel, 0);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)slice().top + 1u, slice().cc[1]);
  run_one_period();
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);
  hal_pwm_freq_destroy(peer);
}

/* A channel alone on its counter writes at once, even a few counts before
 * the wrap: the new duty, here a stop to zero, takes that wrap instead of the
 * one a period later. */
static void test_lone_channel_write_takes_the_nearest_wrap(void) {
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();
  slice().counter = (uint16_t)(slice().top - 3u);
  rp_pwm_fake::set_counter_step(kSlice, 1u);
  const uint32_t wraps = slice().wraps;
  hal_pwm_freq_write(s_channel, 0);
  TEST_ASSERT_EQUAL_UINT32(wraps, slice().wraps);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[1]);
  rp_pwm_fake::advance_counts(kSlice, 8u);
  TEST_ASSERT_EQUAL_UINT32(wraps + 1u, slice().wraps);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);
}

/* With a second channel on the slice the write still keeps clear of the
 * wrap, so that channel's first write knows the duty in use. */
static void test_shared_slice_write_keeps_clear_of_the_wrap(void) {
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(s_channel, 1000);
  run_one_period();
  slice().counter = (uint16_t)(slice().top - 3u);
  rp_pwm_fake::set_counter_step(kSlice, 1u);
  const uint32_t wraps = slice().wraps;
  hal_pwm_freq_write(s_channel, 0);
  TEST_ASSERT_EQUAL_UINT32(wraps + 1u, slice().wraps);
  TEST_ASSERT_EQUAL_UINT16(0u, slice().pending_cc[1]);
  hal_pwm_freq_destroy(peer);
}

/* Full duty needs a compare value above TOP in a 16-bit register, so the
 * counter period stays below 65536 counts, also for a resolution of 65536
 * and after a frequency change. */
static void test_full_duty_has_a_compare_value_at_every_resolution(void) {
  hal_pwm_freq_destroy(s_channel);
  s_channel = hal_pwm_freq_create(kPin, 200u, 65536u);
  TEST_ASSERT_NOT_NULL(s_channel);
  TEST_ASSERT_TRUE(slice().top < 0xFFFFu);
  hal_pwm_freq_write(s_channel, 65536);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)slice().top + 1u, slice().cc[1]);
  hal_pwm_freq_write(s_channel, 32768);
  run_one_period();
  TEST_ASSERT_EQUAL_UINT16(32768u, slice().cc[1]);
  hal_pwm_freq_write(s_channel, 0);
  run_one_period();
  TEST_ASSERT_EQUAL_UINT16(0u, slice().cc[1]);

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_frequency(s_channel, 400u));
  hal_pwm_freq_write(s_channel, 65536);
  run_one_period();
  TEST_ASSERT_TRUE(slice().top < 0xFFFFu);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)slice().top + 1u, slice().cc[1]);
}

/* GPIO 25 drives the same slice output as GPIO 9. With both outputs held,
 * a channel on it is refused before it can touch the inversion of GPIO 9,
 * which holds an inverted full scale at a constant low. */
static void test_second_pin_of_a_held_output_is_refused(void) {
  hal_pwm_freq_destroy(s_channel);
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  s_channel = hal_pwm_freq_create(kPin, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  TEST_ASSERT_NOT_NULL(s_channel);
  hal_pwm_freq_write(peer, 1000);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  hal_pwm_freq_write(s_channel, (int)kResolution);
  const uint32_t polarity_writes = slice().polarity_writes;

  hal_pwm_freq_channel_t alias = s_channel;
  TEST_ASSERT_EQUAL(HAL_EBUSY,
                    jh_hal_pwm_freq_try_create(25u, 200u, kResolution, &alias));
  TEST_ASSERT_NULL(alias);
  TEST_ASSERT_TRUE(slice().inverted[1]);
  TEST_ASSERT_EQUAL_UINT32(polarity_writes, slice().polarity_writes);
  bool inverted = false;
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_get_inverted(s_channel, &inverted));
  TEST_ASSERT_TRUE(inverted);

  hal_pwm_freq_destroy(peer);
}

/* Releasing an inverted channel while the other output runs: the pin leaves
 * the slice before its inversion goes, so it never shows the plain output. */
static void test_destroy_takes_the_pin_off_before_the_polarity_changes(void) {
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 1000);
  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  hal_pwm_freq_write(s_channel, (int)kResolution);
  TEST_ASSERT_TRUE(slice().inverted[1]);

  hal_pwm_freq_destroy(s_channel);
  s_channel = nullptr;
  TEST_ASSERT_FALSE(slice().inverted[1]);
  TEST_ASSERT_FALSE(rp_pwm_fake::pin_is_pwm(kPin));
  TEST_ASSERT_EQUAL_UINT32(0u, slice().polarity_changes_on_connected_pin[1]);
  TEST_ASSERT_TRUE(slice().enabled);

  hal_pwm_freq_destroy(peer);
  s_channel = hal_pwm_freq_create(kPin, 200u, kResolution);
}

/* hal_pwm_write() runs the other output of the slice: it routes its pin and
 * enables the slice. Releasing a channel that never started leaves that
 * counter running. */
static void test_destroy_leaves_the_counter_to_other_users(void) {
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_destroy(s_channel);
  s_channel = nullptr;
  gpio_set_function(kPin, GPIO_FUNC_PWM);
  pwm_set_enabled(kSlice, true);

  hal_pwm_freq_destroy(peer);
  TEST_ASSERT_TRUE(slice().enabled);
  TEST_ASSERT_TRUE(rp_pwm_fake::pin_is_pwm(kPin));

  gpio_set_function(kPin, GPIO_FUNC_SIO);
  s_channel = hal_pwm_freq_create(kPin, 200u, kResolution);
}

/* The other output runs at duty 1000 (compare 2000) and gets 500 written in
 * the middle of a period, at counter 800: compare 1000 waits for the wrap.
 * Returns that channel. */
static hal_pwm_freq_channel_t start_peer_with_a_pending_duty(void) {
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 200u, kResolution);
  TEST_ASSERT_NOT_NULL(peer);
  hal_pwm_freq_write(peer, 1000);
  run_one_period();
  rp_pwm_fake::set_counter_step(kSlice, 0u);
  rp_pwm_fake::advance_counts(kSlice, 800u);
  hal_pwm_freq_write(peer, 500);
  TEST_ASSERT_EQUAL_UINT16(2000u, slice().cc[0]);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[0]);
  return peer;
}

/* The first write stops the counter, and a stopped slice makes the whole
 * compare register active. The other output keeps the duty it runs until
 * the wrap, whether the chip loads the buffer when the slice stops or only
 * when the register is written. */
static void
first_write_keeps_the_pending_duty_of_the_other_output(bool latch_on_disable) {
  rp_pwm_fake::set_latch_on_disable(latch_on_disable);
  hal_pwm_freq_channel_t peer = start_peer_with_a_pending_duty();
  rp_pwm_fake::advance_counts(kSlice, 100u);
  const uint32_t wraps = slice().wraps;

  TEST_ASSERT_EQUAL(HAL_OK, hal_pwm_freq_set_inverted(s_channel, true));
  hal_pwm_freq_write(s_channel, (int)kResolution);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)slice().top + 1u, slice().cc[1]);
  TEST_ASSERT_EQUAL_UINT16(2000u, slice().cc[0]);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[0]);
  TEST_ASSERT_EQUAL_UINT32(wraps, slice().wraps);

  rp_pwm_fake::advance_counts(kSlice, (uint32_t)slice().top + 1u);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().cc[0]);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)slice().top + 1u, slice().cc[1]);
  hal_pwm_freq_destroy(peer);
}

static void test_first_write_keeps_the_pending_duty_of_the_other_output(void) {
  first_write_keeps_the_pending_duty_of_the_other_output(false);
}

static void test_first_write_keeps_the_pending_duty_with_latch_on_stop(void) {
  first_write_keeps_the_pending_duty_of_the_other_output(true);
}

/* Exactly one period after the write the counter is back at 800 and the
 * duty has taken effect: the first write keeps it. */
static void test_first_write_keeps_a_duty_that_took_effect(void) {
  hal_pwm_freq_channel_t peer = start_peer_with_a_pending_duty();
  rp_pwm_fake::advance_counts(kSlice, (uint32_t)slice().top + 1u);
  TEST_ASSERT_EQUAL_UINT16(800u, slice().counter);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().cc[0]);

  hal_pwm_freq_write(s_channel, 300);
  TEST_ASSERT_EQUAL_UINT16(600u, slice().cc[1]);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().cc[0]);
  TEST_ASSERT_EQUAL_UINT16(1000u, slice().pending_cc[0]);
  hal_pwm_freq_destroy(peer);
}

/* Two writes in one period: the output still runs the duty from before the
 * first of them, and the second takes effect at the wrap. */
static void test_first_write_keeps_the_duty_before_two_pending_writes(void) {
  hal_pwm_freq_channel_t peer = start_peer_with_a_pending_duty();
  rp_pwm_fake::advance_counts(kSlice, 50u);
  hal_pwm_freq_write(peer, 700);
  rp_pwm_fake::advance_counts(kSlice, 50u);

  hal_pwm_freq_write(s_channel, 300);
  TEST_ASSERT_EQUAL_UINT16(2000u, slice().cc[0]);
  TEST_ASSERT_EQUAL_UINT16(1400u, slice().pending_cc[0]);
  rp_pwm_fake::advance_counts(kSlice, (uint32_t)slice().top + 1u);
  TEST_ASSERT_EQUAL_UINT16(1400u, slice().cc[0]);
  hal_pwm_freq_destroy(peer);
}

/* At 300 kHz the period is 3.3 us: microsecond timestamps cannot tell one
 * period from the next, and the write is far enough from the wrap not to
 * wait for it. The first write waits until the other duty has taken effect
 * for certain instead of guessing from the time. */
static void test_first_write_waits_out_a_period_of_a_few_microseconds(void) {
  hal_pwm_freq_destroy(s_channel);
  hal_pwm_freq_channel_t peer = hal_pwm_freq_create(kPeer, 300000u, 100u);
  s_channel = hal_pwm_freq_create(kPin, 300000u, 100u);
  TEST_ASSERT_NOT_NULL(peer);
  TEST_ASSERT_NOT_NULL(s_channel);
  hal_pwm_freq_write(peer, 20);
  rp_pwm_fake::set_counter_step(kSlice, 1u);
  hal_pwm_freq_write(peer, 60);
  const uint16_t pending = slice().pending_cc[0];
  TEST_ASSERT_TRUE(slice().cc[0] != pending);
  const uint32_t wraps = slice().wraps;

  hal_pwm_freq_write(s_channel, 50);
  TEST_ASSERT_TRUE(slice().wraps > wraps);
  TEST_ASSERT_EQUAL_UINT16(pending, slice().cc[0]);
  hal_pwm_freq_destroy(peer);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_create_and_write_keep_the_known_200hz_registers);
  RUN_TEST(test_doubling_the_frequency_changes_the_period_only);
  RUN_TEST(test_period_and_duty_are_written_inside_one_counter_period);
  RUN_TEST(test_change_far_from_the_wrap_does_not_wait);
  RUN_TEST(test_frequency_outside_the_period_range_changes_the_divider);
  RUN_TEST(test_duty_ratio_survives_a_period_that_is_no_power_of_two);
  RUN_TEST(test_channel_not_started_only_takes_the_new_period);
  RUN_TEST(test_same_frequency_touches_no_register);
  RUN_TEST(test_second_channel_of_the_slice_blocks_the_change);
  RUN_TEST(test_second_channel_joins_a_running_slice_without_touching_it);
  RUN_TEST(test_joining_channel_scales_its_own_resolution);
  RUN_TEST(test_joining_channel_with_the_same_resolution_scales_alike);
  RUN_TEST(test_second_channel_at_another_frequency_is_refused);
  RUN_TEST(test_second_channel_follows_the_retuned_frequency);
  RUN_TEST(test_output_that_has_a_channel_is_refused);
  RUN_TEST(test_stop_leaves_the_running_peer_alone);
  RUN_TEST(test_stopped_channel_does_not_resume_with_its_peer);
  RUN_TEST(test_stopped_channel_stays_off_through_a_frequency_change);
  RUN_TEST(test_write_overtaken_by_a_change_scales_for_the_new_period);
  RUN_TEST(test_invalid_requests_leave_the_channel_alone);
  RUN_TEST(test_inversion_changes_only_the_output_of_the_channel);
  RUN_TEST(test_new_channel_starts_with_a_plain_output);
  RUN_TEST(test_polarity_requests_on_invalid_handles_change_nothing);
  RUN_TEST(test_destroyed_channel_takes_its_pin_off_the_slice);
  RUN_TEST(test_first_write_on_a_running_slice_applies_at_once);
  RUN_TEST(test_lone_channel_write_takes_the_nearest_wrap);
  RUN_TEST(test_shared_slice_write_keeps_clear_of_the_wrap);
  RUN_TEST(test_full_duty_has_a_compare_value_at_every_resolution);
  RUN_TEST(test_second_pin_of_a_held_output_is_refused);
  RUN_TEST(test_destroy_takes_the_pin_off_before_the_polarity_changes);
  RUN_TEST(test_destroy_leaves_the_counter_to_other_users);
  RUN_TEST(test_first_write_keeps_the_pending_duty_of_the_other_output);
  RUN_TEST(test_first_write_keeps_the_pending_duty_with_latch_on_stop);
  RUN_TEST(test_first_write_keeps_a_duty_that_took_effect);
  RUN_TEST(test_first_write_keeps_the_duty_before_two_pending_writes);
  RUN_TEST(test_first_write_waits_out_a_period_of_a_few_microseconds);
  return UNITY_END();
}
