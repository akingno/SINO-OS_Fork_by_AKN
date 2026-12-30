#pragma once
#include "../../../src32/types.h"

namespace pavonis::math {
constexpr double pi=3.14159265358979323846;
inline double sqrt(double x) { asm("fsqrt" : "+t"(x)); return x; }
inline double sin(double x) {
  if (x>=0x1p63 || x<=-0x1p63) return __builtin_nan("");
  asm("fsin" : "+t"(x)); return x;
}
inline double cos(double x) {
  if (x>=0x1p63 || x<=-0x1p63) return __builtin_nan("");
  asm("fcos" : "+t"(x)); return x;
}
inline double tan(double x) { return sin(x)/cos(x); }
inline double atan2(double y,double x) {
  double r;
  asm("fpatan" : "=t"(r) : "0"(x),"u"(y) : "st(1)");
  return r;
}
inline double atan(double x) { return atan2(x,1); }
inline double asin(double x) { return atan2(x,sqrt((1-x)*(1+x))); }
inline double acos(double x) { return atan2(sqrt((1-x)*(1+x)),x); }
inline double log2(double x) {
  double r;
  asm("fld1; fxch; fyl2x" : "=t"(r) : "0"(x) : "st(1)");
  return r;
}
inline double log(double x) {
  double r;
  asm("fldln2; fxch; fyl2x" : "=t"(r) : "0"(x) : "st(1)");
  return r;
}
inline double log10(double x) {
  double r;
  asm("fldlg2; fxch; fyl2x" : "=t"(r) : "0"(x) : "st(1)");
  return r;
}
inline double exp2(double x) {
  if (x>=1024) return __builtin_inf();
  if (x< -1075) return 0;
  // Split into integer and fractional parts for F2XM1's [-1,1] domain.
  asm("fld %%st(0); frndint; fxch; fsub %%st(1),%%st(0); f2xm1; fld1; faddp; fscale; fstp %%st(1)"
      : "+t"(x) :: "st(1)","st(2)");
  return x;
}
inline double exp(double x) { return exp2(x*1.44269504088896340736); }
inline double pow(double base,double exponent) {
  if (!exponent || base==1) return 1;
  if (base!=base || exponent!=exponent) return __builtin_nan("");
  double mag=__builtin_fabs(base);
  if (__builtin_isinf(exponent)) {
    if (mag==1) return 1;
    return (mag>1)==(exponent>0)?__builtin_inf():0;
  }
  // Integer powers avoid log/exp error and preserve the sign of zero.
  if (__builtin_fabs(exponent)<0x1p31 && (int)exponent==exponent) {
    u32 n=(u32)__builtin_fabs(exponent);
    double r=1;
    if (exponent<0) base=1/base;
    while (n) {
      if (n&1) r*=base;
      n>>=1;
      if (n) base*=base;
    }
    return r;
  }
  double result=exp2(exponent*log2(mag));
  if (base<0 && __builtin_fabs(exponent)<0x1p53) {
    double integer;
    asm("frndint" : "=t"(integer) : "0"(exponent));
    if (integer!=exponent) return __builtin_nan("");
    if ((long long)integer&1) return -result;
  }
  return result;
}
} // namespace pavonis::math

