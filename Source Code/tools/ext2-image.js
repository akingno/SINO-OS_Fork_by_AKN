'use strict';
// Deterministic revision-1 ext2 writer. No mount, WSL or external formatter.
const fs = require('node:fs'), path = require('node:path');
function generate({output, capacityBytes, entries = [], system = false}) {
  const BLOCK = system ? 4096 : 1024, PER_GROUP = BLOCK * 8;
  const first = system ? 0 : 1, perBlock = BLOCK / 128;
  if (!Number.isSafeInteger(capacityBytes) || capacityBytes % BLOCK || capacityBytes < 64 * BLOCK || capacityBytes / BLOCK > 0xffffffff) throw Error('Invalid ext2 capacity');
  if (fs.existsSync(output)) throw Error('Output already exists');
  const nodes = new Map();
  nodes.set('/', {path:'/', directory:true, children:[], mode:0o755});
  for (const entry of entries) {
    const name = entry.path;
    if (typeof name !== 'string' || !name.startsWith('/') || name === '/' || name.includes('\\') || name.includes('\0') || Buffer.from(name).toString() !== name || name.split('/').slice(1).some(n => !n || n === '.' || n === '..' || Buffer.byteLength(n) > 255)) throw Error('Invalid image path: ' + name);
    if (nodes.has(name)) throw Error('Duplicate image path: ' + name);
    if (entry.directory && (entry.source !== undefined || entry.data !== undefined)) throw Error('Directory has file content');
    if (!entry.directory && ((entry.source !== undefined) === (entry.data !== undefined))) throw Error('File needs exactly one source or data');
    const mode = entry.mode === undefined ? (entry.directory ? 0o755 : 0o644) : entry.mode;
    if (!Number.isInteger(mode) || mode < 0 || mode > 0o777) throw Error('Invalid mode');
    let data;
    if (!entry.directory) {
      if (entry.source !== undefined) {
        if (!fs.lstatSync(entry.source).isFile()) throw Error('Source must be a regular file');
        data = fs.readFileSync(entry.source);
      } else { if (!Buffer.isBuffer(entry.data)) throw Error('data must be a Buffer'); data = entry.data; }
    }
    const reserveBytes = entry.reserveBytes === undefined ? 0 : entry.reserveBytes;
    if (!Number.isSafeInteger(reserveBytes) || reserveBytes < 0 || reserveBytes % BLOCK ||
        reserveBytes > capacityBytes || (reserveBytes && !entry.directory)) throw Error('Invalid directory reserve');
    nodes.set(name, {path:name, directory:!!entry.directory, mode, data, reserveBytes, children:[]});
  }
  for (const name of [...nodes.keys()]) {
    let parent = path.posix.dirname(name);
    while (!nodes.has(parent)) { nodes.set(parent, {path:parent, directory:true, children:[], mode:0o755}); parent = path.posix.dirname(parent); }
  }
  const ordered = [...nodes.values()].sort((a,b) => Buffer.compare(Buffer.from(a.path), Buffer.from(b.path)));
  let nextInode = 11;
  for (const node of ordered) {
    node.ino = node.path === '/' ? 2 : nextInode++;
    if (node.path !== '/') {
      node.parent = nodes.get(path.posix.dirname(node.path));
      if (!node.parent.directory) throw Error('File used as parent');
      node.parent.children.push(node);
    }
  }
  const blocks = capacityBytes / BLOCK, count = Math.ceil((blocks - first) / PER_GROUP), gdtBlocks = Math.ceil(count * 32 / BLOCK);
  const ipg = Math.max(32, Math.ceil(Math.max(nextInode - 1, Math.ceil(blocks / 8)) / count / perBlock) * perBlock);
  if (ipg > PER_GROUP) throw Error('Too many inodes');
  const tableBlocks = ipg / perBlock, groups = [];
  for (let g = 0; g < count; ++g) {
    const start = first + g * PER_GROUP, length = Math.min(PER_GROUP, blocks - start), used = 1 + gdtBlocks + 2 + tableBlocks;
    if (length <= used) throw Error('Capacity cannot hold final group metadata');
    const bitmap = Buffer.alloc(BLOCK, 255), imap = Buffer.alloc(BLOCK, 255);
    for (let i = used; i < length; ++i) bitmap[i >> 3] &= ~(1 << (i & 7));
    for (let i = 0; i < ipg; ++i) imap[i >> 3] &= ~(1 << (i & 7));
    groups.push({start,length,used,bitmap,imap,free:length-used,ifree:ipg,dirs:0,table:Buffer.alloc(tableBlocks*BLOCK)});
  }
  function inodeSlot(ino) {
    const g = groups[Math.floor((ino-1)/ipg)], index = (ino-1)%ipg;
    if (!g) throw Error('Inode capacity exceeded');
    g.imap[index >> 3] |= 1 << (index & 7); --g.ifree;
    return g.table.subarray(index*128,(index+1)*128);
  }
  for (let i = 1; i <= 10; ++i) inodeSlot(i);
  const writes = [];
  let allocationGroup = 0;
  function allocate(data) {
    while (allocationGroup < count && !groups[allocationGroup].free) ++allocationGroup;
    if (allocationGroup === count) throw Error('ext2 image capacity exceeded');
    const g = groups[allocationGroup], index = g.used++;
    g.bitmap[index >> 3] |= 1 << (index & 7); --g.free;
    const block = g.start + index; writes.push([block, data]); return block;
  }
  for (const node of ordered) {
    const g = groups[Math.floor((node.ino-1)/ipg)];
    const inode = node.ino === 2 ? g.table.subarray(128,256) : inodeSlot(node.ino);
    if (node.directory) {
      ++g.dirs;
      const items = [{name:'.',node}, {name:'..',node:node.parent || node}, ...node.children.map(child => ({name:path.posix.basename(child.path),node:child}))];
      const buffers = []; let buffer = Buffer.alloc(BLOCK), pos = 0, previous = 0;
      for (const item of items) {
        const name = Buffer.from(item.name), length = (8 + name.length + 3) & ~3;
        if (pos + length > BLOCK) { buffer.writeUInt16LE(BLOCK-previous,previous+4); buffers.push(buffer); buffer = Buffer.alloc(BLOCK); pos = 0; }
        previous = pos; buffer.writeUInt32LE(item.node.ino,pos); buffer.writeUInt16LE(length,pos+4); buffer[pos+6] = name.length; buffer[pos+7] = item.node.directory ? 2 : 1; name.copy(buffer,pos+8); pos += length;
      }
      buffer.writeUInt16LE(BLOCK-previous,previous+4); buffers.push(buffer);
      while (buffers.length * BLOCK < (node.reserveBytes || 0)) {
        const empty = Buffer.alloc(BLOCK); empty.writeUInt16LE(BLOCK,4); buffers.push(empty);
      }
      node.data = Buffer.concat(buffers);
    }
    if (node.data.length > 0x7fffffff) throw Error('Generator file size exceeds supported 2 GiB profile');
    inode.writeUInt16LE((node.directory ? 0x4000 : 0x8000) | node.mode,0);
    inode.writeUInt32LE(node.data.length,4);
    inode.writeUInt16LE(node.directory ? 2 + node.children.filter(n=>n.directory).length : 1,26);
    let position = 0, allocated = 0;
    function dataBlock() { const data = node.data.subarray(position,position+BLOCK); position += data.length; ++allocated; return allocate(data); }
    function indirect(level) {
      const pointers = Buffer.alloc(BLOCK); ++allocated; const key = allocate(pointers);
      for (let i = 0; i < BLOCK / 4 && position < node.data.length; ++i) pointers.writeUInt32LE(level === 1 ? dataBlock() : indirect(level-1),i*4);
      return key;
    }
    for (let i = 0; i < 12 && position < node.data.length; ++i) inode.writeUInt32LE(dataBlock(),40+i*4);
    for (let level = 1; level <= 3 && position < node.data.length; ++level) inode.writeUInt32LE(indirect(level),84+level*4);
    inode.writeUInt32LE(allocated*(BLOCK/512),28);
  }
  const sb = Buffer.alloc(BLOCK), gdt = Buffer.alloc(gdtBlocks*BLOCK);
  sb.writeUInt32LE(ipg*count,0); sb.writeUInt32LE(blocks,4);
  sb.writeUInt32LE(groups.reduce((n,g)=>n+g.free,0),12); sb.writeUInt32LE(groups.reduce((n,g)=>n+g.ifree,0),16);
  sb.writeUInt32LE(first,20); sb.writeUInt32LE(system?2:0,24); sb.writeUInt32LE(system?2:0,28); sb.writeUInt32LE(PER_GROUP,32); sb.writeUInt32LE(PER_GROUP,36); sb.writeUInt32LE(ipg,40);
  sb.writeUInt16LE(0xffff,54); sb.writeUInt16LE(0xef53,56); sb.writeUInt16LE(1,58); sb.writeUInt16LE(1,60);
  sb.writeUInt32LE(1,76); sb.writeUInt32LE(11,84); sb.writeUInt16LE(128,88); sb.writeUInt32LE(2,96);
  // Content-derived UUID and fixed zero timestamps make host paths/mtime irrelevant.
  const digest = require('node:crypto').createHash('sha256').update(String(capacityBytes));
  for (const n of ordered) digest.update(n.path+'\0'+n.mode+'\0'+Number(n.directory)+'\0'+n.data.length+'\0').update(n.data);
  digest.digest().copy(sb,104,0,16); sb.write(system ? 'PAVO-SYSTEM' : 'PAVO',120,'ascii');
  groups.forEach((g,i) => {
    const offset = i*32; gdt.writeUInt32LE(g.start+1+gdtBlocks,offset); gdt.writeUInt32LE(g.start+2+gdtBlocks,offset+4); gdt.writeUInt32LE(g.start+3+gdtBlocks,offset+8);
    gdt.writeUInt16LE(g.free,offset+12); gdt.writeUInt16LE(g.ifree,offset+14); gdt.writeUInt16LE(g.dirs,offset+16);
  });
  fs.mkdirSync(path.dirname(path.resolve(output)),{recursive:true});
  const temporary = output+'.tmp-'+process.pid+'-'+require('node:crypto').randomBytes(8).toString('hex');
  let fd;
  try {
    fd = fs.openSync(temporary,'wx'); fs.ftruncateSync(fd,capacityBytes);
    function write(block,data) { let done=0; while(done<data.length) { const n=fs.writeSync(fd,data,done,data.length-done,block*BLOCK+done); if(!n) throw Error('Short image write'); done+=n; } }
    for (const [block,data] of writes) write(block,data);
    groups.forEach((g,i)=>{ sb.writeUInt16LE(i,90); write(g.start,system && !i ? Buffer.concat([Buffer.alloc(1024),sb.subarray(0,1024)]) : sb); write(g.start+1,gdt); write(g.start+1+gdtBlocks,g.bitmap); write(g.start+2+gdtBlocks,g.imap); write(g.start+3+gdtBlocks,g.table); });
    fs.fsyncSync(fd); fs.closeSync(fd); fd=undefined;
    // Atomic no-clobber publication, including a competing output creator.
    fs.linkSync(temporary,output);
  } finally { if(fd!==undefined) fs.closeSync(fd); if(fs.existsSync(temporary)) fs.unlinkSync(temporary); }
  return {capacityBytes,files:ordered.filter(n=>!n.directory).length,uuid:sb.subarray(104,120).toString('hex')};
}
module.exports = {generate};
if (require.main === module) {
  if (process.argv.length !== 4) throw Error('Usage: node ext2-image.js manifest.json output.img');
  const manifestPath = path.resolve(process.argv[2]), spec = JSON.parse(fs.readFileSync(manifestPath,'utf8'));
  for (const entry of spec.entries || []) if(entry.source !== undefined) entry.source = path.resolve(path.dirname(manifestPath),entry.source);
  console.log(JSON.stringify(generate({...spec,output:path.resolve(process.argv[3])})));
}
