#pragma once

#ifdef SIMULATOR

#include_next <freertos/semphr.h>

#ifndef vSemaphoreDelete
inline void vSemaphoreDelete(SemaphoreHandle_t sem) { delete sem; }
#endif

#else
#error "src/simulator/freertos/semphr.h is only for simulator builds"
#endif
