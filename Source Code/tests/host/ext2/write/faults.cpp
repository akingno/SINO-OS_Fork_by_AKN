#define EXT2_WRITE_SUPPORT_ONLY
#include "backend.cpp"
enum class FaultOperation { Create,Directory,Remove,Rename,Truncate,Stage,Reclaim,Commit };
static u32 exercise(const std::string& dir,FaultOperation op,const char* name,u32 fail,bool read_failure=false) {
  Writable f(dir); NodeRef file; make(f,f.root,"matrix-file",file); put(file,500000,"matrix old data");
  if(op!=FaultOperation::Commit) f.commit();
  ReleaseFence fence; ReclaimSink sink(fence); BackendCallContext call{sink,&f.mount};
  if(op==FaultOperation::Reclaim) { erase(f,f.root,"matrix-file"); release(file,sink); fence.seal(); assert(fence.inspect().pending==1); }
  const auto before=f.media.bytes;
  const u32 start=read_failure?f.media.reads:f.media.commands;
  if(fail) { if(read_failure) { f.media.fail_read=start+fail; } else { f.media.fail_command=start+fail; } }
  Status result=Status::Ok; NodeRef created; Stage staged;
  {
    Parent source(f,f.root,"matrix-file"),target(f,f.root,"matrix-target");
    if(op==FaultOperation::Create || op==FaultOperation::Directory) {
      NodeKind kind=op==FaultOperation::Directory?NodeKind::Directory:NodeKind::Regular;
      NodeReservation reserve; result=reserve_node(f.root,kind,reserve);
      if(result==Status::Ok) result=create(target.path,kind,reserve,created,true,nullptr,&call);
      release(reserve);
    } else if(op==FaultOperation::Remove) result=remove(source.path,NodeKind::Regular,&call);
    else if(op==FaultOperation::Rename) result=rename(source.path,target.path,&call);
    else if(op==FaultOperation::Truncate) result=truncate(file,17,&call);
    else if(op==FaultOperation::Stage) result=stage(target.path,Expectation::Absent,nullptr,0,staged,&call);
    else if(op==FaultOperation::Reclaim) {
      f.drain(true); const auto state=fence.inspect(); result=state.error;
      assert(!state.pending);
      // The failed job must remain available for repair after its fence completes.
      if(fail) { assert(state.error==Status::Io && f.fs.writer->session.repair_records); }
    }
    else { u64 sequence=0; result=vfs::commit(f.root,sequence); assert((result==Status::Ok)==(sequence!=0)); }
  }
  const u32 commands=(read_failure?f.media.reads:f.media.commands)-start;
  f.media.fail_read=0;
  if(!fail) OK(result);
  else {
    EQ(result,Status::Io);
    if(read_failure && wr::guard(f.fs)==Status::Ok) { assert(f.media.bytes==before); }
    else {
    EQ(wr::guard(f.fs),Status::Io);
    const u32 writes=f.media.writes,flushes=f.media.flushes,reads=f.media.reads;
    NodeStat st{}; EQ(stat(f.root,st),Status::Io); NodeRef out; EQ(lookup(f.root,named("matrix-file"),out),Status::Io);
    u64 sequence=0; EQ(vfs::commit(f.root,sequence),Status::Io);
    assert(f.media.writes==writes && f.media.flushes==flushes && f.media.reads==reads);
    }
  }
  release(staged); release(created); release(file);
  f.drain(fail!=0);
  if(!fail) f.save(dir,std::string("matrix-")+name);
  return commands;
}
int main(int argc,char** argv) {
  assert(argc==2); std::string dir=argv[1];
  const char* names[]={"create-boundaries","mkdir-boundaries","remove-boundaries","rename-boundaries","truncate-boundaries","stage-boundaries","reclaim-boundaries","commit-boundaries"};
  std::ofstream evidence(dir+"/fault-boundaries.txt");
  for(u32 i=0;i<8;++i) {
    const u32 count=exercise(dir,(FaultOperation)i,names[i],0); assert(count>0);
    for(u32 at=1;at<=count;++at) { assert(exercise(dir,(FaultOperation)i,names[i],at)==at); }
    evidence<<names[i]<<" "<<count<<" write/flush boundaries\n";
    const u32 reads=exercise(dir,(FaultOperation)i,names[i],0,true);
    for(u32 at=1;at<=reads;++at) { exercise(dir,(FaultOperation)i,names[i],at,true); }
    evidence<<names[i]<<" "<<reads<<" read boundaries\n";
    backend_pass(names[i]);
  }
}
