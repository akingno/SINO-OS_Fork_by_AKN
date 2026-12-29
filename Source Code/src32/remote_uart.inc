// Included inside serial_log. One consumer per FIFO. The interrupt never
// parses a packet or enters the filesystem. THRE services one FIFO burst.
namespace {
u8 rx[4096], tx[2102];
u32 first,available,sent,queued,logSeq;
bool overflow,linked;
wire::Packet logPacket;
void kick() {
  if(sent<queued && (uart::status()&32)) {
    for(u32 i=0;i<burst && sent<queued;i++) uart::send(tx[sent++]);
  }
  outb(uart::base+1,sent<queued?3:1);
}
void logBurst() {
  if(sent<queued || !size) return;
  logPacket.version=1;
  logPacket.type=wire::LogFrame;
  logPacket.seq=logSeq++;
  logPacket.length=size>128?128:size;
  for(u32 i=0;i<logPacket.length;i++) {
    logPacket.body[i]=buffer[head];
    head=(head+1)%capacity;
    --size;
  }
  sent=0;
  queued=wire::encode(logPacket,tx);
  kick();
}
}
void interrupt() {
  if(mode!=Mode::Queued) return;
  (void)inb(uart::base+2);
  for(u32 i=0;i<64;i++) {
    u8 status=uart::status();
    if(status==255 || !(status&1)) break;
    u8 ch=inb(uart::base);
    if(available==sizeof(rx) || (status&30)) overflow=true;
    else {rx[(first+available)%sizeof(rx)]=ch; ++available;}
  }
  kick();
}
int receive(u8* data,u32 n) {
  sync::IrqGuard guard;
  if(overflow) { overflow=false; available=0; return -1; }
  if(n>available)n=available;
  for(u32 i=0;i<n;i++) { data[i]=rx[first]; first=(first+1)%sizeof(rx); }
  available-=n;
  return n;
}
int transmit(const u8* data,u32 n) {
  sync::IrqGuard guard;
  if(mode!=Mode::Queued) return -1;
  if(sent<queued) return 0;
  linked=true;
  for(u32 i=0;i<n;i++) tx[i]=data[i];
  sent=0;
  queued=n;
  kick();
  return n;
}
