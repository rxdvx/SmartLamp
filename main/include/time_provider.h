#pragma once
#include <stdbool.h>
#include <stdint.h>

void time_provider_init(void);
uint32_t time_provider_now(void);
bool time_provider_set(uint32_t unix_sec);
void time_provider_advance(uint32_t delta_sec);
bool time_provider_rtc_valid(void);

void time_provider_set_tz(int32_t offset_sec);
int32_t time_provider_get_tz(void);