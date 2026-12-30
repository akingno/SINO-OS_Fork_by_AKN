#pragma once
#include "../platform/include/directory_walk.h"
#include "../platform/include/name_match.h"
#include "find_args.h"

namespace finding {
inline int run(const CommandView& cli,int root,file_commands::Report report) {
  const bool base=cli.argc>=3 && streq(cli.argv[1],"--cwd");
  Options opts;
  if (!parse(cli.argc,cli.argv,opts,base?3:1)) { return S_INVALID; }
  static pavonis::walk::Workspace workspace;
  pavonis::file_v2::NativeTransport transport;
  pavonis::file_v2::Client client(transport);
  using namespace pavonis::walk;
  bool failed=false;
  auto visit=[&](const Visit& item) {
    if (item.event==Event::Error) {
      if (report) { report(item.path,item.error); }
      failed=true;
      return Action::Continue;
    }
    const bool dir=item.event==Event::Enter;
    if (!dir && item.event!=Event::Entry) { return Action::Continue; }
    const bool selected=opts.type=='d' ? dir : item.kind==DirectoryKindV2::Regular;
    if ((!opts.type || selected) &&
        (!opts.pattern || pavonis::names::match(opts.pattern,strlen(opts.pattern),item.name))) {
      if (put(item.path)<0 || put("\n")<0) { return Action::Stop; }
    }
    return dir && item.depth>=opts.depth ? Action::Prune : Action::Continue;
  };
  const int rc=tree(client,root,base?cli.argv[2]:"",opts.path,workspace,visit);
  return failed ? file_commands::Partial : rc;
}
}
