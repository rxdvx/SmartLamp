#include "http_server.h"
#include "alarm_storage.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "shared_state.h"
#include "time_provider.h"
#include "wifi_ap.h"
#include <stdlib.h>
#include <string.h>

extern const uint8_t index_html_gz_start[] asm("_binary_index_html_gz_start");
extern const uint8_t index_html_gz_end[] asm("_binary_index_html_gz_end");
extern const uint8_t styles_css_gz_start[] asm("_binary_styles_css_gz_start");
extern const uint8_t styles_css_gz_end[] asm("_binary_styles_css_gz_end");
extern const uint8_t themes_css_gz_start[] asm("_binary_themes_css_gz_start");
extern const uint8_t themes_css_gz_end[] asm("_binary_themes_css_gz_end");
extern const uint8_t app_js_gz_start[] asm("_binary_app_js_gz_start");
extern const uint8_t app_js_gz_end[] asm("_binary_app_js_gz_end");

static const char *state_str(lamp_state_t s) {
  switch (s) {
  case ST_BOOT:
    return "BOOT";
  case ST_IDLE:
    return "IDLE";
  case ST_DAWN:
    return "DAWN";
  case ST_DUSK:
    return "DUSK";
  case ST_RING:
    return "RING";
  case ST_MANUAL:
    return "MANUAL";
  case ST_NEED_SYNC:
    return "NEED_SYNC";
  }
  return "?";
}

static esp_err_t send_gzip(httpd_req_t *req, const char *type,
                           const uint8_t *start, const uint8_t *end,
                           const char *cache) {
  size_t len = end - start;
  httpd_resp_set_type(req, type);
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Vary", "Accept-Encoding");
  if (cache)
    httpd_resp_set_hdr(req, "Cache-Control", cache);
  httpd_resp_send(req, (const char *)start, len);
  return ESP_OK;
}

static esp_err_t root_get(httpd_req_t *req) {
  return send_gzip(req, "text/html; charset=utf-8", index_html_gz_start,
                   index_html_gz_end, "no-cache");
}

static esp_err_t styles_css_get(httpd_req_t *req) {
  return send_gzip(req, "text/css; charset=utf-8", styles_css_gz_start,
                   styles_css_gz_end, "public, max-age=86400");
}

static esp_err_t themes_css_get(httpd_req_t *req) {
  return send_gzip(req, "text/css; charset=utf-8", themes_css_gz_start,
                   themes_css_gz_end, "public, max-age=86400");
}

static esp_err_t app_js_get(httpd_req_t *req) {
  return send_gzip(req, "application/javascript; charset=utf-8",
                   app_js_gz_start, app_js_gz_end, "public, max-age=86400");
}

static esp_err_t captive_redirect(httpd_req_t *req) {
  httpd_resp_set_status(req, "302 Found");
  httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_send(req, NULL, 0);
  return ESP_OK;
}

static esp_err_t favicon_no_content(httpd_req_t *req) {
  httpd_resp_set_status(req, "204 No Content");
  httpd_resp_send(req, NULL, 0);
  return ESP_OK;
}

static esp_err_t status_get(httpd_req_t *req) {
  char buf[1400];
  uint32_t now = time_provider_now();
  int y, mo, d, h, mi, s;
  unix_to_ymd(now, &y, &mo, &d, &h, &mi, &s);

  snprintf(
      buf, sizeof(buf),
      "{\"state\":\"%s\",\"brightness\":%u,\"manual_brightness\":%u,"
      "\"now\":%lu,\"now_str\":\"%02d:%02d:%02d\","
      "\"alarm_h\":%u,\"alarm_m\":%u,\"dawn\":%u,\"keep\":%u,\"morning_on\":%u,"
      "\"sleep_h\":%u,\"sleep_m\":%u,\"dusk\":%u,\"evening_on\":%u,"
      "\"sleep_hours_before\":%u,\"manual\":%u,\"rtc\":%u,"
      "\"setup_skipped\":%u,"
      "\"theme\":\"%s\","
      "\"wifi_connected\":%u,\"wifi_configured\":%u,\"wifi_ssid\":\"%s\","
      "\"wifi_ip\":\"%s\",\"wifi_rssi\":%d,\"ap_clients\":%u}",
      state_str(g_rt.state), g_out.brightness, g_manual_brightness,
      (unsigned long)now, h, mi, s, g_cfg.hour, g_cfg.minute,
      g_cfg.dawn_minutes, g_cfg.keep_on_minutes, g_cfg.morning_enabled ? 1 : 0,
      g_cfg.sleep_hour, g_cfg.sleep_minute, g_cfg.dusk_minutes,
      g_cfg.evening_enabled ? 1 : 0, g_cfg.sleep_hours_before,
      g_manual_override ? 1 : 0, time_provider_rtc_valid() ? 1 : 0,
      g_setup_skipped ? 1 : 0, g_ui_theme, wifi_sta_connected() ? 1 : 0,
      wifi_sta_configured() ? 1 : 0, wifi_sta_get_ssid(), wifi_sta_get_ip(),
      (int)wifi_sta_get_rssi(), wifi_ap_clients());

  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_send(req, buf, strlen(buf));
  return ESP_OK;
}

static int form_get_int(const char *body, const char *key, int def) {
  char pat[32];
  snprintf(pat, sizeof(pat), "%s=", key);
  const char *p = strstr(body, pat);
  if (!p)
    return def;
  return atoi(p + strlen(pat));
}
static long form_get_long(const char *body, const char *key, long def) {
  char pat[32];
  snprintf(pat, sizeof(pat), "%s=", key);
  const char *p = strstr(body, pat);
  if (!p)
    return def;
  return strtol(p + strlen(pat), NULL, 10);
}
static void url_decode(const char *src, char *dst, size_t n) {
  size_t j = 0;
  for (size_t i = 0; src[i] && j + 1 < n; i++) {
    if (src[i] == '+')
      dst[j++] = ' ';
    else if (src[i] == '%' && src[i + 1] && src[i + 2]) {
      char hx[3] = {src[i + 1], src[i + 2], 0};
      dst[j++] = (char)strtol(hx, NULL, 16);
      i += 2;
    } else
      dst[j++] = src[i];
  }
  dst[j] = 0;
}
static int form_get_str(const char *body, const char *key, char *out,
                        size_t n) {
  char pat[32];
  snprintf(pat, sizeof(pat), "%s=", key);
  const char *p = strstr(body, pat);
  if (!p)
    return 0;
  p += strlen(pat);
  const char *end = strchr(p, '&');
  size_t len = end ? (size_t)(end - p) : strlen(p);
  char tmp[128];
  if (len >= sizeof(tmp))
    len = sizeof(tmp) - 1;
  memcpy(tmp, p, len);
  tmp[len] = 0;
  url_decode(tmp, out, n);
  return 1;
}

static esp_err_t set_post(httpd_req_t *req) {
  char body[512];
  int n = httpd_req_recv(req, body, sizeof(body) - 1);
  if (n <= 0) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  body[n] = 0;

  int mb = form_get_int(body, "manual_brightness", -1);
  int manual = form_get_int(body, "manual", -1);

  bool has_scenario_change =
      form_get_int(body, "alarm_h", -1) >= 0 ||
      form_get_int(body, "alarm_m", -1) >= 0 ||
      form_get_int(body, "morning_on", -1) >= 0 ||
      form_get_int(body, "dawn", -1) >= 0 ||
      form_get_int(body, "keep", -1) >= 0 ||
      form_get_int(body, "evening_on", -1) >= 0 ||
      form_get_int(body, "dusk", -1) >= 0 ||
      form_get_int(body, "sleep_hours_before", -1) >= 0 ||
      form_get_int(body, "sleep_h", -1) >= 0 ||
      form_get_int(body, "sleep_m", -1) >= 0;

  long set_time = form_get_long(body, "set_time", 0);
  int tz_off = form_get_int(body, "tz_offset", 0);
  if (form_get_int(body, "tz_offset", -99999) != -99999)
    time_provider_set_tz(tz_off);
  if (set_time > 0)
    time_provider_set((uint32_t)set_time);

  int alarm_h = form_get_int(body, "alarm_h", g_cfg.hour);
  int alarm_m = form_get_int(body, "alarm_m", g_cfg.minute);
  int sleep_h = form_get_int(body, "sleep_h", g_cfg.sleep_hour);
  int sleep_m = form_get_int(body, "sleep_m", g_cfg.sleep_minute);
  int morning = form_get_int(body, "morning_on", g_cfg.morning_enabled);
  int evening = form_get_int(body, "evening_on", g_cfg.evening_enabled);
  int dawn = form_get_int(body, "dawn", g_cfg.dawn_minutes);
  int keep = form_get_int(body, "keep", g_cfg.keep_on_minutes);
  int dusk = form_get_int(body, "dusk", g_cfg.dusk_minutes);
  int shb = form_get_int(body, "sleep_hours_before", g_cfg.sleep_hours_before);

  if (alarm_h >= 0 && alarm_h < 24)
    g_cfg.hour = (uint8_t)alarm_h;
  if (alarm_m >= 0 && alarm_m < 60)
    g_cfg.minute = (uint8_t)alarm_m;
  if (sleep_h >= 0 && sleep_h < 24)
    g_cfg.sleep_hour = (uint8_t)sleep_h;
  if (sleep_m >= 0 && sleep_m < 60)
    g_cfg.sleep_minute = (uint8_t)sleep_m;
  if (dawn >= 5 && dawn <= 120)
    g_cfg.dawn_minutes = (uint16_t)dawn;
  if (keep >= 0 && keep <= 60)
    g_cfg.keep_on_minutes = (uint8_t)keep;
  if (dusk >= 5 && dusk <= 60)
    g_cfg.dusk_minutes = (uint16_t)dusk;
  if (shb >= 1 && shb <= 12)
    g_cfg.sleep_hours_before = (uint8_t)shb;
  g_cfg.morning_enabled = (morning != 0);
  g_cfg.evening_enabled = (evening != 0);

  if (manual >= 0)
    g_manual_override = (manual != 0);
  if (mb >= 0 && mb <= 255)
    g_manual_brightness = (uint8_t)mb;

  int skip = form_get_int(body, "skip_setup", -1);
  if (skip >= 0) {
    g_setup_skipped = (skip != 0);
    nvs_handle_t h;
    if (nvs_open("ui", NVS_READWRITE, &h) == ESP_OK) {
      nvs_set_u8(h, "skip_setup", g_setup_skipped ? 1 : 0);
      nvs_commit(h);
      nvs_close(h);
    }
  }

  char theme[16] = {0};
  if (form_get_str(body, "theme", theme, sizeof(theme)) && theme[0]) {
    strncpy(g_ui_theme, theme, sizeof(g_ui_theme) - 1);
    nvs_handle_t h;
    if (nvs_open("ui", NVS_READWRITE, &h) == ESP_OK) {
      nvs_set_str(h, "theme", g_ui_theme);
      nvs_commit(h);
      nvs_close(h);
    }
  }

  if (has_scenario_change && mb < 0) {
    alarm_storage_save(&g_cfg);
    g_request_blink_count = 1;
    g_request_blink_period_ms = 1000;
  }

  httpd_resp_sendstr(req, "OK");
  return ESP_OK;
}

static esp_err_t wifi_connect_post(httpd_req_t *req) {
  char body[256];
  int n = httpd_req_recv(req, body, sizeof(body) - 1);
  if (n <= 0) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  body[n] = 0;

  char ssid[33] = {0}, pass[64] = {0};
  if (form_get_str(body, "ssid", ssid, sizeof(ssid)) && ssid[0]) {
    form_get_str(body, "pass", pass, sizeof(pass));
    wifi_sta_connect(ssid, pass);
  }
  httpd_resp_sendstr(req, "OK");
  return ESP_OK;
}

static esp_err_t wifi_forget_post(httpd_req_t *req) {
  wifi_sta_forget();
  httpd_resp_sendstr(req, "OK");
  return ESP_OK;
}

static esp_err_t ntp_sync_post(httpd_req_t *req) {
  wifi_ntp_sync_now();
  httpd_resp_sendstr(req, "OK");
  return ESP_OK;
}

static esp_err_t factory_reset_post(httpd_req_t *req) {
  httpd_resp_sendstr(req, "OK");
  vTaskDelay(pdMS_TO_TICKS(500));
  nvs_flash_erase();
  esp_restart();
  return ESP_OK;
}

static esp_err_t wifi_scan_get(httpd_req_t *req) {
  wifi_scan_config_t scan_cfg = {.show_hidden = false};
  if (esp_wifi_scan_start(&scan_cfg, true) != ESP_OK) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "[]");
    return ESP_OK;
  }

  uint16_t count = 0;
  esp_wifi_scan_get_ap_num(&count);
  if (count > 10)
    count = 10;
  wifi_ap_record_t recs[10];
  esp_wifi_scan_get_ap_records(&count, recs);

  char buf[1024];
  int n = 0;
  n += snprintf(buf + n, sizeof(buf) - n, "[");
  for (int i = 0; i < count && n < (int)sizeof(buf) - 100; i++) {
    n += snprintf(buf + n, sizeof(buf) - n, "%s{\"ssid\":\"%s\",\"rssi\":%d}",
                  i ? "," : "", (const char *)recs[i].ssid, recs[i].rssi);
  }
  n += snprintf(buf + n, sizeof(buf) - n, "]");

  httpd_resp_set_type(req, "application/json");
  httpd_resp_send(req, buf, n);
  return ESP_OK;
}

void http_server_start(void) {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.max_uri_handlers = 20;
  config.max_open_sockets = 7;
  config.lru_purge_enable = true;
  config.recv_wait_timeout = 5;
  config.send_wait_timeout = 5;
  config.uri_match_fn = httpd_uri_match_wildcard;
  config.keep_alive_enable =
      false; /* отключаем keep-alive — каждый запрос = новое соединение */

  httpd_handle_t server = NULL;
  ESP_ERROR_CHECK(httpd_start(&server, &config));

  httpd_uri_t u_root = {.uri = "/", .method = HTTP_GET, .handler = root_get};
  httpd_uri_t u_styles = {
      .uri = "/styles.css", .method = HTTP_GET, .handler = styles_css_get};
  httpd_uri_t u_themes = {
      .uri = "/themes.css", .method = HTTP_GET, .handler = themes_css_get};
  httpd_uri_t u_appjs = {
      .uri = "/app.js", .method = HTTP_GET, .handler = app_js_get};
  httpd_uri_t u_status = {
      .uri = "/api/status", .method = HTTP_GET, .handler = status_get};
  httpd_uri_t u_set = {
      .uri = "/api/set", .method = HTTP_POST, .handler = set_post};
  httpd_uri_t u_wifi = {.uri = "/api/wifi_connect",
                        .method = HTTP_POST,
                        .handler = wifi_connect_post};
  httpd_uri_t u_forget = {.uri = "/api/wifi_forget",
                          .method = HTTP_POST,
                          .handler = wifi_forget_post};
  httpd_uri_t u_ntp = {
      .uri = "/api/ntp_sync", .method = HTTP_POST, .handler = ntp_sync_post};
  httpd_uri_t u_factory = {.uri = "/api/factory_reset",
                           .method = HTTP_POST,
                           .handler = factory_reset_post};
  httpd_uri_t u_scan = {
      .uri = "/api/wifi_scan", .method = HTTP_GET, .handler = wifi_scan_get};
  httpd_uri_t u_favicon = {
      .uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_no_content};
  httpd_uri_t u_catch_all = {
      .uri = "/*", .method = HTTP_GET, .handler = captive_redirect};

  httpd_register_uri_handler(server, &u_root);
  httpd_register_uri_handler(server, &u_styles);
  httpd_register_uri_handler(server, &u_themes);
  httpd_register_uri_handler(server, &u_appjs);
  httpd_register_uri_handler(server, &u_status);
  httpd_register_uri_handler(server, &u_set);
  httpd_register_uri_handler(server, &u_wifi);
  httpd_register_uri_handler(server, &u_forget);
  httpd_register_uri_handler(server, &u_ntp);
  httpd_register_uri_handler(server, &u_factory);
  httpd_register_uri_handler(server, &u_scan);
  httpd_register_uri_handler(server, &u_favicon);
  httpd_register_uri_handler(server, &u_catch_all);
}