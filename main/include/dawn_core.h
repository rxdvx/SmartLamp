#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
  // Утро = рассвет
  uint8_t hour;            // 0..23 - время будильника
  uint8_t minute;          // 0..59
  uint16_t dawn_minutes;   // 5..120, дефолт 20
  uint8_t keep_on_minutes; // 0..60, дефолт 5
  bool morning_enabled;

  // Вечер = закат
  uint8_t sleep_hour;         // 0..23 - время отбой
  uint8_t sleep_minute;       // 0..59
  uint16_t dusk_minutes;      // 5..60, дефолт 20
  uint8_t sleep_hours_before; // 1..12, дефолт 8 - за сколько часов до
                              // будильника начинать закат
  bool evening_enabled;
} alarm_cfg_t;

typedef enum {
  ST_BOOT = 0,
  ST_IDLE,
  ST_DAWN,
  ST_DUSK,
  ST_RING,
  ST_MANUAL,
  ST_NEED_SYNC,
} lamp_state_t;

typedef struct {
  lamp_state_t state;
  uint8_t brightness;
  bool blink_sent;
} lamp_rt_t;

typedef struct {
  uint8_t brightness;
  bool blink;
  uint8_t blink_count;
} lamp_output_t;

void dawn_core_init(lamp_rt_t *rt);
void dawn_core_tick(lamp_rt_t *rt, const alarm_cfg_t *cfg, uint32_t now_unix,
                    bool manual_on, bool rtc_valid, lamp_output_t *out);
uint8_t dawn_curve(uint32_t elapsed_s, uint32_t total_s);
uint32_t next_event_time(uint8_t hh, uint8_t mm, uint32_t now_unix);

uint32_t ymd_to_unix(int y, int mo, int d, int h, int mi, int s);
void unix_to_ymd(uint32_t u, int *y, int *mo, int *d, int *h, int *mi, int *s);