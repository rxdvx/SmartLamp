#include "alarm_storage.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#define NS_NAME "lamp"
#define KEY_CFG "alarm"

static void defaults(alarm_cfg_t *cfg) {
  cfg->hour = 6;
  cfg->minute = 0;
  cfg->dawn_minutes = 20;
  cfg->keep_on_minutes = 5;
  cfg->morning_enabled = false;

  cfg->sleep_hour = 23;
  cfg->sleep_minute = 0;
  cfg->dusk_minutes = 20;
  cfg->sleep_hours_before = 8;
  cfg->evening_enabled = false;
}

void alarm_storage_init(void) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
      err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
}

void alarm_storage_load(alarm_cfg_t *cfg) {
  nvs_handle_t h;
  if (nvs_open(NS_NAME, NVS_READONLY, &h) != ESP_OK) {
    defaults(cfg);
    return;
  }

  size_t sz = sizeof(alarm_cfg_t);
  esp_err_t err = nvs_get_blob(h, KEY_CFG, cfg, &sz);
  if (err != ESP_OK || sz != sizeof(alarm_cfg_t)) {
    defaults(cfg);
  }
  nvs_close(h);
}

void alarm_storage_save(const alarm_cfg_t *cfg) {
  nvs_handle_t h;
  if (nvs_open(NS_NAME, NVS_READWRITE, &h) != ESP_OK) {
    return;
  }
  nvs_set_blob(h, KEY_CFG, cfg, sizeof(alarm_cfg_t));
  nvs_commit(h);
  nvs_close(h);
}

void alarm_storage_erase(void) {
  nvs_handle_t h;
  if (nvs_open(NS_NAME, NVS_READWRITE, &h) == ESP_OK) {
    nvs_erase_all(h);
    nvs_commit(h);
    nvs_close(h);
  }
}