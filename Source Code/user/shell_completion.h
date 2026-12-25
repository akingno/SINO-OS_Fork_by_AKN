#ifndef SINO_SHELL_COMPLETION_H
#define SINO_SHELL_COMPLETION_H
#include "fs_client.h"
namespace sino::shell_completion {
struct Word { u32 begin=0,end=0; bool command=true; char prefix[FILE_V2_PATH_BYTES]{}; };
// Decode only the prefix before the caret, but replace the complete raw word.
// Quotes may be unfinished at the caret. Never normalize filesystem components.
inline int locate(const char* line,u32 length,u32 cursor,Word& out) {
  if(!line||cursor>length){return S_INVALID;}
  u32 at=0,index=0;
  while(at<=length){
    while(at<length&&(line[at]==' '||line[at]=='\t'||line[at]=='>')){
      if(at==cursor){out.begin=out.end=cursor;out.command=index==0;out.prefix[0]=0;return S_OK;}++at;
    }
    u32 begin=at,used=0;char quote=0;
    while(at<length){
      char c=line[at];if(!quote&&(c==' '||c=='\t'||c=='>')){break;}
      u32 source=at++;
      if(!c||(u8)c<32){return S_INVALID;}
      if(c=='\\'&&quote!='\''){
        if(at==length){return S_INVALID;}
        c=line[at++];if((u8)c<32){return S_INVALID;}
        if(cursor==at-1){return S_INVALID;}
      }else if(c=='\''||c=='"'){
        if(!quote){quote=c;continue;}if(quote==c){quote=0;continue;}
      }else if(!quote&&(c=='|'||c=='&'||c==';'||c=='<'||c=='$'||c=='`'||c=='*'||c=='?')){return S_INVALID;}
      if(source<cursor){if(used+1>=sizeof(out.prefix)){return S_NAMETOOLONG;}out.prefix[used++]=c;}
    }
    if(cursor>=begin&&cursor<=at){out.begin=begin;out.end=at;out.command=index==0;out.prefix[used]=0;return S_OK;}
    if(at==length){break;}++index;
  }
  return S_INVALID;
}
}
#endif
