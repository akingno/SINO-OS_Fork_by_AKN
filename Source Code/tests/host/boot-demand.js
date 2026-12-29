'use strict';
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {execFileSync}=require('node:child_process');
const {generate}=require('../../tools/ext2-image');
const builder=require('../../tools/boot-image');
const MiB=1024**2, boundary=1024*MiB;
exports.names=['large','usb','mixed','failure','retry','channel','upgrade','small'];

function linux(root,script) {
    const input=`set -euo pipefail
export LC_ALL=C
host=$(mktemp -d /root/pavonis-upgrade-XXXXXX)
trap 'cd /root; if mountpoint -q "$host"; then umount "$host"; fi; rmdir "$host"' EXIT
mount -t drvfs '${root.replaceAll("'","'\"'\"'")}' "$host"
cd "$host"
test -f install.img && test -f upgrade.img || exit 1
${script}
`;
    execFileSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],
        {input,windowsHide:true,timeout:120000,env:{...process.env,WSL_UTF8:'1'}});
}
function slice(file,offset,size) {
    const fd=fs.openSync(file,'r'),buf=Buffer.alloc(size);
    try { assert.equal(fs.readSync(fd,buf,0,size,offset),size);return buf; }
    finally {fs.closeSync(fd);}
}
exports.tests=({run,read,image,dir,root,report})=>{
    const data=()=>read('empty-data.ext2');
    let fixtureId=0;
    function fixture(mib,pad=0) {
        const entries=JSON.parse(read('boot-manifest.json')).files.map(f=>({
            path:f.path,data:Buffer.from(f.payload,'base64'),mode:f.name.endsWith('.XQTB')?0o755:0o644}));
        entries.push({path:'/apps',directory:true},{path:'/home/user',directory:true},{path:'/boot/hapad',data:Buffer.alloc(pad*MiB,65)},
            {path:'/boot/hbtail',data:Buffer.from('tail-marker-9387\n')},
            {path:'/boot/hello-fixture.xqtb',data:read('hello-fixture.xqtb'),mode:0o755});
        const output=path.join(root,'payload-'+mib+'-'+(++fixtureId)+'.ext2');
        generate({output,capacityBytes:mib*MiB,entries,system:true});
        const disk=Buffer.alloc((mib+1)*MiB);
        image.copy(disk,0,0,MiB);
        builder.putSystem(disk,fs.readFileSync(output));
        return disk;
    }
    async function baseline() {return report.base ||= await run('base');}
    return {
        async large(){
            const base=await baseline(),disk=fixture(200,196);
            assert(disk.indexOf('tail-marker-9387')>195*MiB);
            const stats=report.large=await run('large','ide',[],'',['cat /boot/hbtail','tail-marker-9387'],disk,{
                observe:({execute})=>execute('hello-fixture.xqtb one two','hello one two')});
            assert.equal(base.pages,stats.pages);
            assert(stats.bytes<base.bytes+MiB && stats.bytes<8*MiB);
            assert(stats.ms<base.ms*3+1500);
        },
        async usb(){
            const base=await baseline(),disk=fixture(56);
            const stats=await run('usb','usb3',[],'',['cat /boot/hbtail','tail-marker-9387'],disk);
            assert.equal(base.adjusted-stats.adjusted,56*256);
        },
        async mixed(){
            await run('bare','usb3');
            await run('data','usb3',[[0,data(),true]],'read-write',['touch marker','touch marker']);
            await run('version','usb3',[[2,fixture(2)]]);
            await run('clones','usb3',[[0,image],[2,image]]);
        },
        async failure(){
            await run('ram','usb3',[],'',null,fixture(64),{memory:64,error:'insufficient direct memory'});
            const bad=Buffer.from(image);bad[408]^=1;
            await run('uuid','ide',[],'',null,bad,{panic:true,error:'System UUID mismatch'});
        },
        async retry(){
            const disk=fixture(1),sector=disk.indexOf('tail-marker-9387')/512;
            assert(Number.isInteger(sector)&&sector>2048);
            const transport=require('../../tools/vm-volumes').bootArgs('blkdebug:fault.conf:PAVONIS.img');
            await run('retry','ide',[],'',['cat /boot/hbtail','file error'],disk,{transport,
                prepare:folder=>fs.writeFileSync(path.join(folder,'fault.conf'),
                    '[inject-error]\nevent = "read_aio"\nerrno = "5"\nsector = "'+sector+'"\nonce = "on"\nimmediately = "off"\n'),
                observe:({execute})=>execute('cat /boot/hbtail','tail-marker-9387')});
        },
        async channel(){
            const disk=fixture(4,2);
            await run('channel','ide',[[3,data(),true]],'read-write',['cp /boot/hbtail copy','pvsh:~ $ cp'],disk,{
                async observe({q,log,until,execute,type,screen,memory}){
                    await execute('cat copy','tail-marker-9387');
                    const symbols=execFileSync(require('../../tools/host-tools').tool('nm'),['-n',path.join(dir,'kernel-normal.exe')],{encoding:'utf8',windowsHide:true});
                    async function value(name){
                        const addr=symbols.match(new RegExp('^([0-9a-f]+) [A-Za-z] _'+name+'$','mi'))[1];
                        return (await memory('0x'+addr,4,'counter.bin')).readUInt32LE();
                    }
                    const offset=log().length,pins=await value('ext2_inode_pins');
                    await type('cp /boot/hapad canceled');
                    await until(()=>log().slice(offset).includes('PROCESS start gcmd.xqtb'),'copy launched');
                    await until(async()=> (await q.call('query-blockstats')).some(b=>b.device!=='pavonis-volume-2'&&b.stats.wr_bytes>65536),'copy issued data writes');
                    const start=Date.now();
                    await q.call('send-key',{keys:['ctrl','c'].map(data=>({type:'qcode',data})),'hold-time':15});
                    await until(async()=> (await screen()).trimEnd().endsWith('pvsh:~ $'),'copy canceled');
                    assert(Date.now()-start<2000);
                    await until(async()=>await value('ext2_inode_pins')===pins && await value('ext2_temporary_buffers')===0,'copy resources released');
                    await execute('cat /boot/hbtail','tail-marker-9387');
                }});
        },
        async upgrade(){
            assert.throws(()=>builder.capacity([{data:{length:boundary}}]),/1 GiB/);
            const source=path.join(root,'combined.img'),larger=fixture(2);
            fs.writeFileSync(path.join(root,'install.img'),image);
            fs.writeFileSync(path.join(root,'upgrade.img'),larger);
            linux(root,`truncate -s 1040M combined.img
dd if=install.img of=combined.img bs=1M conv=notrunc
printf '2048,2095104,83,*\\n2097152,,83\\n' | sfdisk --wipe never --wipe-partitions never combined.img
mke2fs -F -t ext2 -L PAVO -b 4096 -E offset=1073741824 combined.img 4096`);
            assert.equal(slice(source,458,4).readUInt32LE(),2095104);
            const system=slice(source,0,image.length);
            await run('install','ide',[],'read-write',['cp /boot/about.txt saved','pvsh:~ $ cp'],image,{source});
            assert(slice(source,0,image.length).equals(system));
            const mbr=slice(source,440,72),home=slice(source,boundary,16*MiB);
            linux(root,`dd if=upgrade.img of=combined.img bs=440 count=1 conv=notrunc
dd if=upgrade.img of=combined.img bs=512 skip=1 seek=1 count=2047 conv=notrunc
dd if=upgrade.img of=combined.img bs=1M skip=1 seek=1 conv=notrunc`);
            assert(slice(source,440,72).equals(mbr));
            assert(slice(source,boundary,16*MiB).equals(home));
            assert(slice(source,512,larger.length-512).equals(larger.subarray(512)));
            await run('upgrade','ide',[],'read-write',['cat saved','See /boot/kernel.txt'],larger,{source});
        },
        async small(){
            const ide=await run('low-ide','ide',[],'',null,image,{memory:64});
            const usb=await run('low-usb','usb3',[],'',null,image,{memory:64});
            assert(ide.pages>59*256 && ide.pages<=60*256);
            assert.equal(ide.adjusted-usb.adjusted,(image.length-MiB)/4096);
        }
    };
};
