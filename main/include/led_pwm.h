#pragma once
#include <stdint.h>

void led_pwm_init(void);
void led_pwm_set(uint8_t duty_0_255);