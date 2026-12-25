// Host-only oracle: Linux find/sha256sum output is independent of the decoder.
struct TreeRow {
  char type; u64 key, links, uid, gid, mode, size, blocks, mtime, ctime;
  std::string path, target;
};
static std::vector<TreeRow> manifest(const std::string& dir,const std::string& name) {
  std::ifstream input(dir+"/"+name+"-tree.nul",std::ios::binary);assert(input.good());
  std::vector<TreeRow> rows;std::string s[12];
  while(std::getline(input,s[0],'\0')) {
    for(u32 i=1;i<12;++i)assert(bool(std::getline(input,s[i],'\0')));
    rows.push_back({s[0][0],std::stoull(s[1]),std::stoull(s[2]),std::stoull(s[3]),std::stoull(s[4]),std::stoull(s[5],nullptr,8),std::stoull(s[6]),std::stoull(s[7]),std::stoull(s[8]),std::stoull(s[9]),s[10],s[11]});
  }
  assert(!rows.empty());return rows;
}
static NodeKind expected_kind(char type) {
  return type=='f'?NodeKind::Regular:type=='d'?NodeKind::Directory:type=='l'?NodeKind::Symlink:NodeKind::Other;
}
static u64 le64(const u8* p) {return le(p)|(u64)le(p+4)<<32;}
static void named_node(const MountRef& mount,const std::string& path,NodeRef& result) {
  OK(vfs::root(mount,result));size_t at=0;
  while(at<path.size()) {
    auto end=path.find('/',at);if(end==std::string::npos)end=path.size();NodeRef next;
    OK(vfs::lookup(result,{path.data()+at,(u32)(end-at)},next));release(result);OK(retain(next,result));release(next);at=end+1;
  }
}
static void tree_check(Media& medium,const std::string& dir,const std::string& name) {
  auto rows=manifest(dir,name);ext::Filesystem f;OK(ext::open(view(medium),f));
  volume::ProbeInfo info;OK(ext::inspect(nullptr,view(medium),info));
  std::ifstream meta(dir+"/"+name+"-meta.bin",std::ios::binary);u8 expected[24];assert(bool(meta.read(reinterpret_cast<char*>(expected),24)));
  assert(info.format_bytes==le64(expected+16));assert(info.has_uuid==(f.revision!=0));
  if(info.has_uuid)assert(!std::memcmp(info.uuid.bytes,expected,16));
  MountRef mount;OK(register_backend(ext::operations(),&f,true,mount));
  for(const auto& row:rows) {
    NodeRef node;named_node(mount,row.path,node);
    u64 key=detail::Access::get(node)->key;assert(key==row.key);
    BackendStat st{};OK(ext::operations().stat(&f,key,st));
    assert(st.kind==expected_kind(row.type)&&st.links==row.links&&st.uid==row.uid&&st.gid==row.gid&&st.mode==row.mode);
    assert(st.size==row.size&&st.allocated_bytes==row.blocks*512&&st.modify_time==row.mtime&&st.change_time==row.ctime);
    if(row.type=='d') {
      std::map<std::string,std::pair<u64,u32>> wanted;
      for(const auto& child:rows) {
        if(child.path.empty())continue;
        auto slash=child.path.rfind('/');std::string parent=slash==std::string::npos?"":child.path.substr(0,slash);
        if(parent==row.path)wanted.emplace(slash==std::string::npos?child.path:child.path.substr(slash+1),std::make_pair(child.key,(f.incompat&2)?(u32)expected_kind(child.type):0u));
      }
      for(u32 capacity:{65536u,288u}) {
        std::vector<u8> buffer(capacity);std::map<std::string,std::pair<u64,u32>> actual;DirectoryProgress p{};u64 cookie=0;
        u32 calls=0;
        do {
          assert(++calls<10000);OK(read_directory(node,cookie,buffer.data(),capacity,p));assert(p.done||p.cursor>cookie);cookie=p.cursor;
          for(u32 at=0;at<p.used;at+=le(buffer.data()+at+16)) {
            const u8* record=buffer.data()+at;u32 length=record[20]|(u32)record[21]<<8;
            assert(actual.emplace(std::string(reinterpret_cast<const char*>(record+24),length),std::make_pair(le64(record),(u32)record[22])).second);
          }
        }while(!p.done);
        assert(actual==wanted);
      }
    }else if(row.type=='f'&&row.path!="sparse") {
      std::vector<u8> contents;u8 buffer[65536];u64 offset=0;
      while(offset<row.size){auto r=vfs::read_at(node,offset,buffer,sizeof(buffer));OK(r.status);assert(r.bytes);contents.insert(contents.end(),buffer,buffer+r.bytes);offset+=r.bytes;}
      assert(offset==row.size);auto eof=vfs::read_at(node,offset,buffer,1);OK(eof.status);assert(!eof.bytes);
      if(!contents.empty()){std::ofstream out(dir+"/actual-"+name+"-"+std::to_string(key)+".bin",std::ios::binary);out.write(reinterpret_cast<char*>(contents.data()),contents.size());assert(out.good());}
    }else if(row.type!='d'&&row.type!='f') {
      u8 buffer[4];EQ(ext::operations().read_at(&f,key,0,buffer,4).status,Status::NotSupported);
    }
    release(node);
  }
  OK(unregister_backend(mount));ext::close(f);
}
