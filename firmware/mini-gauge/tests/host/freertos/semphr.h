#pragma once
#include "FreeRTOS.h"
typedef struct test_mutex *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
int xSemaphoreTake(SemaphoreHandle_t sem, TickType_t wait);
int xSemaphoreGive(SemaphoreHandle_t sem);
