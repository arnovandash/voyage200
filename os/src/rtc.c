#include "rtc.h"

volatile uint32_t rtc_secs;

uint32_t rtc_now(void) { return rtc_secs; }
void rtc_set(uint32_t sec) { rtc_secs = sec; }
