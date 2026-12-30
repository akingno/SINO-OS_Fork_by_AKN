#pragma once
#include "../../../src32/types.h"

namespace pavonis::decimal {
enum class Status { Ok, Invalid, Overflow, Underflow, NoSpace };

namespace detail {
// 800 significant decimal digits cover every binary64 midpoint (at most
// 769 digits). With decimal order >= -324 the largest divisor is 10^1123.
// 4096 bits leave room for normalization and the rounding comparison.
struct Big {
  u32 words[128];
  int n;
  explicit Big(u64 v=0) : n(v>>32 ? 2 : 1) {
    words[0]=(u32)v;
    words[1]=(u32)(v>>32);
  }
  Big& operator=(const Big& other) {
    n=other.n;
    for(int i=0;i<n;++i) words[i]=other.words[i];
    return *this;
  }
  void mul(u32 factor, u32 carry=0) {
    for (int i=0;i<n;++i) {
      u64 x=(u64)words[i]*factor+carry;
      words[i]=(u32)x;
      carry=(u32)(x>>32);
    }
    if (carry) words[n++]=carry;
  }
  void scale(int count, int radix) {
    const int chunk=radix==2 ? 31 : 9;
    while (count>=chunk) {
      mul(radix==2 ? 0x80000000u : 1000000000u);
      count-=chunk;
    }
    while (count-->0) mul(radix);
  }
  int compare(const Big& b) const {
    if (n!=b.n) return n-b.n;
    for (int i=n-1;i>=0;--i)
      if (words[i]!=b.words[i]) return words[i]>b.words[i]?1:-1;
    return 0;
  }
  void subtract(const Big& b) {
    u32 borrow=0;
    for (int i=0;i<n;++i) {
      u64 v=(u64)words[i]-(i<b.n?b.words[i]:0)-borrow;
      words[i]=(u32)v;
      borrow=(u32)(v>>63);
    }
    while (n>1 && !words[n-1]) --n;
  }
  int bits() const { return 32*n-__builtin_clz(words[n-1]); }
};
constexpr u64 sign=1ull<<63, hidden=1ull<<52, infinity=2047ull<<52;
inline bool digit(char c) { return c>='0' && c<='9'; }
inline bool matches(const char* s, const char* token) {
  while (*token) if (*s++!=*token++) return false;
  return true;
}

// Normalize numerator / denominator, then extract only the representable
// bits. For subnormals the last bit always has weight 2^-1074.
inline u64 binary(Big& a, Big& b, int power, bool sticky) {
  if (power<0) b.scale(-power,10);
  else a.scale(power,10);
  int e=a.bits()-b.bits();
  if (e>0) b.scale(e,2);
  else a.scale(-e,2);
  if (a.compare(b)<0) { a.mul(2); --e; }
  if (e>1023) return infinity;
  if (e< -1075) return 0;
  u64 q=0;
  const int count=e>=-1022?53:e+1075;
  for (int i=0;i<count;++i) {
    q<<=1;
    if (a.compare(b)>=0) { a.subtract(b); ++q; }
    a.mul(2);
  }
  int half=a.compare(b);
  if (half>0 || (!half && (sticky || (q&1)))) ++q;
  return e>=-1022 ? ((u64)(e+1022)<<52)+q : q;
}
} // namespace detail

// Parse a prefix when end is supplied, otherwise require a complete token.
// Invalid input leaves the output unchanged. Range errors store signed
// infinity or signed zero. No floating-point operations in either direction.
inline Status parse(const char* text, double& result, const char** end=nullptr) {
  using namespace detail;
  if (end) *end=text;
  if (!text) return Status::Invalid;
  const char* p=text;
  u64 bits=*p=='-'?sign:0;
  if (*p=='-' || *p=='+') ++p;
  Status status=Status::Ok;
  if (matches(p,"Infinity")) { bits|=infinity; p+=8; }
  else if (matches(p,"NaN")) { bits|=infinity|(hidden>>1); p+=3; }
  else {
    Big a, b(1);
    bool point=false, any=false, sticky=false;
    int stored=0;
    long long order=-1;
    while (digit(*p) || (*p=='.' && !point)) {
      if (*p=='.') { point=true; ++p; continue; }
      any=true;
      u32 d=*p++-'0';
      if (point) --order;
      if (!stored && !d) continue;
      ++order;
      if (stored<800) { a.mul(10,d); ++stored; }
      else if (d) sticky=true;
    }
    if (!any) return Status::Invalid;
    if (*p=='e'||*p=='E') {
      ++p;
      bool neg=*p=='-';
      if (neg||*p=='+') ++p;
      if (!digit(*p)) { if (end) *end=p; return Status::Invalid; }
      long long exponent=0;
      while (digit(*p)) {
        if (exponent<10000000000LL) exponent=exponent*10+(*p-'0');
        ++p;
      }
      order+=neg?-exponent:exponent;
    }
    if (stored) {
      u64 magnitude=order>308?infinity:order< -324?0:binary(a,b,(int)order-stored+1,sticky);
      bits|=magnitude;
      if (magnitude==infinity) status=Status::Overflow;
      else if (!magnitude) status=Status::Underflow;
    }
  }
  if (!end && *p) return Status::Invalid;
  if (end) *end=p;
  __builtin_memcpy(&result,&bits,8);
  return status;
}

namespace detail {
// Dragon-style digit generation. Track the distances to both midpoints
// separately because the predecessor of a power of two can be closer.
inline int digits(u64 bits, char* out, int precision, int& order) {
  int field=(int)(bits>>52);
  u64 m=(bits&(hidden-1)) | (field?hidden:0);
  int e=(field?field:1)-1023-52;
  Big a(m*4), b(1), low(m==hidden && field>1?1:2), high(2);
  if (e<2) b.scale(2-e,2);
  else { a.scale(e-2,2); low.scale(e-2,2); high.scale(e-2,2); }
  // Start within one decimal place and correct the estimate exactly.
  order=(a.bits()-b.bits())*30103/100000;
  if (order>0) b.scale(order,10);
  else { a.scale(-order,10); low.scale(-order,10); high.scale(-order,10); }
  while (a.compare(b)<0) { a.mul(10); low.mul(10); high.mul(10); --order; }
  Big next;
  for (;;) {
    next=b; next.mul(10);
    if (a.compare(next)<0) break;
    b=next; ++order;
  }
  int n=0;
  for (;;) {
    int d=0;
    while (a.compare(b)>=0) { a.subtract(b); ++d; }
    out[n++]=(char)('0'+d);
    next=b; next.subtract(a);
    bool down=false, up=false;
    if (precision) down=up=n==precision;
    else {
      const int limit=(m&1)?-1:0;
      down=a.compare(low)<=limit;
      up=next.compare(high)<=limit;
    }
    if (down || up) {
      const int cmp=a.compare(next);
      if (up && (!down || cmp>0 || (!cmp && (d&1)))) {
        while (n && out[n-1]=='9') --n;
        if (n) ++out[n-1];
        else { out[n++]='1'; ++order; }
      }
      while (n>1 && out[n-1]=='0') --n;
      return n;
    }
    a.mul(10); low.mul(10); high.mul(10);
  }
}
} // namespace detail

// precision=0 selects shortest round-trip. Positive precision rounds
// ties to even and suppresses trailing fractional zeroes.
inline Status format(const double& value, char* out, u32 capacity, int precision=0) {
  using namespace detail;
  if (!out || precision<0 || precision>17) return Status::Invalid;
  u64 bits;
  __builtin_memcpy(&bits,&value,8);
  char text[32], ds[17];
  int pos=0;
  u64 magnitude=bits&~sign;
  if ((bits&sign) && magnitude<=infinity) text[pos++]='-';
  if (!magnitude || magnitude>=infinity) {
    const char* literal=!magnitude?"0":magnitude==infinity?"Infinity":"NaN";
    while (*literal) text[pos++]=*literal++;
  } else {
    int order;
    int n=digits(magnitude,ds,precision,order);
    bool scientific=order< -6 || order>=21;
    int point=scientific?1:order+1;
    if (point<=0) text[pos++]='0';
    for (int i=point<0?point:0;i<n || i<point;++i) {
      if (i==point) text[pos++]='.';
      text[pos++]=i<0 || i>=n?'0':ds[i];
    }
    if (scientific) {
      text[pos++]='e';
      text[pos++]=order<0?'-':'+';
      if (order<0) order=-order;
      if (order>=100) text[pos++]=(char)('0'+order/100);
      if (order>=10) text[pos++]=(char)('0'+order/10%10);
      text[pos++]=(char)('0'+order%10);
    }
  }
  if ((u32)pos>=capacity) return Status::NoSpace;
  text[pos]=0;
  for (int i=0;i<=pos;++i) out[i]=text[i];
  return Status::Ok;
}
} // namespace pavonis::decimal

