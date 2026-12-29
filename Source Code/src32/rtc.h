#ifndef PAVONIS_RTC_H
#define PAVONIS_RTC_H
#include "api.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  u32 year, month, day, hour, minute, second;
} RtcDateTime;
void rtc_init(void);
void rtc_poll(void);
int rtc_read(RtcDateTime *);
int rtc_time(TimeOfDay *);
#ifdef __cplusplus
}
#endif
#endif
