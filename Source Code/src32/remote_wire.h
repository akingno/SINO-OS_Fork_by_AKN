#pragma once
// v1. All integer fields little endian on i386. Buffers are caller-owned.
namespace wire {
enum Type { Hello=1, Ready, LogFrame, Command, Out, Err, Done, Put, Get, Ack, Data, Fin, Result, Cancel, Reject, Busy, Path,
            DeployInfo, Install, Inspect, InstallState, LocalDecision, Catalog, Instance };
struct __attribute__((packed)) Packet {
  u8 version,type;
  u16 flags;
  u64 session;
  u32 id,seq;
  u16 length;
  u8 body[1028];
};
static_assert(sizeof(Packet)==1050);
inline u32 crc(u32 value,const void* data,u32 n) {
  auto p=(const u8*)data;
  value=~value;
  while(n--) {
    value^=*p++;
    for(int i=0;i<8;i++) value=(value>>1)^(0xedb88320u & (0u-(value&1)));
  }
  return ~value;
}
inline u32 encode(Packet& p,u8* dest) {
  u8* src=(u8*)&p;
  u32 count=22+p.length, sum=crc(0,src,count);
  for(int i=0;i<4;i++) src[count++]=(u8)(sum>>(8*i));
  u32 n=0;
  dest[n++]=126;
  for(u32 i=0;i<count;i++) {
    u8 c=src[i];
    if(c==126 || c==125){dest[n++]=125;c^=32;}
    dest[n++]=c;
  }
  dest[n++]=126;
  return n;
}
}
