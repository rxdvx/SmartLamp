#include "wifi_ap.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "shared_state.h"
#include "time_provider.h"
#include <string.h>
#include <time.h>

#define AP_SSID "SmartLamp"
#define AP_PASS "smartlamp2024"

#define NVS_NS "wifi_cfg"
#define K_SSID "ssid"
#define K_PASS "pass"
#define K_CHAN "channel"

static bool s_sta_connected = false;
static bool s_sta_configured = false;
static bool s_sntp_started = false;
static char s_sta_ssid[33] = {0};
static char s_sta_ip[16] = "0.0.0.0";
static int8_t s_sta_rssi = 0;
static uint8_t s_ap_clients = 0;

static esp_netif_t *s_ap_netif = NULL;
static esp_netif_t *s_sta_netif = NULL;

bool wifi_sta_connected(void) { return s_sta_connected; }
bool wifi_sta_configured(void) { return s_sta_configured; }
const char *wifi_sta_get_ssid(void) { return s_sta_ssid; }
const char *wifi_sta_get_ip(void) { return s_sta_ip; }
int8_t wifi_sta_get_rssi(void) { return s_sta_rssi; }
uint8_t wifi_ap_clients(void) { return s_ap_clients; }

static void load_creds(void) {
  nvs_handle_t h;
  if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
    return;
  size_t len = sizeof(s_sta_ssid);
  if (nvs_get_str(h, K_SSID, s_sta_ssid, &len) != ESP_OK) {
    nvs_close(h);
    return;
  }
  char pass[64] = {0};
  len = sizeof(pass);
  if (nvs_get_str(h, K_PASS, pass, &len) != ESP_OK) {
    nvs_close(h);
    return;
  }
  nvs_close(h);

  wifi_config_t wc = {0};
  strncpy((char *)wc.sta.ssid, s_sta_ssid, sizeof(wc.sta.ssid) - 1);
  strncpy((char *)wc.sta.password, pass, sizeof(wc.sta.password) - 1);
  wc.sta.threshold.authmode = WIFI_AUTH_OPEN;

  /* Толерантность: если STA уже connecting — не падаем */
  esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
  if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
    s_sta_configured = true;
  }
}

static uint8_t load_saved_channel(void) {
  nvs_handle_t h;
  uint8_t ch = 1;
  if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
    if (nvs_get_u8(h, K_CHAN, &ch) != ESP_OK || ch < 1 || ch > 13)
      ch = 1;
    nvs_close(h);
  }
  return ch;
}

static void save_channel(uint8_t ch) {
  nvs_handle_t h;
  if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, K_CHAN, ch);
    nvs_commit(h);
    nvs_close(h);
  }
}

static void sntp_sync_cb(struct timeval *tv) {
  if (tv)
    time_provider_set((uint32_t)tv->tv_sec + time_provider_get_tz());
}

static void ntp_start(void) {
  if (s_sntp_started) {
    esp_netif_sntp_start();
    return;
  }
  esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
  cfg.start = true;
  cfg.smooth_sync = false;
  cfg.sync_cb = sntp_sync_cb;
  if (esp_netif_sntp_init(&cfg) == ESP_OK)
    s_sntp_started = true;
}

void wifi_ntp_sync_now(void) {
  if (s_sta_connected)
    ntp_start();
}

static void on_got_ip(ip_event_got_ip_t *e) {
  s_sta_connected = true;
  snprintf(s_sta_ip, sizeof(s_sta_ip), IPSTR, IP2STR(&e->ip_info.ip));

  wifi_ap_record_t ap;
  if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
    s_sta_rssi = ap.rssi;
    save_channel(ap.primary);
  }
  if (s_sta_netif)
    esp_netif_set_default_netif(s_sta_netif);
  ntp_start();
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id,
                          void *data) {
  if (base == WIFI_EVENT) {
    if (id == WIFI_EVENT_STA_START) {
      if (s_sta_configured)
        esp_wifi_connect();
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
      bool was_connected = s_sta_connected;
      s_sta_connected = false;
      strcpy(s_sta_ip, "0.0.0.0");
      if (s_sta_configured)
        esp_wifi_connect();
      if (was_connected)
        g_pending_wifi_alert = true;
    } else if (id == WIFI_EVENT_AP_STACONNECTED) {
      s_ap_clients++;
      g_user_just_connected = true;
    } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
      if (s_ap_clients)
        s_ap_clients--;
    }
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    on_got_ip((ip_event_got_ip_t *)data);
  }
}

void wifi_ap_init(void) {
  /* 1. Stack init */
  esp_err_t err = esp_netif_init();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    ESP_ERROR_CHECK(err);
  err = esp_event_loop_create_default();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    ESP_ERROR_CHECK(err);

  /* 2. WiFi init (в v6.1 создаёт netif-ы автоматически) */
  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  err = esp_wifi_init(&cfg);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    ESP_ERROR_CHECK(err);

  /* 3. Мод APSTA — здесь netif-ы создаются окончательно */
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));

  /* 4. Получаем хэндлы netif */
  s_sta_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  s_ap_netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!s_sta_netif)
    s_sta_netif = esp_netif_create_default_wifi_sta();
  if (!s_ap_netif)
    s_ap_netif = esp_netif_create_default_wifi_ap();
  if (s_sta_netif)
    esp_netif_set_default_netif(s_sta_netif);

  /* 5. Обработчики ДО старта, чтобы ничего не потерять */
  esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                      &event_handler, NULL, NULL);
  esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                      &event_handler, NULL, NULL);

  /* 6. Конфиг AP */
  wifi_config_t apc = {0};
  memcpy(apc.ap.ssid, AP_SSID, strlen(AP_SSID));
  apc.ap.ssid_len = strlen(AP_SSID);
  memcpy(apc.ap.password, AP_PASS, strlen(AP_PASS));
  apc.ap.channel = load_saved_channel();
  apc.ap.max_connection = 4;
  apc.ap.authmode = WIFI_AUTH_WPA2_PSK;
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &apc));

  /* 7. Creds STA (не падаем если уже connecting) */
  load_creds();

  /* 8. Старт */
  ESP_ERROR_CHECK(esp_wifi_start());
}

void wifi_sta_connect(const char *ssid, const char *pass) {
  wifi_config_t wc = {0};
  strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid) - 1);
  strncpy((char *)wc.sta.password, pass, sizeof(wc.sta.password) - 1);
  wc.sta.threshold.authmode = WIFI_AUTH_OPEN;

  nvs_handle_t h;
  if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_str(h, K_SSID, ssid);
    nvs_set_str(h, K_PASS, pass);
    nvs_commit(h);
    nvs_close(h);
  }

  strncpy(s_sta_ssid, ssid, sizeof(s_sta_ssid) - 1);
  s_sta_configured = true;
  s_sta_connected = false;

  esp_wifi_disconnect();
  esp_wifi_set_config(WIFI_IF_STA, &wc);
  esp_wifi_connect();
}

void wifi_sta_forget(void) {
  nvs_handle_t h;
  if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
    nvs_erase_key(h, K_SSID);
    nvs_erase_key(h, K_PASS);
    nvs_erase_key(h, K_CHAN);
    nvs_commit(h);
    nvs_close(h);
  }
  s_sta_configured = false;
  s_sta_connected = false;
  s_sta_ssid[0] = 0;
  strcpy(s_sta_ip, "0.0.0.0");
  s_sta_rssi = 0;
  esp_wifi_disconnect();
}