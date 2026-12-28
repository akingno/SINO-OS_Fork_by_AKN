#pragma once

namespace order_filters {
constexpr int SortFull=6, LineFull=7;
constexpr u32 Budget=8u*1024*1024;
constexpr u32 LineLimit=Budget/2;
// Reserve room for the existing input block and gcmd's file writer.
constexpr u32 SortSpace=Budget-sizeof(file_commands::buffer)-STREAM_IO_MAX;

// Keys exclude exactly one final LF. CR, NUL and bytes above 127 compare
// as ordinary unsigned bytes, independently of terminal display filtering.
inline int compare(const u8* a,u32 na,const u8* b,u32 nb) {
  for (u32 i=0;i<na && i<nb;++i)
    if (a[i]!=b[i]) return (int)a[i]-(int)b[i];
  return (na>nb)-(na<nb);
}

template<class Read,class Output>
int uniq(Read read,Output& out,u8* space,bool count) {
  u8 *group=space, *line=space+LineLimit;
  u32 saved=0, used=0;
  u64 copies=0;
  auto flush=[&]() {
    if (count) out.number(copies,' ');
    return out.data(group,saved);
  };
  auto* block=file_commands::buffer;
  for (;;) {
    int n=read(block,sizeof(file_commands::buffer));
    if (n<0) return n;
    for (int i=0;i<n || (!n && used);++i) {
      if (n) {
        if (used==LineLimit) return LineFull;
        line[used++]=block[i];
        if (block[i]!='\n') continue;
      }
      if (copies && !compare(group,saved-(group[saved-1]=='\n'),line,used-(line[used-1]=='\n'))) {
        if (copies==~0ull) return S_LIMIT;
        ++copies;
      } else {
        if (copies && flush()<0) return out.error;
        u8* previous=group;
        group=line;
        line=previous;
        saved=used;
        copies=1;
      }
      used=0;
    }
    if (!n) return copies ? flush() : S_OK;
  }
}

struct Row { u32 start, size; };
constexpr u32 IndexBytes=2*sizeof(Row);
static_assert(SortSpace%alignof(Row)==0 && SortSpace<0x40000000u,"bounded merge spans");

// Bottom-up merges leave the bytes in place. Ties always take the left
// record, including when reverse order is requested.
inline Row* mergeRows(const u8* data,Row* rows,Row* scratch,u32 count,bool reverse) {
  for (u32 width=1;width<count;width*=2) {
    for (u32 begin=0;begin<count;begin+=2*width) {
      const u32 middle=begin+width<count ? begin+width : count;
      const u32 end=begin+2*width<count ? begin+2*width : count;
      u32 left=begin, right=middle;
      for (u32 dest=begin;dest<end;++dest) {
        bool takeLeft=right==end;
        if (left<middle && right<end) {
          const Row a=rows[left], b=rows[right];
          int cmp=compare(data+a.start,a.size,data+b.start,b.size);
          takeLeft=reverse ? cmp>=0 : cmp<=0;
        }
        scratch[dest]=takeLeft ? rows[left++] : rows[right++];
      }
    }
    Row* temp=rows;
    rows=scratch;
    scratch=temp;
  }
  return rows;
}

template<class Read,class Output>
int sort(Read read,Output& out,u8* space,bool reverse) {
  u32 used=0, count=0;
  auto* block=file_commands::buffer;
  for (;;) {
    int n=read(block,sizeof(file_commands::buffer));
    if (n<0) return n;
    if (!n) break;
    if ((u32)n>SortSpace-used) return SortFull;
    for (int i=0;i<n;++i) if (block[i]=='\n') ++count;
    memcpy(space+used,block,n);
    used+=(u32)n;
    if (count>(SortSpace-used)/IndexBytes) return SortFull;
  }
  if (!used) return S_OK;
  if (space[used-1]!='\n') {
    if (used==SortSpace) return SortFull;
    space[used++]='\n';
    ++count;
  }
  // Check the division before multiplying. Both index arrays occupy the
  // aligned end of the same mapping, with no temporary growth allocation.
  if (count>(SortSpace-used)/IndexBytes) return SortFull;
  auto* rows=reinterpret_cast<Row*>(space+SortSpace-count*IndexBytes);
  u32 start=0, index=0;
  for (u32 i=0;i<used;++i) {
    if (space[i]!='\n') continue;
    rows[index++]={start,i-start};
    start=i+1;
  }
  rows=mergeRows(space,rows,rows+count,count,reverse);
  // Reuse the input block to avoid a pipe write per short line.
  u32 pending=0;
  for (u32 i=0;i<count;++i) {
    const Row row=rows[i];
    u32 bytes=row.size+1;
    if (bytes>sizeof(file_commands::buffer)-pending && pending) {
      if (out.data(block,pending)<0) return out.error;
      pending=0;
    }
    if (bytes>=sizeof(file_commands::buffer)) {
      if (out.data(space+row.start,bytes)<0) return out.error;
    } else {
      memcpy(block+pending,space+row.start,bytes);
      pending+=bytes;
    }
  }
  return pending ? out.data(block,pending) : S_OK;
}

template<class Output>
int execute(int file,u32 input,Output& out,const filter_args::Inputs& args) {
  const bool grouping=args.command==filter_args::Kind::Uniq;
  // One demand-paged mapping: only the data and indexes touched are resident.
  u32 address=AnonMap(grouping ? Budget : SortSpace);
  int rc=AnonMapStatus(address);
  if (rc<0) return rc;
  auto* space=reinterpret_cast<u8*>(address);
  u64 offset=0;
  auto read=[&](u8* buffer,u32 bytes) {
    if (!file) return StreamReadBlocking(input,buffer,bytes,0);
    int n=FileReadAtV2(file,offset,buffer,bytes);
    if (n>0) offset+=(u32)n;
    return n;
  };
  rc=grouping ? uniq(read,out,space,args.count) : sort(read,out,space,args.reverse);
  int released=AnonUnmap(space);
  return rc==S_OK ? released : rc;
}
}
