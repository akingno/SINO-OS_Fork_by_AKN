#pragma once
#include "types.h"

// Gregorian date range representable by the CMOS century/year decoder.
inline bool calendar_day_valid(u32 year,u32 month,u32 day) {
  if (year<1900 || year>9999 || month<1 || month>12 || !day) return false;
  constexpr u8 days[]={31,28,31,30,31,30,31,31,30,31,30,31};
  const bool leap=month==2 && year%4==0 && (year%100!=0 || year%400==0);
  return day<=(u32)days[month-1]+leap;
}
