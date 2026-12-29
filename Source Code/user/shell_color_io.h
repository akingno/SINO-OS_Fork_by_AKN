#pragma once
#include "replacement.h"

namespace pavonis::colors {
constexpr const char* file="home/user/config/colors.conf";
static char buffer[config::limit+1];

static int create() {
  if (!writable) { return S_READONLY; }
  int dir=OpenAtV2(root,"home/user/config",FS_LOOKUP,OPEN_DIRECTORY|OPEN_CREATE);
  if (dir<0) { return dir; }
  Close(dir);
  const int stage=replacement::stage(root,file,0,{});
  if (stage<0) { return stage; }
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
static config::Result readConfig(bool startup) {
  int fd=OpenAtV2(root,file,FS_READ);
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
  return load(buffer,used,palette);
}
static int update(const char* op,bool startup=false) {
  config::Result result{};
  if (streq(op,"init")) {
    int rc=create();
    if (rc>=0) { put("Created ~/config/colors.conf\n",Success); return 0; }
    result.error=(rc==S_CHANGED || rc==S_EXISTS) ? "already exists" : StatusText(rc);
  } else if (streq(op,"reload")) {
    result=readConfig(startup);
  } else if (streq(op,"reset")) {
    palette=Palette{};
  } else {
    put("usage: colors [init|reload|reset]\n",Error); return 2;
  }
  if (result.error) {
    put("~/config/colors.conf",Error);
    if (result.row) { put(":",Error); integer((i32)result.row); }
    put(": ",Error); put(result.error,Error); put("\n");
    return 1;
  }
  if (!startup) { clear_next=1; }
  return 0;
}
}
