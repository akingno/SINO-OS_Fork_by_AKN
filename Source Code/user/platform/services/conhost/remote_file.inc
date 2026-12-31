// One outstanding block in each direction. Only an identical repeat of
// the last accepted block can elicit its ACK without advancing the stage.
static char path[4096];
static u8 previous[1024],block[1024];
static bool validPath(const char* s) {
  u32 part=0,remaining=0,value=0,min=0;
  for(u32 i=0;;i++) {
    u8 c=s[i];
    if(!c || c=='/') {
      if(remaining || !part || part>255 || (part==1 && s[i-1]=='.') ||
          (part==2 && s[i-1]=='.' && s[i-2]=='.'))return false;
      if(!c)return true;
      part=0;continue;
    }
    ++part;
    if(remaining) {
      if((c&192)!=128)return false;
      value=(value<<6)|(c&63);
      if(!--remaining && (value<min || value>0x10ffff || (value>=0xd800 && value<=0xdfff)))return false;
    } else if(c>=128) {
      if(c<194 || c>244)return false;
      remaining=c<224?1:c<240?2:3;
      min=remaining==1?128:remaining==2?2048:65536;
      value=c&(63>>remaining);
    }
  }
}
struct Transfer {
  Handle dir,file,stage;
  FileStatV2 version{};
  bool put=in.type==Put,replace=in.flags!=0;
  u64 offset=0,total=0;
  u32 seq=0,sum=0,publication=0,lastSize=0,lastType=0,progress=started;
  bool installing=false;
  int wait(u32 begin) {
    while(!elapsed(progress,1500) && (installing || !elapsed(started,60000))) {
      if(elapsed(begin,200))return S_AGAIN;
      if(!next()) {Yield(1);continue;}
      if(interrupted())return S_INTERRUPTED;
      if(in.session!=session || in.id!=request)continue;
      if(in.flags)return S_INVALID;
      if(in.seq==seq && lastType && in.type==lastType) {
        if(lastSize!=in.length)return S_INVALID;
        for(u32 i=0;i<lastSize;i++)if(previous[i]!=in.body[i])return S_INVALID;
        if(!send(Ack,seq,&offset,8))return S_IO;
        continue;
      }
      return S_OK;
    }
    return S_TIMEOUT;
  }
  int receiveBlock() {
    int rc;
    do { rc=wait(StreamTicks()); } while(rc==S_AGAIN);
    if(rc)return rc;
    if(in.seq!=seq+1)return S_INVALID;
    ++seq;progress=StreamTicks();
    lastType=in.type;lastSize=in.length;memcpy(previous,in.body,lastSize);
    return S_OK;
  }
  int open() {
    if(in.length<11)return S_INVALID;
    memcpy(&total,in.body,8);
    if(total>limit || (!put && total))return S_FILETOOLARGE;
    u16 n;
    memcpy(&n,in.body+8,2);
    if(n>=sizeof(path) || n<in.length-10)return S_INVALID;
    u32 got=in.length-10;
    memcpy(path,in.body+10,got);
    while(got<n) {
      offset=got;
      if(!send(Ack,seq,&offset,8))return S_IO;
      int rc=receiveBlock();
      if(rc)return rc;
      if(in.type!=Path || !in.length || got+in.length>n)return S_INVALID;
      memcpy(path+got,in.body,in.length);got+=in.length;
    }
    offset=0;path[n]=0;
    if(strlen(path)!=n)return S_INVALID;
    const char* base="/home/user/";
    if(!put && path[1]=='b')base="/boot/";
    u32 prefix=strlen(base);
    if(n<=prefix)return S_DENIED;
    for(u32 i=0;i<prefix;i++)if(path[i]!=base[i])return S_DENIED;
    const char* relative=path+prefix;
    if(!validPath(relative))return S_INVALID;
    if(put && !writable())return S_READONLY;
    dir.h=OpenAtV2(directory,base[1]=='b'?"boot":"home/user",
      put?(FS_LOOKUP|FS_READ|FS_WRITE|FS_CREATE|FS_REMOVE|FS_COMMIT):(FS_LOOKUP|FS_READ),OPEN_DIRECTORY);
    if(dir.h<0)return dir.h;
    int rc=pavonis::replacement::observe(dir.h,relative,file.h,version);
    if(rc)return rc;
    if(file.h && version.kind!=FILE_REGULAR)return S_ISDIR;
    if(put) {
      if(file.h && !replace)return S_EXISTS;
      stage.h=pavonis::replacement::stage(dir.h,relative,file.h,version);
      return stage.h<0?stage.h:0;
    }
    if(!file.h)return S_NOTFOUND;
    total=version.length;
    return total>limit?S_FILETOOLARGE:0;
  }
  int upload() {
    for(;;) {
      if(!send(Ack,seq,&offset,8))return S_IO;
      int rc=receiveBlock();
      if(rc)return rc;
      u64 at=0;
      if(in.length<8)return S_INVALID;
      memcpy(&at,in.body,8);
      if(at!=offset)return S_INVALID;
      if(in.type==Fin) {
        u32 check;
        if(in.length!=12 || at!=total)return S_INVALID;
        memcpy(&check,in.body+8,4);
        if(check!=sum)return S_CORRUPT;
        if(!writable())return S_READONLY;
        if (installing) { return S_OK; } // FIN acknowledged only after local admission.
        CommitInfoV2 info{};
        rc=FilePublishV2(stage.h,&info);
        if(info.published)publication=1;
        if(rc)return rc;
        publication=1;
        rc=FileCommitV2(stage.h,&info);
        if(rc || !info.durable)return rc?rc:S_IO;
        publication=2;
        return 0;
      }
      u32 bytes=in.length-8;
      if(in.type!=Data || !bytes || offset+bytes>total)return S_INVALID;
      for(u32 done=0;done<bytes;) {
        int n=FileWriteAtV2(stage.h,offset,in.body+8+done,bytes-done);
        if(n<=0)return n?n:S_IO;
        sum=crc(sum,in.body+8+done,n);
        done+=n;offset+=n;
      }
    }
  }
  int download() {
    if(!send(Ack,seq,&total,8))return S_IO;
    lastType=0;
    while(offset<total) {
      u32 bytes=total-offset>1016?1016:(u32)(total-offset);
      int n=FileReadAtV2(file.h,offset,block+8,bytes);
      if(n<=0)return n?n:S_IO;
      memcpy(block,&offset,8);
      ++seq;
      for(int retry=0;;retry++) {
        if(retry==4)return S_TIMEOUT;
        if(!send(Data,seq,block,n+8))return S_IO;
        u32 begin=StreamTicks();
        int rc;
        do { rc=wait(begin); } while(!rc && in.type==Ack && in.seq<seq);
        if(rc==S_AGAIN)continue;
        if(rc)return rc;
        if(in.type!=Ack || in.seq!=seq || in.length!=8)return S_INVALID;
        u64 at;memcpy(&at,in.body,8);
        if(at!=offset+n)return S_INVALID;
        break;
      }
      offset+=n;sum=crc(sum,block+8,n);progress=StreamTicks();
    }
    FileStatV2 end{};
    int rc=FileGetStatV2(file.h,&end);
    if(rc)return rc;
    if(!pavonis::file_v2::same_file(version,end) || end.change!=version.change || end.length!=total)return S_CHANGED;
    memcpy(block,&offset,8);memcpy(block+8,&sum,4);
    return send(Fin,++seq,block,12)?0:S_IO;
  }
  void run() {
    int rc=open();
    if(!rc)rc=put?upload():download();
    stage.close();file.close();dir.close();
    u32 result[]={(u32)rc,(u32)offset,0,sum,publication};
    send(Result,seq,result,sizeof(result));
  }
};
