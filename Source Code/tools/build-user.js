const fs=require('node:fs'),path=require('node:path'),{execFileSync:run}=require('node:child_process');
const root=path.resolve(__dirname,'..'),out=path.join(root,'build32','user'),tc=path.dirname(require('./host-tools').tool('gcc'));fs.mkdirSync(out,{recursive:true});
// Use inline page probes for the SNX guard and omit the Windows stack helper.
const flags=['-m32','-march=i386','-std=c++17','-Os','-gdwarf-4','-fno-omit-frame-pointer','-ffreestanding','-fno-builtin','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics','-fno-pic','-fno-pie','-fno-stack-protector','-fno-asynchronous-unwind-tables','-mno-stack-arg-probe','-fstack-clash-protection','-mno-sse','-mno-mmx','-mpreferred-stack-boundary=2','-mincoming-stack-boundary=2','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-misleading-indentation','-Wno-register','-Wno-missing-field-initializers'];
function command(exe,args){run(exe,args,{cwd:root,stdio:'inherit'});}
command(path.join(root,'tools/nasm-3.02/nasm.exe'),['-f','win32','user/entry.asm','-o',path.join(out,'entry.o')]);
const apps = require('./user-programs').programs(process.argv[2]?.toLowerCase() === 'true').compile;
function compileUser(source, object, defines = []) {
 command(path.join(tc, 'g++.exe'), [
  ...flags, '-I', 'user', ...defines, '-c', source, '-o', object
 ]);
}
const runtimeObject = path.join(out, 'runtime.o');
compileUser('user/runtime.cpp', runtimeObject);
for (const [name, source, mode] of apps) {
 const mainObject = path.join(out, `${name}.o`);
 const defines = [`-DMODE=${mode}`];
 if (name === 'gsh' && process.argv[2]?.toLowerCase() === 'true') defines.push('-DSINO_SHELL_BRIDGE');
 compileUser(source, mainObject, defines);
 const extra=[];
 if(name==='fstest'){const object=path.join(out,'file-io-probe.o');compileUser('tests/guest/file_io_probe.cpp',object);extra.push(object);}
 if(name==='probe'){
  for (const component of ['scheduler', 'event', 'thread', 'pid']) {
   const object = path.join(out, `probe-${component}.o`);
   compileUser(`tests/guest/${component}_probe.cpp`, object);
   extra.push(object);
  }
 }
 if (name === 'nettest') {
  const object = path.join(out, 'nettest-netlib.o');
  compileUser('user/netlib.cpp', object);
  extra.push(object);
 }
 const exe=path.join(out,`${name}.exe`),bin=path.join(out,`${name}.snx`);
 command(path.join(tc,'ld.exe'),['-m','i386pe','--image-base','0x3fff0000','--disable-reloc-section','--disable-dynamicbase','--no-insert-timestamp','-T','user/linker.ld',path.join(out,'entry.o'),runtimeObject,mainObject,...extra,'-o',exe]);
 command(path.join(tc,'objcopy.exe'),['-O','binary',exe,bin]);
 const symbols={};for(const line of run(path.join(tc,'nm.exe'),['-n',exe],{encoding:'utf8'}).split('\n')){const m=line.match(/^([0-9a-f]+) [A-Za-z] (\w+)\s*$/);if(m)symbols[m[2]]=parseInt(m[1],16)-0x40000000;}
 for(const key of ['_user_start','___user_data','___user_end'])if(!Number.isInteger(symbols[key])||symbols[key]<0)throw Error('Missing/invalid native link symbol '+key);
 const bytes=fs.readFileSync(bin);bytes.writeUInt32LE(bytes.length,8);bytes.writeUInt32LE(symbols._user_start,12);bytes.writeUInt32LE(symbols.___user_data,16);bytes.writeUInt32LE(symbols.___user_end,20);
 if(bytes.readUInt32LE(4)!==2||bytes.length>0x1000000||symbols.___user_end>0x1000000)throw Error('Native image exceeds resource limits');fs.writeFileSync(bin,bytes);console.log(`Native ${name}.snx: ${bytes.length} bytes, memory ${symbols.___user_end}`);
}
