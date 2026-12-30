'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path');
const {execFileSync}=require('node:child_process');
const builder=require('../../tools/boot-image');
const {tool}=require('../../tools/host-tools');
exports.names=['identity','usb','clone','uuid','short','small','map','space'];

// Replace just the firmware map in a private NASM fixture. Keep the real
// placement loop, BIOS block copy, handoff and page allocator intact.
function customMap(root,image,records) {
    const base=path.resolve(__dirname,'../..');
    const asm=fs.readFileSync(path.join(base,'src32/loader.asm'),'utf8');
    const fixture=asm.replace('.map_done:',[
        '.map_done:', '    mov word [es:0x4f00], '+records.length,
        '    mov si, .entries','    mov di, 0x5000','    mov cx, '+records.length*12,
        '    rep movsw','    jmp .placed','.entries:',
        ...records.map(([start,length,type,attr=1])=>'    dd '+[start,0,length,0,type,attr].join(',')),
        '.placed:'
    ].join('\n'));
    assert.notEqual(fixture,asm);
    fs.writeFileSync(path.join(root,'map.asm'),fixture);
    const flags=Object.entries(require('../../tools/boot-layout')).map(([k,v])=>'-D'+k+'='+v);
    flags.push("-DPAVONIS_VERSION='"+require('../../tools/product-version')+"'");
    execFileSync(path.join(base,'tools/nasm-3.02/nasm.exe'),
        [...flags,'-DPAVONIS_SERIAL_LOG=1','-DPAVONIS_RAM_ONLY=1','-f','bin','map.asm','-o','map.bin'],
        {cwd:root,windowsHide:true});
    const disk=Buffer.from(image);
    fs.readFileSync(path.join(root,'map.bin')).copy(disk,512);
    return disk;
}

exports.tests=({run,read,image,dir,root,report,build})=>{
    assert(build.serialLog,'Build with -RamOnly -SerialLog');
    const serial=name=>fs.readFileSync(path.join(root,name,'serial.bin'),'utf8');
    const bytes=image.length-1048576;
    return {
        identity(){
            const manifest=JSON.parse(read('boot-manifest.json'));
            assert.match(build.buildId,/^ram-/);
            assert.equal(build.imageBytes,image.length);
            assert.equal(build.systemUuid,image.toString('hex',408,424));
            assert.throws(()=>builder.verify(image,manifest,'Auto'),/mismatch/);
            assert.throws(()=>builder.policy('unknown'),/Invalid/);
            assert.throws(()=>builder.verify(image.subarray(0,-512),manifest,'RamOnly'),/mismatch/);
            const wrong=Buffer.from(image);wrong[408]^=1;
            assert.throws(()=>builder.verify(wrong,manifest,'RamOnly'),/mismatch/);
            const symbols=execFileSync(tool('nm'),[path.join(dir,'kernel-normal.exe')],{encoding:'utf8',windowsHide:true});
            assert.doesNotMatch(symbols,/\b_disk_(init|irq|read|write|flush)\b/);
            require('../../tools/hardware/capture').prepare(dir,path.join(root,'capture'));
        },
        async usb(){
            await run('only','usb2',[],'Read-only workspace',['cat /boot/about.txt','See /boot/kernel.txt']);
            const log=serial('only');
            for(const marker of ['LDR ENTER','KERNEL ENTER','PAVONIS storage=RamOnly','EXT2 BIOS memory root',
                'EXT2 system uuid='+build.systemUuid,'EXT2 data discovery disabled','PAVONIS CLI ready','CONSOLE SHELL ready'])
                assert(log.includes(marker),marker);
            assert.doesNotMatch(log,/ATA demand|readonly-workspace/);
            assert.match(log,/PAGE E820 entries=0x[0-9A-F]{8}/);
            assert.match(log,/TIMER masks=0x0000FFF8 divisor=0x00002E9B IF=0x00000001/);
            assert.doesNotMatch(log,/\[WARNING\] ps2/);
            const samples=[...log.matchAll(/ ticks=(0x[0-9A-F]{8}) irq1=(0x[0-9A-F]{8})/g)];
            assert(samples.length>=3 && Number(samples.at(-1)[1])>Number(samples[0][1]) &&
                Number(samples.at(-1)[2])>Number(samples[0][2]),'clock and PS/2 counters advance');
        },
        async clone(){
            await run('clone','usb3',[[0,image],[1,read('empty-data.ext2')]],'(read-only)',null,image,{
                async observe({q,execute,memory}){
                    const stats=async()=> (await q.call('query-blockstats')).filter(b=>/^ide/.test(b.device))
                        .map(b=>[b.device,b.stats.rd_bytes,b.stats.wr_bytes]);
                    const before=report.ide=await stats();
                    assert(before.length>=2);
                    assert((await memory('0x7c00',512,'mbr.bin')).equals(image.subarray(0,512)));
                    await execute('pwd','/home/user');
                    await execute('ls /boot','pvsh.xqtb');
                    await execute('ps','PID PPID STATE');
                    await execute('touch hp-test','read-only session');
                    await execute('cat hp-test','not found');
                    assert.deepEqual(await stats(),before);
                }
            });
        },
        async uuid(){
            const bad=Buffer.from(image);bad[408]^=1;
            await run('uuid','usb3',[[0,image]],'',null,bad,{panic:true,error:'System UUID mismatch'});
        },
        async short(){
            await run('short-usb','usb3',[[0,image]],'',null,image.subarray(0,1048576));
            assert.match(serial('short-usb'),/disk read AH=0x[0-9A-F]{2} LBA=0x00000800 sectors=0x40 resets=3/);
        },
        small:()=>run('small','usb3',[],'(read-only)',null,image,{memory:64}),
        async map(){
            const high=128*1048576;
            const disk=customMap(root,image,[
                [high+bytes,4096,2],[high,bytes+4096,1],[high,bytes,2,0],
                [4194304,60*1048576,1],[high*2,bytes-4096,1]
            ]);
            await run('map','usb3',[],'(read-only)',null,disk,{observe:async({memory})=>{
                assert.equal((await memory('0x4f20',4,'base.bin')).readUInt32LE(),high);
            }});
        },
        async space(){
            const disk=customMap(root,image,[[4194304,bytes-4096,1]]);
            await run('space','usb3',[],'',null,disk,{error:'insufficient direct memory'});
            assert(serial('space').includes('bytes=0x'+bytes.toString(16).toUpperCase().padStart(8,'0')));
        }
    };
};
