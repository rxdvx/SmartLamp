#include "time_provider.h"
#include "dawn_core.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <string.h>

static const char *TAG = "TIME";

#define I2C_PORT I2C_NUM_0
#define I2C_SDA_GPIO 21
#define I2C_SCL_GPIO 22
#define I2C_FREQ_HZ 100000
#define DS3231_ADDR 0x68
#define REG_SEC 0x00
#define REG_STATUS 0x0F
#define OSF_BIT (1u << 7)

static i2c_master_bus_handle_t s_bus = NULL;
static i2c_master_dev_handle_t s_dev = NULL;
static bool s_use_virtual = true;
static bool s_rtc_valid = true;
static int32_t s_tz_offset = 0;
static uint32_t s_virt_base_unix = 1767225600UL; /* 2026-01-01 00:00:00 UTC */
static int64_t s_virt_base_us = 0;

static inline uint8_t bcd2bin(uint8_t b) { return (b >> 4) * 10 + (b & 0x0F); }
static inline uint8_t bin2bcd(uint8_t b) { return ((b / 10) << 4) | (b % 10); }

static esp_err_t ds_write(uint8_t reg, const uint8_t *data, size_t len) {
  uint8_t buf[16];
  if (len + 1 > sizeof(buf))
    return ESP_ERR_INVALID_SIZE;
  buf[0] = reg;
  memcpy(&buf[1], data, len);
  return i2c_master_transmit(s_dev, buf, len + 1, 100);
}

static esp_err_t ds_read(uint8_t reg, uint8_t *data, size_t len) {
  return i2c_master_transmit_receive(s_dev, &reg, 1, data, len, 100);
}

static uint32_t s_cache_unix = 0;
static int64_t s_cache_at_us = 0;
static int64_t s_cache_ttl_us = 0;

void time_provider_init(void) {
  s_virt_base_us = esp_timer_get_time();
  s_use_virtual = true;
  s_rtc_valid = true;

  nvs_handle_t nh;
  if (nvs_open("tz", NVS_READONLY, &nh) == ESP_OK) {
    int32_t v = 0;
    if (nvs_get_i32(nh, "offset", &v) == ESP_OK)
      s_tz_offset = v;
    nvs_close(nh);
  }

  i2c_device_config_t dev_cfg = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = DS3231_ADDR,
      .scl_speed_hz = I2C_FREQ_HZ,
  };
  if (i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev) != ESP_OK) {
    i2c_del_master_bus(s_bus);
    s_bus = NULL;
    return;
  }
  uint8_t status = 0;
  if (ds_read(REG_STATUS, &status, 1) != ESP_OK) {
    ESP_LOGW(TAG, "DS3231 not found");
    i2c_master_bus_rm_device(s_dev);
    i2c_del_master_bus(s_bus);
    s_dev = NULL;
    s_bus = NULL;
    return;
  }
  s_use_virtual = false;
  s_rtc_valid = !(status & OSF_BIT);
  ESP_LOGI(TAG, "DS3231 found, OSF=%d", (status & OSF_BIT) ? 1 : 0);
}

uint32_t time_provider_now(void) {
  int64_t now_us = esp_timer_get_time();

  /* Кеш на 1 секунду — I2C в 20 раз реже */
  if (s_cache_ttl_us != 0 && now_us < s_cache_ttl_us) {
    return s_cache_unix + (uint32_t)((now_us - s_cache_at_us) / 1000000LL);
  }

  uint32_t fresh = 0;

  if (s_use_virtual) {
    int64_t d = (now_us - s_virt_base_us) / 1000000LL;
    fresh = s_virt_base_unix + (uint32_t)d;
  } else {
    uint8_t regs[7] = {0};
    if (ds_read(REG_SEC, regs, 7) == ESP_OK) {
      int s = bcd2bin(regs[0] & 0x7F);
      int mi = bcd2bin(regs[1] & 0x7F);
      int h = bcd2bin(regs[2] & 0x3F);
      int d = bcd2bin(regs[4] & 0x3F);
      int mo = bcd2bin(regs[5] & 0x1F);
      int y = 2000 + bcd2bin(regs[6]);
      fresh = ymd_to_unix(y, mo, d, h, mi, s);
    } else {
      /* I2C сбой — вернуть прошлое значение */
      if (s_cache_unix)
        return s_cache_unix;
      return 0;
    }
  }

  s_cache_unix = fresh;
  s_cache_at_us = now_us;
  s_cache_ttl_us = now_us + 1000000LL;
  return fresh;
}

bool time_provider_set(uint32_t unix_sec) {
  if (s_use_virtual) {
    s_virt_base_unix = unix_sec;
    s_virt_base_us = esp_timer_get_time();
    s_rtc_valid = true;
    return true;
  }
  int y, mo, d, h, mi, s;
  unix_to_ymd(unix_sec, &y, &mo, &d, &h, &mi, &s);
  uint8_t regs[7];
  regs[0] = bin2bcd(s);
  regs[1] = bin2bcd(mi);
  regs[2] = bin2bcd(h);
  regs[3] = 1;
  regs[4] = bin2bcd(d);
  regs[5] = bin2bcd(mo);
  regs[6] = bin2bcd(y - 2000);
  if (ds_write(REG_SEC, regs, 7) != ESP_OK)
    return false;
  uint8_t status = 0;
  if (ds_read(REG_STATUS, &status, 1) == ESP_OK) {
    status &= ~OSF_BIT;
    ds_write(REG_STATUS, &status, 1);
  }
  s_cache_ttl_us = 0; /* инвалидировать кеш */
  s_rtc_valid = true;
  return true;
}

void time_provider_advance(uint32_t delta_sec) {
  uint32_t now = time_provider_now();
  time_provider_set(now + delta_sec);
}

bool time_provider_rtc_valid(void) { return s_rtc_valid; }

int32_t time_provider_get_tz(void) { return s_tz_offset; }

void time_provider_set_tz(int32_t offset_sec) {
  s_tz_offset = offset_sec;
  nvs_handle_t h;
  if (nvs_open("tz", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_i32(h, "offset", offset_sec);
    nvs_commit(h);
    nvs_close(h);
  }
}