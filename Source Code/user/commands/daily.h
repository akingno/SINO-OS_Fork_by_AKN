#pragma once
#include "integer.h"
namespace daily {
inline int usage() {
  diagnostic("usage: ",shell_command(cli.argv[0])->usage);
  return 2;
}
inline int date() {
  if (cli.argc>2 || (cli.argc==2 && cli.argv[1][0]!='+')) { return usage(); }
  char line[21];
  if (clock_text::dateLine(Calendar,line)!=S_OK) {
    diagnostic("date: RTC calendar unavailable or invalid");
    return 1;
  }
  if (cli.argc==1) { return put(line)<0 ? 1 : 0; }
  const char* fmt=cli.argv[1]+1;
  char* text=(char*)malloc(2*strlen(fmt)+2);
  if (!text) { diagnostic("date: not enough memory"); return 1; }
  char* p=text;
  for (;*fmt;++fmt) {
    if (*fmt!='%') { *p++=*fmt; continue; }
    u32 pos=0;
    switch (*++fmt) {
      case '%': *p++='%'; continue;
      case 'Y': *p++=line[0]; *p++=line[1]; pos=2; break;
      case 'm': pos=5; break;
      case 'd': pos=8; break;
      case 'H': pos=11; break;
      case 'M': pos=14; break;
      case 'S': pos=17; break;
      default: free(text); return usage();
    }
    *p++=line[pos]; *p++=line[pos+1];
  }
  *p++='\n'; *p=0;
  int rc=put(text);
  free(text);
  return rc<0 ? 1 : 0;
}
inline int calendar() {
  u32 m=0,y=0;
  if (cli.argc==1) {
    CalendarTime now{};
    if (Calendar(&now)!=S_OK || !calendar_day_valid(now.year,now.month,now.day)) {
      diagnostic("cal: RTC calendar unavailable or invalid");
      return 1;
    }
    m=now.month; y=now.year;
  } else if (cli.argc!=3 || !filter_args::lineCount(cli.argv[1],m) ||
             !filter_args::lineCount(cli.argv[2],y) || !calendar_day_valid(y,m,1)) { return usage(); }
  const u32 years=y-1;
  u32 offset=1+years+years/4-years/100+years/400;
  for (u32 month=1;month<m;++month) {
    for (u32 d=1;calendar_day_valid(y,month,d);++d) { ++offset; }
  }
  char grid[180]="      YYYY-MM\nSu Mo Tu We Th Fr Sa\n";
  clock_text::pair(grid+6,y/100); clock_text::pair(grid+8,y%100); clock_text::pair(grid+11,m);
  char* p=grid+strlen(grid);
  u32 col=offset%7;
  for (u32 i=0;i<col*3;++i) { *p++=' '; }
  for (u32 d=1;calendar_day_valid(y,m,d);++d) {
    clock_text::pair(p,d);
    if (d<10) { *p=' '; }
    p+=2;
    col=(col+1)%7;
    *p++=col ? ' ' : '\n';
  }
  p[-1]='\n'; *p=0;
  return put(grid)<0 ? 1 : 0;
}
inline int sleepSeconds() {
  u32 seconds=0;
  if (cli.argc!=2 || !filter_args::lineCount(cli.argv[1],seconds)) { return usage(); }
  SystemSnapshot sample{};
  if (QuerySystemSnapshot(&sample)!=S_OK || !sample.ticks_hz) { diagnostic("sleep: timer unavailable"); return 1; }
  if (seconds>~0u/sample.ticks_hz) { return usage(); }
  u32 ticks=seconds*sample.ticks_hz;
  while (ticks) {
    const u32 chunk=ticks>1000 ? 1000 : ticks;
    Yield(chunk);
    ticks-=chunk;
  }
  return 0;
}
inline int sequence() {
  i32 first=1,step=1,last=0;
  if (cli.argc<2 || cli.argc>4 || shell_integer(cli.argv[cli.argc-1],&last) ||
      (cli.argc>2 && shell_integer(cli.argv[1],&first)) ||
      (cli.argc==4 && (shell_integer(cli.argv[2],&step) || !step))) { return usage(); }
  for (long long n=first;step>0 ? n<=last : n>=last;n+=step) {
    char text[14];
    if (n<0) { text[0]='-'; }
    number((u32)(n<0 ? -n : n),text+(n<0));
    u32 len=strlen(text);
    text[len++]='\n';
    if (writeOutput(text,len)<0) { return 1; }
  }
  return 0;
}
inline int pathText(bool parent) {
  if (cli.argc!=2) { return usage(); }
  const char* path=cli.argv[1];
  u32 end=strlen(path);
  if (!end) { return put(parent ? ".\n" : "\n")<0 ? 1 : 0; }
  while (end>1 && path[end-1]=='/') { --end; }
  u32 start=end;
  while (start && path[start-1]!='/') { --start; }
  if (parent) {
    if (!start) { return put(".\n")<0 ? 1 : 0; }
    end=start; start=0;
    while (end>1 && path[end-1]=='/') { --end; }
  } else if (start==end) { start=0; }
  return writeOutput(path+start,end-start)<0 || put("\n")<0 ? 1 : 0;
}
}
