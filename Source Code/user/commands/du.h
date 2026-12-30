#pragma once
#include "du_args.h"
namespace disk_usage {
inline int run(const CommandView& cli,int root,file_commands::Report report) {
  const bool base=cli.argc>=3 && streq(cli.argv[1],"--cwd");
  Options opts{};
  if (!parse(cli.argc,cli.argv,opts,base?3:1)) { return S_INVALID; }
  using namespace pavonis::walk;
  static u64 totals[FILE_V2_PATH_BYTES/2+1];
  bool failed=false;
  u32 i=opts.first;
  do {
    const char* name=i<cli.argc ? cli.argv[i] : ".";
    char* path=file_commands::target;
    int rc=file_commands::resolve(base?cli.argv[2]:"",name,path);
    if (rc) {
      if (report) { report(name,rc); }
      failed=true;
      continue;
    }
    auto visit=[&](const Visit& v) {
      int error=v.error;
      u64 value=0;
      if (v.event==Event::Leave) {
        value=totals[v.depth];
      } else if (v.event==Event::Enter || v.event==Event::Entry) {
        const bool dir=v.event==Event::Enter;
        const int h=dir?v.directory:OpenAtV2(root,v.path,FS_READ);
        FileStatV2 stat{};
        error=h<0?h:FileGetStatV2(h,&stat);
        if (!dir && h>0) { Close(h); }
        if (!error) {
          value=opts.logical?stat.length:stat.allocated_bytes;
          if (dir) { totals[v.depth]=value; return Action::Continue; }
        }
      } else if (!error) { return Action::Continue; }
      if (!error && v.depth) {
        auto& parent=totals[v.depth-1];
        if (value>~0ull-parent) { error=S_LIMIT; }
        else { parent+=value; }
      }
      if (error) {
        if (report) { report(v.path,error); }
        return Action::Stop;
      }
      if (!v.depth || v.event==Event::Leave) {
        char number[21];
        process_number(value,number);
        if (put(number)<0 || put("\t")<0 || put(v.depth?file_commands::displayPath(v.path,name,base?cli.argv[2]:""):name)<0 || put("\n")<0) {
          return Action::Stop;
        }
      }
      return Action::Continue;
    };
    if (file_commands::walkTree(root,"",path,visit)) { failed=true; }
  } while (++i<cli.argc);
  return failed?file_commands::Partial:S_OK;
}
}
