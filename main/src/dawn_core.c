#include "dawn_core.h"
#include <math.h>

#define DAY_S (24u * 3600u)

// S-кривая
uint8_t dawn_curve(uint32_t elapsed_s, uint32_t total_s) {
  if (total_s == 0 || elapsed_s >= total_s)
    return 255;
  if (elapsed_s == 0)
    return 0;
  float t = (float)elapsed_s / (float)total_s;
  float b = 0.5f * (1.0f - cosf(3.14159265f * t));
  if (b < 0.0f)
    b = 0.0f;
  if (b > 1.0f)
    b = 1.0f;
  return (uint8_t)(b * 255.0f + 0.5f);
}

// Ближайший момент hh:mm
uint32_t next_event_time(uint8_t hh, uint8_t mm, uint32_t now_unix) {
  uint32_t secs_today = now_unix % DAY_S;
  uint32_t ev_secs = (uint32_t)hh * 3600u + (uint32_t)mm * 60u;
  uint32_t start_today = now_unix - secs_today + ev_secs;
  return (ev_secs > secs_today) ? start_today : (start_today + DAY_S);
}

// Попадание в окно события
static bool in_event_window(uint32_t now, uint32_t event_at, uint16_t fade_min,
                            uint8_t keep_min, bool is_dusk,
                            uint8_t *brightness_out) {
  uint32_t fade_start = event_at - (uint32_t)fade_min * 60u;
  uint32_t after_end = event_at + (uint32_t)keep_min * 60u;

  if (now < fade_start || now >= after_end)
    return false;

  if (is_dusk) {
    uint32_t elapsed = now - fade_start;
    uint32_t total = event_at - fade_start;
    *brightness_out = dawn_curve(total - elapsed, total);
  } else {
    if (now < event_at) {
      uint32_t elapsed = now - fade_start;
      uint32_t total = event_at - fade_start;
      *brightness_out = dawn_curve(elapsed, total);
    } else {
      *brightness_out = 255;
    }
  }
  return true;
}

// Инициализация
void dawn_core_init(lamp_rt_t *rt) {
  rt->state = ST_BOOT;
  rt->brightness = 0;
  rt->blink_sent = false;
}

// Главный тик
void dawn_core_tick(lamp_rt_t *rt, const alarm_cfg_t *cfg, uint32_t now_unix,
                    bool manual_on, bool rtc_valid, lamp_output_t *out) {
  out->blink = false;
  out->blink_count = 0;

  // 1. RTC недостоверно
  if (!rtc_valid) {
    if (rt->state != ST_NEED_SYNC) {
      rt->state = ST_NEED_SYNC;
      rt->blink_sent = false;
    }
    if (!rt->blink_sent) {
      out->blink = true;
      out->blink_count = 4;
      rt->blink_sent = true;
    }
    rt->brightness = 0;
    out->brightness = 0;
    return;
  }

  // 2. Ручной режим (тумблер ON)
  if (manual_on) {
    rt->state = ST_MANUAL;
    rt->brightness = 255;
    out->brightness = 255;
    return;
  }

  // 3. Оба сценария выключены
  if (!cfg->morning_enabled && !cfg->evening_enabled) {
    rt->state = ST_IDLE;
    rt->brightness = 0;
    out->brightness = 0;
    return;
  }

  // 4. Ищем окно вокруг now
  uint32_t today_start = now_unix - (now_unix % DAY_S);
  uint8_t b_dawn = 0, b_dusk = 0;
  bool in_dawn = false, in_dusk = false;

  if (cfg->morning_enabled) {
    uint32_t ev = (uint32_t)cfg->hour * 3600u + (uint32_t)cfg->minute * 60u;
    for (int d = -1; d <= 1; d++) {
      uint32_t a = today_start + ev + (uint32_t)(d * (int)DAY_S);
      if (in_event_window(now_unix, a, cfg->dawn_minutes, cfg->keep_on_minutes,
                          false, &b_dawn)) {
        in_dawn = true;
        break;
      }
    }
  }

  if (cfg->evening_enabled) {
    uint32_t ev;
    if (cfg->morning_enabled) {
      // Закат = будильник - sleep_hours_before часов
      uint32_t alarm_secs =
          (uint32_t)cfg->hour * 3600u + (uint32_t)cfg->minute * 60u;
      uint32_t before = (uint32_t)cfg->sleep_hours_before * 3600u;
      ev = (alarm_secs + DAY_S - before) % DAY_S;
    } else {
      // Будильник выключен
      ev =
          (uint32_t)cfg->sleep_hour * 3600u + (uint32_t)cfg->sleep_minute * 60u;
    }
    for (int d = -1; d <= 1; d++) {
      uint32_t a = today_start + ev + (uint32_t)(d * (int)DAY_S);
      if (in_event_window(now_unix, a, cfg->dusk_minutes, 0, true, &b_dusk)) {
        in_dusk = true;
        break;
      }
    }
  }

  // 5. Выбор состояния
  if (in_dawn && in_dusk) {
    rt->state = (b_dawn >= b_dusk) ? ST_DAWN : ST_DUSK;
    rt->brightness = (b_dawn >= b_dusk) ? b_dawn : b_dusk;
  } else if (in_dawn) {
    rt->state = ST_DAWN;
    rt->brightness = b_dawn;
  } else if (in_dusk) {
    rt->state = ST_DUSK;
    rt->brightness = b_dusk;
  } else {
    rt->state = ST_IDLE;
    rt->brightness = 0;
  }

  out->brightness = rt->brightness;
}

// Хелперы времени
static bool is_leap(int y) {
  return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

uint32_t ymd_to_unix(int y, int mo, int d, int h, int mi, int s) {
  static const int dim[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  uint32_t days = 0;
  for (int yy = 1970; yy < y; yy++)
    days += 365 + is_leap(yy);
  for (int m2 = 1; m2 < mo; m2++) {
    days += dim[m2 - 1];
    if (m2 == 2 && is_leap(y))
      days += 1;
  }
  days += (uint32_t)(d - 1);
  return days * 86400UL + (uint32_t)h * 3600UL + (uint32_t)mi * 60UL +
         (uint32_t)s;
}

void unix_to_ymd(uint32_t u, int *y, int *mo, int *d, int *h, int *mi, int *s) {
  uint32_t days = u / 86400UL;
  uint32_t rem = u % 86400UL;
  *h = rem / 3600;
  rem %= 3600;
  *mi = rem / 60;
  *s = rem % 60;

  int yy = 1970;
  while (1) {
    uint32_t dy = 365 + is_leap(yy);
    if (days < dy)
      break;
    days -= dy;
    yy++;
  }
  *y = yy;

  static const int dim[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int m2 = 0;
  while (1) {
    int dm = dim[m2] + ((m2 == 1 && is_leap(yy)) ? 1 : 0);
    if ((int)days < dm)
      break;
    days -= dm;
    m2++;
  }
  *mo = m2 + 1;
  *d = (int)days + 1;
}