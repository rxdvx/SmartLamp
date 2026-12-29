#include "led_pwm.h"
#include "driver/ledc.h"
#include "esp_log.h"

#define LED_GPIO 14
#define LED_LEDC_TIMER LEDC_TIMER_0
#define LED_LEDC_MODE LEDC_LOW_SPEED_MODE
#define LED_LEDC_CH LEDC_CHANNEL_0
#define LED_LEDC_RES LEDC_TIMER_8_BIT
#define LED_PWM_FREQ 5000
#define LED_MAX_DUTY 255

void led_pwm_init(void) {
  ledc_timer_config_t timer = {
      .speed_mode = LED_LEDC_MODE,
      .duty_resolution = LED_LEDC_RES,
      .timer_num = LED_LEDC_TIMER,
      .freq_hz = LED_PWM_FREQ,
      .clk_cfg = LEDC_AUTO_CLK,
  };
  ESP_ERROR_CHECK(ledc_timer_config(&timer));

  ledc_channel_config_t ch = {
      .gpio_num = LED_GPIO,
      .speed_mode = LED_LEDC_MODE,
      .channel = LED_LEDC_CH,
      .intr_type = LEDC_INTR_DISABLE,
      .timer_sel = LED_LEDC_TIMER,
      .duty = 0,
      .hpoint = 0,
  };
  ESP_ERROR_CHECK(ledc_channel_config(&ch));
}

void led_pwm_set(uint8_t duty_0_255) {
  uint32_t scaled = ((uint32_t)duty_0_255 * LED_MAX_DUTY) / 255u;
  ledc_set_duty(LED_LEDC_MODE, LED_LEDC_CH, scaled);
  ledc_update_duty(LED_LEDC_MODE, LED_LEDC_CH);
}