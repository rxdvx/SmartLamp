#pragma once
#include "dawn_core.h"
#include <stdbool.h>
#include <stdint.h>

extern lamp_rt_t g_rt;
extern alarm_cfg_t g_cfg;
extern lamp_output_t g_out;
extern bool g_manual_override;
extern uint8_t g_manual_brightness;

extern volatile uint8_t g_request_blink_count;
extern volatile uint32_t g_request_blink_period_ms;
extern volatile bool g_user_just_connected;
extern volatile bool g_pending_wifi_alert;

extern char g_ui_theme[16];
extern bool g_setup_skipped;