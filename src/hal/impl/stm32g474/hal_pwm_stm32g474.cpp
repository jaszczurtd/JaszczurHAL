#include "hal/core/hal_target.h"
#if HAL_TARGET_IS_STM32G474

#include "hal/core/hal_array.h"
#include "hal/system/hal_sync.h"
#include "hal_pwm_stm32g474.h"
#include "port/stm32g474_gpio_af.h"
#include "port/stm32g474_regs.h"

#include <stddef.h>
#include <stdint.h>

namespace {
constexpr uint32_t kMaxPeriodTicks = 65536u;
constexpr uint32_t kMaxPrescalerDivider = 65536u;

enum PwmTimer : uint8_t {
  PWM_TIMER_TIM2 = 0,
  PWM_TIMER_TIM3,
  PWM_TIMER_TIM4,
  PWM_TIMER_TIM15,
  PWM_TIMER_TIM16,
  PWM_TIMER_TIM17,
  PWM_TIMER_COUNT,
};

struct PwmPinMap {
  uint8_t pin;
  uint8_t timer;
  uint8_t channel;
  uint8_t af;
};

static const PwmPinMap kPinMap[] = {
    {5u, PWM_TIMER_TIM2, 1u, 1u},    // PA5, Nucleo LD2 / Arduino D13
    {1u, PWM_TIMER_TIM2, 2u, 1u},    // PA1
    {2u, PWM_TIMER_TIM15, 1u, 9u},   // PA2, TIM15 avoids TIM2 when possible
    {3u, PWM_TIMER_TIM15, 2u, 9u},   // PA3
    {6u, PWM_TIMER_TIM3, 1u, 2u},    // PA6
    {7u, PWM_TIMER_TIM3, 2u, 2u},    // PA7
    {11u, PWM_TIMER_TIM4, 1u, 10u},  // PA11
    {12u, PWM_TIMER_TIM4, 2u, 10u},  // PA12
    {16u, PWM_TIMER_TIM3, 3u, 2u},   // PB0
    {17u, PWM_TIMER_TIM3, 4u, 2u},   // PB1
    {20u, PWM_TIMER_TIM16, 1u, 1u},  // PB4
    {21u, PWM_TIMER_TIM17, 1u, 10u}, // PB5
    {22u, PWM_TIMER_TIM4, 1u, 2u},   // PB6
    {23u, PWM_TIMER_TIM4, 2u, 2u},   // PB7
    {24u, PWM_TIMER_TIM4, 3u, 2u},   // PB8
    {25u, PWM_TIMER_TIM4, 4u, 2u},   // PB9
    {30u, PWM_TIMER_TIM15, 1u, 1u},  // PB14
    {31u, PWM_TIMER_TIM15, 2u, 1u},  // PB15
    {38u, PWM_TIMER_TIM3, 1u, 2u},   // PC6
    {39u, PWM_TIMER_TIM3, 2u, 2u},   // PC7
    {40u, PWM_TIMER_TIM3, 3u, 2u},   // PC8
    {41u, PWM_TIMER_TIM3, 4u, 2u},   // PC9
};

struct TimerState {
  uint32_t frequency_hz;
  uint32_t period_ticks;
  uint8_t channel_mask; // channels prepared on this timer, bit 0 = channel 1
  // Channels held by frequency channels until jh_stm32_pwm_forget_channel().
  uint8_t frequency_mask;
};

static TimerState s_timer_state[PWM_TIMER_COUNT] = {};

static uint8_t channel_bit(uint8_t channel) {
  return (uint8_t)(1u << (channel - 1u));
}

/* A timer that runs a frequency channel keeps its prescaler and period until
 * that channel is released: every channel of the timer counts on them. */
static bool timing_is_held(const TimerState &state, uint32_t frequency_hz,
                           uint32_t period_ticks) {
  return state.frequency_mask != 0u && (state.frequency_hz != frequency_hz ||
                                        state.period_ticks != period_ticks);
}

static const PwmPinMap *find_pin(uint8_t pin) {
  for (size_t i = 0; i < COUNTOF(kPinMap); i++) {
#ifdef HAL_CAN_STM32G474_TIMESTAMP_TIM3
    /* TIM3 counts FDCAN frame timestamps and is not available for PWM. */
    if (kPinMap[i].timer == PWM_TIMER_TIM3) {
      continue;
    }
#endif
    if (kPinMap[i].pin == pin) {
      return &kPinMap[i];
    }
  }
  return nullptr;
}

static uint32_t prescaler_for(uint32_t clock_hz, uint32_t frequency_hz,
                              uint32_t period_ticks) {
  const uint64_t target = (uint64_t)frequency_hz * (uint64_t)period_ticks;
  if (target == 0u) {
    return 0u;
  }

  uint64_t divider = ((uint64_t)clock_hz + (target / 2u)) / target;
  if (divider < 1u) {
    divider = 1u;
  } else if (divider > kMaxPrescalerDivider) {
    divider = kMaxPrescalerDivider;
  }
  return (uint32_t)(divider - 1u);
}

#ifdef JH_STM32G474_HW
struct TimerHw {
  uint32_t base;
  uint32_t clock_hz;
  uint32_t rcc_mask;
  bool apb2;
  bool has_bdtr;
};

/* Explicit timer-kernel clocks keep timer programming correct if APB
 * prescalers are changed independently from the core clock in the future. */
static const TimerHw kTimerHw[PWM_TIMER_COUNT] = {
    {TIM2_BASE, JH_G474_TIMCLK1_HZ, RCC_APB1ENR1_TIM2EN, false, false},
    {TIM3_BASE, JH_G474_TIMCLK1_HZ, RCC_APB1ENR1_TIM3EN, false, false},
    {TIM4_BASE, JH_G474_TIMCLK1_HZ, RCC_APB1ENR1_TIM4EN, false, false},
    {TIM15_BASE, JH_G474_TIMCLK2_HZ, RCC_APB2ENR_TIM15EN, true, true},
    {TIM16_BASE, JH_G474_TIMCLK2_HZ, RCC_APB2ENR_TIM16EN, true, true},
    {TIM17_BASE, JH_G474_TIMCLK2_HZ, RCC_APB2ENR_TIM17EN, true, true},
};

static void enable_timer_clock(const TimerHw &timer) {
  if (timer.apb2) {
    RCC_APB2ENR |= timer.rcc_mask;
    (void)RCC_APB2ENR;
  } else {
    RCC_APB1ENR1 |= timer.rcc_mask;
    (void)RCC_APB1ENR1;
  }
}

static void configure_channel_mode(uint32_t base, uint8_t channel) {
  if (channel == 1u) {
    uint32_t ccmr = TIM_CCMR1_REG(base);
    ccmr &= ~(TIM_CCMR1_CC1S_MASK | TIM_CCMR1_OC1M_MASK);
    ccmr |= TIM_CCMR1_OC1PE | TIM_CCMR1_OC1M_PWM1;
    TIM_CCMR1_REG(base) = ccmr;
  } else if (channel == 2u) {
    uint32_t ccmr = TIM_CCMR1_REG(base);
    ccmr &= ~(TIM_CCMR1_CC2S_MASK | TIM_CCMR1_OC2M_MASK);
    ccmr |= TIM_CCMR1_OC2PE | TIM_CCMR1_OC2M_PWM1;
    TIM_CCMR1_REG(base) = ccmr;
  } else if (channel == 3u) {
    uint32_t ccmr = TIM_CCMR2_REG(base);
    ccmr &= ~(TIM_CCMR2_CC3S_MASK | TIM_CCMR2_OC3M_MASK);
    ccmr |= TIM_CCMR2_OC3PE | TIM_CCMR2_OC3M_PWM1;
    TIM_CCMR2_REG(base) = ccmr;
  } else if (channel == 4u) {
    uint32_t ccmr = TIM_CCMR2_REG(base);
    ccmr &= ~(TIM_CCMR2_CC4S_MASK | TIM_CCMR2_OC4M_MASK);
    ccmr |= TIM_CCMR2_OC4PE | TIM_CCMR2_OC4M_PWM1;
    TIM_CCMR2_REG(base) = ccmr;
  }
}

static uint32_t ccer_shift(uint8_t channel) {
  return (uint32_t)(channel - 1u) * 4u;
}

/* CCxP of the channel field: 1 makes the output active low. */
static uint32_t ccer_polarity_bit(uint8_t channel) {
  return 2u << ccer_shift(channel);
}

static uint32_t ccer_address(uint32_t base) { return base + 0x20u; }

/* CCER holds all channels of the timer, and the PWM audio DMA error
 * interrupt disables its output there. Interrupts stay off from the read to
 * the write, so a change the interrupt makes is not written back. */
static void update_ccer(uint32_t base, uint32_t clear, uint32_t set) {
  hal_critical_section_enter();
  JH_REG32_WR(ccer_address(base),
              (JH_REG32_RD(ccer_address(base)) & ~clear) | set);
  hal_critical_section_exit();
}

/* Enables the output with its polarity bit as it is; the complementary
 * output stays off. */
static void enable_channel(uint32_t base, uint8_t channel) {
  const uint32_t shift = ccer_shift(channel);
  update_ccer(base, (0xFu << shift) & ~ccer_polarity_bit(channel), 1u << shift);
}

/* CCER is not preloaded, so an enabled output follows at once. */
static void set_channel_polarity(uint32_t base, uint8_t channel,
                                 bool inverted) {
  const uint32_t bit = ccer_polarity_bit(channel);
  update_ccer(base, inverted ? 0u : bit, inverted ? bit : 0u);
}

static void disable_channel(uint32_t base, uint8_t channel) {
  update_ccer(base, 1u << ccer_shift(channel), 0u);
}

/* No output of the timer enabled (CCxE, CCxNE) and no update DMA: an update
 * event disturbs no other user. */
static bool timer_is_idle(uint32_t base) {
  return (JH_REG32_RD(ccer_address(base)) & 0x5555u) == 0u &&
         (TIM_DIER(base) & TIM_DIER_UDE) == 0u;
}

/* CCR1..CCR4 follow each other from offset 0x34. */
static uint32_t ccr_address(uint32_t base, uint8_t channel) {
  return base + 0x34u + (uint32_t)(channel - 1u) * 4u;
}

static void write_ccr(uint32_t base, uint8_t channel, uint32_t compare) {
  JH_REG32(ccr_address(base, channel)) = compare;
}

static uint32_t compare_preload_bit(uint8_t channel) {
  if (channel == 1u) {
    return TIM_CCMR1_OC1PE;
  }
  if (channel == 2u) {
    return TIM_CCMR1_OC2PE;
  }
  return channel == 3u ? TIM_CCMR2_OC3PE : TIM_CCMR2_OC4PE;
}

/* CCR is preloaded, so a write waits for the next update event. With the
 * preload off for this one write the compare value applies at once. */
static void write_ccr_now(uint32_t base, uint8_t channel, uint32_t compare) {
  volatile uint32_t &ccmr =
      channel <= 2u ? TIM_CCMR1_REG(base) : TIM_CCMR2_REG(base);
  const uint32_t preload = compare_preload_bit(channel);
  ccmr &= ~preload;
  JH_REG32_WR(ccr_address(base, channel), compare);
  ccmr |= preload;
}

static bool configure_hw(const PwmPinMap &map, uint32_t frequency_hz,
                         uint32_t period_ticks) {
  const TimerHw &timer = kTimerHw[map.timer];
  const uint32_t arr = period_ticks - 1u;
  enable_timer_clock(timer);

  TIM_SMCR(timer.base) = 0u;
  TIM_PSC(timer.base) =
      prescaler_for(timer.clock_hz, frequency_hz, period_ticks);
  TIM_ARR(timer.base) = arr;
  TIM_CR1(timer.base) |= TIM_CR1_ARPE;
  configure_channel_mode(timer.base, map.channel);
  TIM_EGR(timer.base) = TIM_EGR_UG;

  if (timer.has_bdtr) {
    TIM_BDTR(timer.base) |= TIM_BDTR_MOE;
  }
  return true;
}

static uint32_t timer_clock_hz(uint8_t timer) {
  return kTimerHw[timer].clock_hz;
}

/* PSC, ARR and CCR are preloaded. Update events are held off while the three
 * are written, so one update loads a consistent set. */
static void retune_hw(const PwmPinMap &map, uint32_t frequency_hz,
                      uint32_t period_ticks, uint32_t compare) {
  const TimerHw &timer = kTimerHw[map.timer];
  if (compare > 0xFFFFu && timer.base != TIM2_BASE) {
    compare = 0xFFFFu;
  }
  TIM_CR1(timer.base) |= TIM_CR1_UDIS;
  TIM_PSC(timer.base) =
      prescaler_for(timer.clock_hz, frequency_hz, period_ticks);
  TIM_ARR(timer.base) = period_ticks - 1u;
  write_ccr(timer.base, map.channel, compare);
  TIM_CR1(timer.base) &= ~TIM_CR1_UDIS;
}
#else
static uint32_t s_host_compare[128] = {};
static uint32_t s_host_frequency[128] = {};
static uint32_t s_host_period[128] = {};

static bool configure_hw(const PwmPinMap &map, uint32_t frequency_hz,
                         uint32_t period_ticks) {
  s_host_frequency[map.pin] = frequency_hz;
  s_host_period[map.pin] = period_ticks;
  return true;
}

static uint32_t timer_clock_hz(uint8_t timer) {
  (void)timer;
  return JH_G474_CORE_CLOCK_HZ;
}

static void retune_hw(const PwmPinMap &map, uint32_t frequency_hz,
                      uint32_t period_ticks, uint32_t compare) {
  s_host_frequency[map.pin] = frequency_hz;
  s_host_period[map.pin] = period_ticks;
  s_host_compare[map.pin] = compare;
}
#endif

/* Longest timer period whose full-duty compare value, the period itself,
 * fits the compare register: 16 bits on every timer except TIM2. */
static uint32_t full_duty_period_limit(uint8_t timer) {
#ifdef JH_STM32G474_HW
  return kTimerHw[timer].base == TIM2_BASE ? kMaxPeriodTicks : 0xFFFFu;
#else
  (void)timer;
  return kMaxPeriodTicks;
#endif
}

static bool valid_period(uint32_t period_ticks) {
  return period_ticks > 0u && period_ticks <= kMaxPeriodTicks;
}

static bool period_can_reach_frequency(uint32_t clock_hz, uint32_t frequency_hz,
                                       uint32_t period_ticks) {
  const uint64_t target = (uint64_t)frequency_hz * (uint64_t)period_ticks;
  return target <= (uint64_t)clock_hz &&
         (uint64_t)clock_hz <= target * (uint64_t)kMaxPrescalerDivider;
}

static bool direct_period_can_reach_frequency(uint32_t clock_hz,
                                              uint32_t frequency_hz,
                                              uint32_t period_ticks) {
  const uint64_t target = (uint64_t)frequency_hz * (uint64_t)period_ticks;
  if (target == 0u ||
      (uint64_t)clock_hz > target * (uint64_t)kMaxPrescalerDivider) {
    return false;
  }
  if (target <= (uint64_t)clock_hz) {
    return true;
  }
  const uint32_t nearest_unscaled_rate =
      (clock_hz + period_ticks / 2u) / period_ticks;
  return frequency_hz == nearest_unscaled_rate;
}

static bool period_is_too_slow(uint32_t clock_hz, uint32_t frequency_hz,
                               uint32_t period_ticks) {
  const uint64_t target = (uint64_t)frequency_hz * (uint64_t)period_ticks;
  return target > 0u &&
         (uint64_t)clock_hz > target * (uint64_t)kMaxPrescalerDivider;
}

static bool period_is_too_fast(uint32_t clock_hz, uint32_t frequency_hz,
                               uint32_t period_ticks) {
  const uint64_t target = (uint64_t)frequency_hz * (uint64_t)period_ticks;
  return target > (uint64_t)clock_hz;
}

/* Timer period for a frequency channel: the requested resolution scaled by
 * powers of two until the prescaler can reach the frequency and full duty
 * has a compare value (max_ticks). */
static bool frequency_period(uint32_t clock_hz, uint32_t frequency_hz,
                             uint32_t requested_period_ticks,
                             uint32_t max_ticks, uint32_t *period_ticks,
                             uint8_t *left_shift, uint8_t *right_shift) {
  uint32_t ticks = requested_period_ticks;
  uint8_t lshift = 0u;
  uint8_t rshift = 0u;

  while (period_is_too_slow(clock_hz, frequency_hz, ticks) &&
         ticks <= (kMaxPeriodTicks / 2u)) {
    ticks *= 2u;
    lshift++;
  }

  while (period_is_too_fast(clock_hz, frequency_hz, ticks) && ticks > 1u) {
    ticks /= 2u;
    rshift++;
  }

  while (ticks > max_ticks) {
    ticks /= 2u;
    if (lshift > 0u) {
      lshift--;
    } else {
      rshift++;
    }
  }

  if (!period_can_reach_frequency(clock_hz, frequency_hz, ticks)) {
    return false;
  }
  *period_ticks = ticks;
  *left_shift = lshift;
  *right_shift = rshift;
  return true;
}
} // namespace

bool jh_stm32_pwm_prepare_pin(uint8_t pin, uint32_t frequency_hz,
                              uint32_t period_ticks,
                              jh_stm32_pwm_channel_desc *out) {
  const PwmPinMap *map = find_pin(pin);
  if (!map || !out || frequency_hz == 0u || !valid_period(period_ticks) ||
      !direct_period_can_reach_frequency(timer_clock_hz(map->timer),
                                         frequency_hz, period_ticks)) {
    return false;
  }

  TimerState &state = s_timer_state[map->timer];
  if (timing_is_held(state, frequency_hz, period_ticks)) {
    return false;
  }

  if (state.frequency_hz != frequency_hz ||
      state.period_ticks != period_ticks) {
    if (!configure_hw(*map, frequency_hz, period_ticks)) {
      return false;
    }
    state.frequency_hz = frequency_hz;
    state.period_ticks = period_ticks;
  } else {
#ifdef JH_STM32G474_HW
    configure_channel_mode(kTimerHw[map->timer].base, map->channel);
#endif
  }
#ifdef JH_STM32G474_HW
  /* A new user starts with a plain output, whatever an earlier user of the
   * channel left. A channel held by a frequency channel keeps its polarity:
   * another pin of the same timer channel shares that output stage. */
  if ((state.frequency_mask & channel_bit(map->channel)) == 0u) {
    set_channel_polarity(kTimerHw[map->timer].base, map->channel, false);
  }
#endif

  state.channel_mask |= channel_bit(map->channel);
  out->pin = map->pin;
  out->timer = map->timer;
  out->channel = map->channel;
  out->valid = 1u;
  out->holds_timing = 0u;
  out->period_ticks = period_ticks;
  return true;
}

hal_status_t jh_stm32_pwm_set_frequency(jh_stm32_pwm_channel_desc *ch,
                                        uint32_t frequency_hz,
                                        uint32_t requested_period_ticks,
                                        uint32_t logical_compare,
                                        uint8_t *left_shift,
                                        uint8_t *right_shift) {
  if (!ch || !ch->valid || !left_shift || !right_shift || frequency_hz == 0u ||
      requested_period_ticks == 0u ||
      requested_period_ticks > kMaxPeriodTicks) {
    return HAL_EINVAL;
  }
  const PwmPinMap *map = find_pin(ch->pin);
  if (!map) {
    return HAL_EINVAL;
  }
  TimerState &state = s_timer_state[ch->timer];
  const uint8_t own = channel_bit(ch->channel);
  if (((state.channel_mask | state.frequency_mask) & (uint8_t)~own) != 0u) {
    return HAL_EBUSY;
  }

  const uint32_t clock_hz = timer_clock_hz(ch->timer);
  uint32_t period_ticks = 0u;
  uint8_t lshift = 0u;
  uint8_t rshift = 0u;
  if (!frequency_period(clock_hz, frequency_hz, requested_period_ticks,
                        full_duty_period_limit(ch->timer), &period_ticks,
                        &lshift, &rshift) ||
      !direct_period_can_reach_frequency(clock_hz, frequency_hz,
                                         period_ticks)) {
    return HAL_EINVAL;
  }

  uint64_t compare = period_ticks;
  if (logical_compare < requested_period_ticks) {
    compare = ((uint64_t)logical_compare << lshift) >> rshift;
    if (compare > period_ticks) {
      compare = period_ticks;
    }
  }
  retune_hw(*map, frequency_hz, period_ticks, (uint32_t)compare);
  state.frequency_hz = frequency_hz;
  state.period_ticks = period_ticks;
  ch->period_ticks = period_ticks;
  *left_shift = lshift;
  *right_shift = rshift;
  return HAL_OK;
}

uint32_t jh_stm32_pwm_period_ns(const jh_stm32_pwm_channel_desc *ch) {
  if (!ch || !ch->valid) {
    return 0u;
  }
  const TimerState &state = s_timer_state[ch->timer];
  const uint32_t clock_hz = timer_clock_hz(ch->timer);
  if (state.frequency_hz == 0u || clock_hz == 0u) {
    return 0u;
  }
  const uint64_t divider = (uint64_t)prescaler_for(clock_hz, state.frequency_hz,
                                                   state.period_ticks) +
                           1u;
  const uint64_t numerator =
      divider * state.period_ticks * UINT64_C(1000000000);
  return (uint32_t)((numerator + clock_hz / 2u) / clock_hz);
}

void jh_stm32_pwm_forget_channel(jh_stm32_pwm_channel_desc *ch) {
  if (!ch || !ch->valid) {
    return;
  }
  const uint8_t keep = (uint8_t)~channel_bit(ch->channel);
  TimerState &state = s_timer_state[ch->timer];
  state.channel_mask &= keep;
  if (ch->holds_timing != 0u) {
    state.frequency_mask &= keep;
  }
  ch->holds_timing = 0u;
  ch->valid = 0u;
}

bool jh_stm32_pwm_pin_supported(uint8_t pin) {
  return find_pin(pin) != nullptr;
}

uint32_t jh_stm32_pwm_source_clock_hz(uint8_t pin) {
  const PwmPinMap *map = find_pin(pin);
  return map ? timer_clock_hz(map->timer) : 0u;
}

hal_status_t jh_stm32_pwm_prepare_frequency_pin(
    uint8_t pin, uint32_t frequency_hz, uint32_t requested_period_ticks,
    jh_stm32_pwm_channel_desc *out, uint8_t *left_shift, uint8_t *right_shift) {
  const PwmPinMap *map = find_pin(pin);
  if (!map || !out || !left_shift || !right_shift || frequency_hz == 0u ||
      requested_period_ticks == 0u ||
      requested_period_ticks > kMaxPeriodTicks) {
    return HAL_EIO;
  }

  uint32_t period_ticks = 0u;
  uint8_t lshift = 0u;
  uint8_t rshift = 0u;
  if (!frequency_period(timer_clock_hz(map->timer), frequency_hz,
                        requested_period_ticks,
                        full_duty_period_limit(map->timer), &period_ticks,
                        &lshift, &rshift)) {
    return HAL_EIO;
  }

  TimerState &state = s_timer_state[map->timer];
  const uint8_t own = channel_bit(map->channel);
  if ((state.frequency_mask & own) != 0u ||
      timing_is_held(state, frequency_hz, period_ticks)) {
    return HAL_EBUSY;
  }

  if (!jh_stm32_pwm_prepare_pin(pin, frequency_hz, period_ticks, out)) {
    return HAL_EIO;
  }

  state.frequency_mask |= own;
  out->holds_timing = 1u;
  *left_shift = lshift;
  *right_shift = rshift;
  return HAL_OK;
}

static void store_compare(const jh_stm32_pwm_channel_desc *ch, uint32_t compare,
                          bool at_once) {
  if (compare > ch->period_ticks) {
    compare = ch->period_ticks;
  }

#ifdef JH_STM32G474_HW
  const TimerHw &timer = kTimerHw[ch->timer];
  if (compare > 0xFFFFu && timer.base != TIM2_BASE) {
    compare = 0xFFFFu;
  }
  if (at_once) {
    write_ccr_now(timer.base, ch->channel, compare);
  } else {
    write_ccr(timer.base, ch->channel, compare);
  }
#else
  (void)at_once;
  if (ch->pin < 128u) {
    s_host_compare[ch->pin] = compare;
  }
#endif
}

void jh_stm32_pwm_write_compare(const jh_stm32_pwm_channel_desc *ch,
                                uint32_t compare) {
  if (ch && ch->valid) {
    store_compare(ch, compare, false);
  }
}

void jh_stm32_pwm_load_compare(const jh_stm32_pwm_channel_desc *ch,
                               uint32_t compare) {
  if (ch && ch->valid) {
    store_compare(ch, compare, true);
  }
}

void jh_stm32_pwm_start_output(const jh_stm32_pwm_channel_desc *ch) {
  if (!ch || !ch->valid) {
    return;
  }

#ifdef JH_STM32G474_HW
  const PwmPinMap *map = find_pin(ch->pin);
  if (!map) {
    return;
  }
  const TimerHw &timer = kTimerHw[ch->timer];
  jh_stm32g474_gpio_set_af(map->pin, map->af);
  /* Prescaler and period wait in their preload registers for an update
   * event, and a timer without outputs may not have had one since a
   * frequency change. An idle timer gets one now (EGR offset 0x14), so the
   * first period already has the timing of the compare value. */
  if (timer_is_idle(timer.base)) {
    JH_REG32_WR(timer.base + 0x14u, TIM_EGR_UG);
  }
  enable_channel(timer.base, ch->channel);
  if (timer.has_bdtr) {
    TIM_BDTR(timer.base) |= TIM_BDTR_MOE;
  }
  TIM_CR1(timer.base) |= TIM_CR1_CEN;
#endif
}

void jh_stm32_pwm_set_inverted(const jh_stm32_pwm_channel_desc *ch,
                               bool inverted) {
  if (!ch || !ch->valid) {
    return;
  }

#ifdef JH_STM32G474_HW
  set_channel_polarity(kTimerHw[ch->timer].base, ch->channel, inverted);
#else
  (void)inverted;
#endif
}

void jh_stm32_pwm_release_output(const jh_stm32_pwm_channel_desc *ch) {
  if (!ch || !ch->valid) {
    return;
  }

#ifdef JH_STM32G474_HW
  const TimerHw &timer = kTimerHw[ch->timer];
  disable_channel(timer.base, ch->channel);
#endif
}

uint32_t jh_stm32_pwm_compare_address(const jh_stm32_pwm_channel_desc *ch) {
  if (!ch || !ch->valid) {
    return 0u;
  }

#ifdef JH_STM32G474_HW
  if (ch->channel >= 1u && ch->channel <= 4u) {
    return ccr_address(kTimerHw[ch->timer].base, ch->channel);
  }
#endif

  return 0u;
}

uint32_t jh_stm32_pwm_timer_dma_request(const jh_stm32_pwm_channel_desc *ch) {
  if (!ch || !ch->valid) {
    return 0u;
  }

  switch (ch->timer) {
  case PWM_TIMER_TIM2:
    return DMA_REQUEST_TIM2_UP;
  case PWM_TIMER_TIM3:
    return DMA_REQUEST_TIM3_UP;
  case PWM_TIMER_TIM4:
    return DMA_REQUEST_TIM4_UP;
  case PWM_TIMER_TIM15:
    return DMA_REQUEST_TIM15_UP;
  case PWM_TIMER_TIM16:
    return DMA_REQUEST_TIM16_UP;
  case PWM_TIMER_TIM17:
    return DMA_REQUEST_TIM17_UP;
  default:
    return 0u;
  }
}

void jh_stm32_pwm_set_update_dma_request(const jh_stm32_pwm_channel_desc *ch,
                                         bool enabled) {
  if (!ch || !ch->valid) {
    return;
  }

#ifdef JH_STM32G474_HW
  const TimerHw &timer = kTimerHw[ch->timer];
  if (enabled) {
    TIM_DIER(timer.base) |= TIM_DIER_UDE;
  } else {
    TIM_DIER(timer.base) &= ~TIM_DIER_UDE;
  }
#else
  (void)enabled;
#endif
}

#endif // HAL_TARGET_IS_STM32G474
