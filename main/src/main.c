#include "driver/uart.h"
#include "esp_pm.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "alarm_storage.h"
#include "captive_portal.h"
#include "dawn_core.h"
#include "http_server.h"
#include "led_pwm.h"
#include "shared_state.h"
#include "time_provider.h"
#include "wifi_ap.h"

/* ---------- Глобалы ---------- */
lamp_rt_t g_rt;
alarm_cfg_t g_cfg;
lamp_output_t g_out;
bool g_manual_override = false;
uint8_t g_manual_brightness = 255;

volatile uint8_t g_request_blink_count = 0;
volatile uint32_t g_request_blink_period_ms = 1000;
volatile bool g_user_just_connected = false;
volatile bool g_pending_wifi_alert = false;

char g_ui_theme[16] = "dark";
bool g_setup_skipped = false;
static float g_smooth_brightness = 0.0f;

/* ---------- Константы ---------- */
#define UART_NUM UART_NUM_0
#define UART_BUF_SIZE 256
#define BRIGHT_STEP 5
#define BREATH_PERIOD_MS 5000
#define BREATH_MAX 150

/* ---------- WDT ---------- */
static void wdt_init(void) {
  esp_task_wdt_config_t cfg = {
      .timeout_ms = 15000,
      .idle_core_mask = 0,
      .trigger_panic = true,
  };
  esp_task_wdt_reconfigure(&cfg);
}

static bool was_wdt_reset(void) {
  esp_reset_reason_t r = esp_reset_reason();
  return (r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT || r == ESP_RST_WDT ||
          r == ESP_RST_PANIC);
}

/* ---------- Ночь ---------- */
static bool is_night_time(void) {
  uint32_t now = time_provider_now();
  if (g_cfg.morning_enabled) {
    uint32_t alarm_at = next_event_time(g_cfg.hour, g_cfg.minute, now);
    uint32_t dawn_start = alarm_at - (uint32_t)g_cfg.dawn_minutes * 60;
    if (now >= dawn_start && now < alarm_at)
      return false;
    if (now < dawn_start && (dawn_start - now) <= 8u * 3600u)
      return true;
  }
  int y, mo, d, h, mi, s;
  unix_to_ymd(now, &y, &mo, &d, &h, &mi, &s);
  return (h >= 22 || h < 8);
}

/* ---------- Мигание ---------- */
static bool g_blink_active = false;
static uint8_t g_blink_total = 0;
static uint32_t g_blink_period = 0;
static int64_t g_blink_start = 0;

static void blink_start(uint8_t count, uint32_t period_ms) {
  g_blink_active = true;
  g_blink_total = count;
  g_blink_period = period_ms;
  g_blink_start = esp_timer_get_time();
}

static bool can_blink_now(void) {
  if (g_manual_override)
    return false; /* в ручном режиме не мигаем */
  if (g_rt.state == ST_DAWN || g_rt.state == ST_DUSK || g_rt.state == ST_RING)
    return false;
  if (is_night_time())
    return false;
  return true;
}

static void blink_tick(uint32_t *brightness) {
  int64_t el_us = esp_timer_get_time() - g_blink_start;
  uint32_t total_ms = g_blink_total * g_blink_period;
  uint32_t el_ms = (uint32_t)(el_us / 1000);
  if (el_ms >= total_ms) {
    g_blink_active = false;
    *brightness = 0;
    return;
  }
  uint32_t t = el_ms % g_blink_period;
  float phase = 2.0f * (float)M_PI * (float)t / (float)g_blink_period;
  *brightness = (uint32_t)(127.5f * (1.0f - cosf(phase)));
}

/* ---------- Дыхание ---------- */
static bool g_breathing = false;
static float g_breath_amp = 0.0f;
static int64_t g_breath_start = 0;
static int64_t g_breath_last_us = 0;

static void breathing_tick(uint32_t *brightness) {
  int64_t now_us = esp_timer_get_time();
  if (g_breath_last_us == 0)
    g_breath_last_us = now_us;
  float dt = (float)(now_us - g_breath_last_us) / 1000000.0f;
  g_breath_last_us = now_us;

  /* Плавное нарастание/затухание амплитуды */
  if (g_breathing) {
    g_breath_amp += dt * 1.0f; /* ramp up ~1 сек */
    if (g_breath_amp > 1.0f)
      g_breath_amp = 1.0f;
  } else {
    g_breath_amp -= dt * 0.7f; /* ramp down ~1.4 сек */
    if (g_breath_amp < 0.0f)
      g_breath_amp = 0.0f;
  }

  if (g_breath_amp <= 0.0f)
    return;

  if (g_breath_start == 0)
    g_breath_start = now_us;
  uint32_t t = (uint32_t)((now_us - g_breath_start) / 1000) % BREATH_PERIOD_MS;
  float phase = 2.0f * (float)M_PI * (float)t / (float)BREATH_PERIOD_MS;
  *brightness =
      (uint32_t)((BREATH_MAX / 2.0f) * (1.0f - cosf(phase)) * g_breath_amp);
}

/* ---------- UART ---------- */
static void bright_adjust(int delta) {
  int b = (int)g_manual_brightness + delta;
  if (b > 255)
    b = 255;
  if (b < 0)
    b = 0;
  g_manual_brightness = (uint8_t)b;
}

static void poll_uart(void) {
  uint8_t buf[64];
  int n = uart_read_bytes(UART_NUM, buf, sizeof(buf), 0);
  for (int i = 0; i < n; i++) {
    char c = (char)buf[i];
    if (c == '=' || c == '+') {
      bright_adjust(+BRIGHT_STEP);
      continue;
    }
    if (c == '-') {
      bright_adjust(-BRIGHT_STEP);
      continue;
    }
  }
}

/* ---------- Настройка нужна? ---------- */
static bool needs_setup(void) {
  if (g_setup_skipped)
    return false;
  return !wifi_sta_configured() && !g_cfg.morning_enabled &&
         !g_cfg.evening_enabled;
}

/* ---------- Задача лампы ---------- */
static void lamp_task(void *arg) {
  esp_task_wdt_add(NULL);

  uint32_t last_sec = 0;
  uint8_t last_brightness = 0xFF;
  bool last_manual_state = false;

  while (1) {
    esp_task_wdt_reset();
    poll_uart();

    bool manual_on = g_manual_override;
    bool rtc_valid = time_provider_rtc_valid();
    uint32_t now = time_provider_now();

    if (now != last_sec || manual_on != last_manual_state) {
      last_sec = now;
      last_manual_state = manual_on;

      bool need_breath = needs_setup();
      if (need_breath && !g_breathing) {
        g_breathing = true;
        g_breath_amp = 0.0f;
        g_breath_start = 0;
        g_breath_last_us = 0;
      } else if (!need_breath && g_breathing) {
        g_breathing = false;
      }

      if (g_request_blink_count > 0) {
        uint8_t n = g_request_blink_count;
        uint32_t p = g_request_blink_period_ms;
        g_request_blink_count = 0;
        if (!g_blink_active && can_blink_now())
          blink_start(n, p);
      }
      if (g_user_just_connected) {
        g_user_just_connected = false;
        if (!g_blink_active && can_blink_now())
          blink_start(2, 1000);
      }
      if (g_pending_wifi_alert && !is_night_time() && !g_blink_active &&
          can_blink_now()) {
        g_pending_wifi_alert = false;
        blink_start(3, 1000);
      }

      dawn_core_tick(&g_rt, &g_cfg, now, manual_on, rtc_valid, &g_out);
    }

    /* Плавное приближение базовой яркости к целевому значению (~0.7 сек) */
    float target =
        manual_on ? (float)g_manual_brightness : (float)g_out.brightness;
    g_smooth_brightness += (target - g_smooth_brightness) * 0.20f;
    if (fabsf(target - g_smooth_brightness) < 0.5f) {
      g_smooth_brightness = target;
    }

    uint32_t final = (uint32_t)g_smooth_brightness;

    /* Анимации поверх */
    if (g_blink_active) {
      uint32_t anim = 0;
      blink_tick(&anim);
      final = anim;
    } else if (g_breathing || g_breath_amp > 0.0f) {
      uint32_t anim = 0;
      breathing_tick(&anim);
      final = anim;
    }

    if ((uint8_t) final != last_brightness) {
      led_pwm_set((uint8_t) final);
      last_brightness = (uint8_t) final;
    }

    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

/* ---------- Точка входа ---------- */
void app_main(void) {
  uart_config_t uart_cfg = {
      .baud_rate = 115200,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };
  uart_driver_install(UART_NUM, UART_BUF_SIZE * 2, 0, 0, NULL, 0);
  uart_param_config(UART_NUM, &uart_cfg);

  bool wdt_reset = was_wdt_reset();

  alarm_storage_init();

  /* Один nvs_handle_t nh — для темы и флага skip_setup */
  nvs_handle_t nh;
  if (nvs_open("ui", NVS_READONLY, &nh) == ESP_OK) {
    size_t len = sizeof(g_ui_theme);
    if (nvs_get_str(nh, "theme", g_ui_theme, &len) != ESP_OK) {
      strcpy(g_ui_theme, "dark");
    }
    uint8_t v = 0;
    if (nvs_get_u8(nh, "skip_setup", &v) == ESP_OK) {
      g_setup_skipped = (v != 0);
    }
    nvs_close(nh);
  }

  led_pwm_init();
  time_provider_init();
  dawn_core_init(&g_rt);
  alarm_storage_load(&g_cfg);

#ifdef CONFIG_PM_ENABLE
  esp_pm_config_t pm_cfg = {
      .max_freq_mhz = 160,
      .min_freq_mhz = 80,
      .light_sleep_enable = false,
  };
  esp_pm_configure(&pm_cfg);
#endif

  wifi_ap_init();
  vTaskDelay(pdMS_TO_TICKS(300));
  http_server_start();
  captive_portal_init();

  wdt_init();

  if (wdt_reset) {
    g_request_blink_count = 3;
    g_request_blink_period_ms = 1000;
  }

  xTaskCreate(lamp_task, "lamp", 6144, NULL, 5, NULL);
}