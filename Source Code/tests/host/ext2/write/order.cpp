#define EXT2_WRITE_SUPPORT_ONLY
#include "backend.cpp"
static const char* names[]={"append","grow","create","mkdir","mkdir-expand","publish-absent","replace","replace-attributes","remove","hardlink-remove","rmdir","rename","rename-sector","rename-directory"};
static void bytes_file(const std::string& path,const std::string& bytes) {
  std::ofstream out(path,std::ios::binary); out.write(bytes.data(),bytes.size()); assert(out.good());
}
static void order_case(const std::string& dir,u32 op) {
  Writable f(dir,op==7?"attrs":"ext2-1024"); NodeRef a,b,file;
  make(f,f.root,"order-a",a,NodeKind::Directory); make(f,f.root,"order-b",b,NodeKind::Directory);
  { NodeRef anchor; make(f,f.root,"order-anchor",anchor); put(anchor,0,"unrelated committed bytes\n"); release(anchor); }
  std::string old(900,'A'),fresh(1800,'B'),source="/order-a/old",target="/order-a/new";
  const bool directory=op==10 || op==13;
  if(op==7 || op==9) {
    OK(lookup(f.root,named("hello"),file)); old=get(file,0,65536); source="/hello";
  } else if(op!=2 && op!=3 && op!=4 && op!=5) {
    make(f,a,"old",file,directory?NodeKind::Directory:NodeKind::Regular);
    if(directory) { NodeRef inside; make(f,file,"inside",inside); put(inside,0,old); release(inside); }
    else { put(file,0,old); }
    if(op==10) { erase(f,file,"inside"); f.drain(); }
  }
  std::string newname="new";
  if(op==4) {
    for(u32 i=0;i<3;++i) { NodeRef n; std::string name(255,(char)('a'+i)); make(f,a,name.c_str(),n); release(n); }
    newname=std::string(255,'z'); target="/order-a/"+newname;
  }
  if(op==12) {
    for(u32 i=0;i<3;++i) { NodeRef n; std::string name(144,(char)('d'+i)); make(f,b,name.c_str(),n); release(n); }
    // . and .. occupy 24 bytes; 3 * 152 puts the visibility field at 480,
    // while the following name crosses the 512-byte sector boundary.
    newname=std::string(80,'x');
  }
  if(op>=11) { target="/order-b/"+newname; }
  if(op==0) { fresh=old+fresh; target=source; }
  if(op==1) { fresh=old+std::string(1500,0); target=source; }
  if(op==2) { fresh.clear(); }
  if(op==6 || op==7) { target=source; }
  if(op==6) {
    for(u32 i=0;i<8;++i) {
      NodeRef padding; const std::string name="inode-gap-"+std::to_string(i);
      make(f,a,name.c_str(),padding); release(padding);
    }
  }
  Stage staged;
  if(op>=5 && op<=7) {
    Parent p(f,op==7?f.root:a,op==5?"new":op==7?"hello":"old"); NodeStat st{};
    if(file.valid()) { OK(stat(file,st)); }
    OK(stage(p.path,op==5?Expectation::Absent:Expectation::Present,op==5?nullptr:&file,st.change,staged));
    if(op==6) {
      StageInfo info{}; OK(stage_info(staged,info)); NodeStat parent{}; OK(stat(a,parent));
      const u64 old_block=wr::inode_offset(f.fs,(u32)st.identity.object_key)/f.fs.block_size;
      assert(old_block!=wr::inode_offset(f.fs,(u32)info.identity.object_key)/f.fs.block_size);
      assert(old_block!=wr::inode_offset(f.fs,(u32)parent.identity.object_key)/f.fs.block_size);
    }
    OK(write_at(staged,0,fresh.data(),fresh.size()).status);
  }
  f.drain(); f.commit();
  const std::string prefix=dir+"/order-"+names[op];
  bytes_file(prefix+"-old",old); bytes_file(prefix+"-new",fresh);
  { std::ofstream out(prefix+".meta"); out<<op<<"\n"<<source<<"\n"<<target<<"\n"; }
  f.dump(dir,std::string("order-")+names[op]+"-base");
  std::ofstream trace(prefix+".trace",std::ios::binary); f.media.trace=&trace;
  if(op==0) { OK(append(file,fresh.data()+old.size(),fresh.size()-old.size()).status); }
  else if(op==1) { OK(truncate(file,fresh.size())); }
  else if(op>=2 && op<=4) { NodeRef n; make(f,a,newname.c_str(),n,op==2?NodeKind::Regular:NodeKind::Directory); release(n); }
  else if(op>=5 && op<=7) { OK(publish(staged)); }
  else if(op==8 || op==9) { erase(f,op==9?f.root:a,op==9?"hello":"old"); }
  else if(op==10) { erase(f,a,"old",NodeKind::Directory); }
  else { Parent from(f,a,"old"),to(f,b,newname.c_str()); OK(rename(from.path,to.path)); }
  f.media.trace=nullptr; trace.close(); assert(trace.good());
  release(staged); release(file); release(a); release(b); f.drain(); f.commit();
}
int main(int argc,char** argv) {
  assert(argc==2); const std::string dir=argv[1];
  for(u32 op=0;op<14;++op) { order_case(dir,op); backend_pass((std::string("order.")+names[op]).c_str()); }
}
