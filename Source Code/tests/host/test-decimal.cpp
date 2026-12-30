#include "../../user/platform/include/decimal.h"
#include <cstdio>
#include <cstring>
using namespace pavonis::decimal;

int main() {
  char buffer[32];
  double value=1.25;
  memset(buffer,'!',sizeof(buffer));
  if (format(value,buffer,4)!=Status::NoSpace ||
      format(value,buffer,32,18)!=Status::Invalid ||
      format(value,nullptr,32)!=Status::Invalid ||
      parse(nullptr,value)!=Status::Invalid) return 1;
  for (char c:buffer) if (c!='!') return 2;
  if (format(value,buffer,5)!=Status::Ok || strcmp(buffer,"1.25")) return 3;
  static char line[65536];
  while (fgets(line,sizeof(line),stdin)) {
    line[strcspn(line,"\r\n")]=0;
    if (line[0]=='F') {
      u64 bits;
      int precision;
      if (sscanf(line+1,"%llx %d",&bits,&precision)!=2) return 4;
      memcpy(&value,&bits,8);
      if (format(value,buffer,sizeof(buffer),precision)!=Status::Ok) return 5;
      if (!precision && (bits&~detail::sign)<=detail::infinity) {
        double back;
        if (parse(buffer,back)!=Status::Ok || memcmp(&value,&back,8)) return 6;
      }
      puts(buffer);
    } else {
      value=1;
      auto status=parse(line+1,value);
      u64 bits;
      memcpy(&bits,&value,8);
      printf("%d %016llx\n",(int)status,bits);
    }
  }
}

