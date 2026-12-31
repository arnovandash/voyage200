/* Hardware RTC / 1 Hz software clock (backed by Auto-Int 3). */
#pragma once
#include <stdint.h>

extern volatile uint32_t rtc_secs;

uint32_t rtc_now(void);
void rtc_set(uint32_t sec);
