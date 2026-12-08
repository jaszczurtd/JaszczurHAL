#pragma once
/* GPIO pads behind the I2C backends. Each pin keeps its function, direction
 * and output latch; a line reads low while a pin drives it low or a device
 * the test models holds it. */
#define GPIO_FUNC_I2C 3U
#define GPIO_FUNC_SIO 5U
#define GPIO_IN false
#define GPIO_OUT true

struct jh_test_gpio_pin {
  unsigned int function;
  bool output;
  bool latch;
};

/* Bus the test models: which pins are SDA/SCL and what the device does. */
struct jh_test_gpio_bus {
  unsigned int sda_pin, scl_pin;
  unsigned int sda_hold_falls; /* device holds SDA low until this many SCL
                                  falls (it changes SDA while SCL is low) */
  bool scl_held;               /* device holds SCL low throughout */
  unsigned int scl_falls;      /* falling SCL edges seen on the line */
  unsigned int stops;          /* SDA rising while SCL is high */
  unsigned int driven_high;    /* writes that drove a line high push-pull */
  bool scl_line, sda_line;     /* last line levels, for edge detection */
  unsigned int sda_low_again_falls; /* a device sending data drives SDA low
                                       again from this many SCL falls on
                                       (0 = never), until a START or STOP */
  unsigned int starts;              /* SDA falling while SCL is high */
  bool device_reset;                /* a START or STOP reset the device */
};

inline jh_test_gpio_pin jh_test_gpio[32];
inline jh_test_gpio_bus jh_test_bus = {4u, 5u,   0u,   false, 0u, 0u,
                                       0u, true, true, 0u,    0u, false};

inline bool jh_test_gpio_driven_low(unsigned int pin) {
  return pin < 32u && jh_test_gpio[pin].output && !jh_test_gpio[pin].latch;
}

inline bool jh_test_gpio_line(unsigned int pin) {
  if (jh_test_gpio_driven_low(pin)) {
    return false;
  }
  if (pin == jh_test_bus.scl_pin) {
    return !jh_test_bus.scl_held;
  }
  if (pin == jh_test_bus.sda_pin) {
    const unsigned int falls = jh_test_bus.scl_falls;
    const bool sending = jh_test_bus.sda_low_again_falls != 0u &&
                         falls >= jh_test_bus.sda_low_again_falls &&
                         !jh_test_bus.device_reset;
    return falls >= jh_test_bus.sda_hold_falls && !sending;
  }
  return true;
}

/* Re-evaluate both lines after a pad change and count the edges. */
inline void jh_test_gpio_update(void) {
  const bool scl = jh_test_gpio_line(jh_test_bus.scl_pin);
  if (!scl && jh_test_bus.scl_line) {
    ++jh_test_bus.scl_falls;
  }
  jh_test_bus.scl_line = scl;
  const bool sda = jh_test_gpio_line(jh_test_bus.sda_pin);
  if (scl && sda != jh_test_bus.sda_line) {
    if (sda) {
      ++jh_test_bus.stops;
    } else {
      ++jh_test_bus.starts;
    }
    jh_test_bus.device_reset = true;
  }
  jh_test_bus.sda_line = sda;
}

inline void jh_test_gpio_reset(unsigned int sda_pin, unsigned int scl_pin) {
  for (jh_test_gpio_pin &pin : jh_test_gpio) {
    pin = {};
  }
  jh_test_bus = {sda_pin, scl_pin, 0u,   false, 0u, 0u,
                 0u,      true,    true, 0u,    0u, false};
}

/* Set what the modelled device does and take the line levels it gives as
 * the starting point, without counting them as edges. */
inline void jh_test_gpio_device(unsigned int sda_hold_falls,
                                unsigned int sda_low_again_falls,
                                bool scl_held) {
  jh_test_bus.sda_hold_falls = sda_hold_falls;
  jh_test_bus.sda_low_again_falls = sda_low_again_falls;
  jh_test_bus.scl_held = scl_held;
  jh_test_bus.scl_line = jh_test_gpio_line(jh_test_bus.scl_pin);
  jh_test_bus.sda_line = jh_test_gpio_line(jh_test_bus.sda_pin);
}

inline void jh_test_gpio_check_drive(unsigned int pin) {
  if (jh_test_gpio[pin].output && jh_test_gpio[pin].latch &&
      (pin == jh_test_bus.sda_pin || pin == jh_test_bus.scl_pin)) {
    ++jh_test_bus.driven_high;
  }
}

inline void gpio_set_function(unsigned int pin, unsigned int function) {
  if (pin < 32u) {
    jh_test_gpio[pin].function = function;
  }
}
inline void gpio_pull_up(unsigned int) {}
inline void gpio_init(unsigned int pin) {
  if (pin < 32u) {
    jh_test_gpio[pin] = {GPIO_FUNC_SIO, false, false};
    jh_test_gpio_update();
  }
}
inline void gpio_set_dir(unsigned int pin, bool output) {
  if (pin < 32u) {
    jh_test_gpio[pin].output = output;
    jh_test_gpio_check_drive(pin);
    jh_test_gpio_update();
  }
}
inline void gpio_put(unsigned int pin, bool value) {
  if (pin < 32u) {
    jh_test_gpio[pin].latch = value;
    jh_test_gpio_check_drive(pin);
    jh_test_gpio_update();
  }
}
inline bool gpio_get(unsigned int pin) { return jh_test_gpio_line(pin); }
