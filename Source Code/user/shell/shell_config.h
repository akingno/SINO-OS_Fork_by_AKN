#pragma once
#include "../platform/include/replacement.h"

namespace pavonis::settings {
using namespace pavonis::colors;
static char buffer[config::limit+1];

struct Domain {
  const char* name;
  const char* path;
  u32 (*generate)();
  config::Result (*load)(const char*,u32);
  void (*reset)();
  bool clear;
};
static u32 colorTemplate() {
  u32 used=0;
  auto append=[&](const char* s) {
    while (*s && used<sizeof(buffer)) { buffer[used++]=*s++; }
  };
  append("# PavoShell colors\n# Foreground: all 16 colors. Background: first 8 only.");
  for (u32 i=0;i<16;++i) {
    if (i==0) { append("\n# 0-7:"); }
    if (i==8) { append("\n# 8-15:"); }
    append(" "); append(names[i]);
  }
  append("\n# Save this file, then run colors reload.\n"
         "# Use colors reset to restore defaults for this session.\n\n");
  const Palette defaults;
  for (u32 i=0;i<Count;++i) {
    if (i==Prompt) { append("\n# Prompt and current directory\n"); }
    if (i==Command) { append("\n# Command line\n"); }
    if (i==Error) { append("\n# Shell messages\n"); }
    append(keys[i]); append("="); append(names[defaults.index[i]]); append("\n");
  }
  return used;
}
static u32 aliasTemplate() {
  static constexpr char text[]=
      "# PavoShell aliases. Save, then run aliases reload.\n"
      "# name=command [literal arguments]. No quotes, variables or operators.\n"
      "# Use aliases reset to restore this session's defaults.\n"
      "# pf=pavofetch\n# psh=pavoshell\n# ll=ls -l\n";
  static_assert(sizeof(text)-1<=config::limit);
  memcpy(buffer,text,sizeof(text)-1);
  return sizeof(text)-1;
}
static constexpr Domain domains[]={
  {"colors","home/user/config/colors.conf",colorTemplate,
   [](const char* p,u32 n) { return colors::load(p,n,palette); },
   []() { palette=Palette{}; },true},
  {"aliases","home/user/config/aliases.conf",aliasTemplate,aliases::load,aliases::reset,false}
};
static const Domain* find(const char* name) {
  for (const auto& domain:domains) {
    if (streq(domain.name,name)) { return &domain; }
  }
  return nullptr;
}
static int create(const Domain& domain) {
  if (!writable) { return S_READONLY; }
  int dir=OpenAtV2(root,"home/user/config",FS_LOOKUP,OPEN_DIRECTORY|OPEN_CREATE);
  if (dir<0) { return dir; }
  Close(dir);
  const int stage=replacement::stage(root,domain.path,0,{});
  if (stage<0) { return stage; }
  const u32 used=domain.generate();
  int rc=used>config::limit ? S_LIMIT : S_OK;
  for (u32 off=0;rc>=0 && off<used;) {
    rc=FileWriteAtV2(stage,off,buffer+off,used-off);
    if (!rc) { rc=S_IO; }
    if (rc>0) { off+=(u32)rc; }
  }
  CommitInfoV2 info{};
  if (rc>=0) { rc=FilePublishV2(stage,&info); }
  if (rc>=0) {
    rc=FileCommitV2(stage,&info);
    if (rc>=0 && !info.durable) { rc=S_IO; }
  }
  Close(stage);
  return rc;
}
static config::Result readConfig(const Domain& domain,bool startup) {
  int fd=OpenAtV2(root,domain.path,FS_READ);
  if (fd==S_NOTFOUND && startup) { return {}; }
  if (fd<0) { return {0,StatusText(fd)}; }
  u32 used=0;
  int n=0;
  while (used<sizeof(buffer)) {
    n=FileReadAtV2(fd,used,buffer+used,sizeof(buffer)-used);
    if (n<=0) { break; }
    used+=(u32)n;
  }
  Close(fd);
  if (n<0) { return {0,StatusText(n)}; }
  return domain.load(buffer,used);
}
static int update(const Domain& domain,const char* op,bool startup=false) {
  const char* path=domain.path+sizeof("home/user/")-1;
  config::Result result{};
  if (streq(op,"init")) {
    int rc=create(domain);
    if (rc>=0) { put("Created ~/",Success); put(path,Success); put("\n"); return 0; }
    result.error=(rc==S_CHANGED || rc==S_EXISTS) ? "already exists" : StatusText(rc);
  } else if (streq(op,"reload")) {
    result=readConfig(domain,startup);
  } else if (streq(op,"reset")) {
    domain.reset();
  } else {
    put("usage: ",Error); put(domain.name,Error); put(" [init|reload|reset]\n",Error); return 2;
  }
  if (result.error) {
    put("~/",Error); put(path,Error);
    if (result.row) { put(":",Error); integer((i32)result.row); }
    put(": ",Error); put(result.error,Error); put("\n");
    return 1;
  }
  if (!startup && domain.clear && clear_display()<0) { return 1; }
  return 0;
}
}
