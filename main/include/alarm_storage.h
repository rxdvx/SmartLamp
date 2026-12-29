#pragma once
#include "dawn_core.h"

void alarm_storage_init(void);
void alarm_storage_load(alarm_cfg_t *cfg);
void alarm_storage_save(const alarm_cfg_t *cfg);
void alarm_storage_erase(void);