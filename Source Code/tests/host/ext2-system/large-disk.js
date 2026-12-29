'use strict';
const fs = require('node:fs'), path = require('node:path'), assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const {execute} = require('../../support/specialty');
const names = ['boundary', 'whole', 'fresh', 'resize'];
const id = name => 'ext2.disk.' + name;
if (process.argv[2] === '--list') {
    console.log(names.map(id).join('\n') + '\n4 cases');
    process.exit(0);
}
const build = path.resolve(process.argv[2]), root = fs.mkdtempSync(path.join(build, 'large-disk-'));
const report = {result:'FAIL', cases:[], buildId:JSON.parse(fs.readFileSync(path.join(build,'build.json'))).buildId};
const file = path.join(root,'disk.img'), template = path.join(build,'empty-data.ext2');
const MiB = 1024 ** 2, edge = 128 * 1024 * MiB;
const options = {cwd:root, windowsHide:true, encoding:'utf8', timeout:300000};
function linux(command) {
    const args = ['-d','Debian','-u','root','--','bash','-se'];
    const input = `set -o pipefail
export LC_ALL=C
host=$(mktemp -d /root/pavonis-large-XXXXXX)
trap 'cd /root; if mountpoint -q "$host"; then umount "$host"; fi; rmdir "$host"' EXIT
mount -t drvfs '${root.replaceAll("'","'\"'\"'")}' "$host"
cd "$host"
${command}
`;
    return execFileSync('wsl.exe',args,{...options,input,env:{...process.env,WSL_UTF8:'1'}}).trim();
}
function create(size) {
    execFileSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',
        path.join(build,'new-data.ps1'),'-Image',file],{...options,env:{...process.env,PAVONIS_DATA_MIB:size || ''}});
}
function readAt(fd, start, length) {
    const bytes = Buffer.alloc(length);
    assert.equal(fs.readSync(fd,bytes,0,length,start),length);
    return bytes;
}
function partition() {
    const data = fs.readFileSync(template);
    const bitmap = data.readUInt32LE(2048)*1024;
    let bit = 0;
    while (bit < 8192 && (data[bitmap+(bit>>3)] & (1<<(bit%8)))) ++bit;
    assert(bit < 8192);
    // Put the second free block exactly at 128 GiB.
    const start = edge - (bit+2)*1024;
    const mbr = Buffer.alloc(512);
    mbr[450]=0x83; mbr.writeUInt32LE(start/512,454); mbr.writeUInt32LE(data.length/512,458);
    mbr.writeUInt16LE(0xaa55,510);
    const fd = fs.openSync(file,'r+');
    try {
        fs.ftruncateSync(fd,0);
        fs.ftruncateSync(fd,512*1024*MiB);
        fs.writeSync(fd,mbr,0,512,0);
        fs.writeSync(fd,data,0,data.length,start);
        return {start,guard:readAt(fd,0,data.length)};
    } finally { fs.closeSync(fd); }
}
async function boot(item, cold) {
    const name = item.name, label = 'disk-'+name+(cold?'-read':'-write');
    let attached;
    await execute({name:label, cases:[{id:item.id,name}], noCandidateData:true,
        volumes:()=>[{ideIndex:1,readonly:false,createPrivate(target) {
            fs.renameSync(file,target);
            attached=target;
        }}],
        async run(api) {
            await api.check(name,async ()=>{
                assert.equal(await api.value('ext2_boot_status'),0);
                for (const word of ['alpha','beta','gamma']) {
                    if (!cold) assert.equal(await api.command('echo '+word+' > '+word),'');
                    assert.equal(await api.command('cat '+word),word+'\n');
                }
                if (!cold) assert.match(await api.command('sync'),/Home data saved/);
            });
        }
    },build);
    fs.renameSync(attached,file);
    item.reports.push(path.join(build,label+'-report.json'));
}
async function run(item) {
    const name = item.name;
    if (name==='fresh') {
        for (const size of [undefined,'256']) {
            create(size);
            assert.equal(fs.statSync(file).size,Number(size||1024)*MiB);
            const ranges=execFileSync('fsutil.exe',['file','queryallocranges','offset=0',
                'length='+fs.statSync(file).size,file],options);
            const values=ranges.match(/0x[0-9a-f]+/ig);
            assert(values && values.length%2===0);
            const allocated=values.reduce((sum,n,i)=>sum+(i%2?Number(n):0),0);
            assert(allocated>0 && allocated<16*MiB);
            item['allocated'+(size||1024)]=allocated;
            linux('e2fsck -fn disk.img');
            fs.renameSync(file,path.join(root,'new-'+(size||1024)+'.img'));
        }
        return;
    }
    let layout;
    if (name==='resize') {
        fs.copyFileSync(template,file,fs.constants.COPYFILE_EXCL);
        assert.equal(fs.statSync(file).size,16*MiB);
        create('256');
        assert.deepEqual(fs.readFileSync(file),fs.readFileSync(template));
    } else {
        create(name==='boundary'?'16':'524288');
        if (name==='boundary') layout=partition();
        assert.equal(fs.statSync(file).size,512*1024*MiB);
    }
    await boot(item,false);
    if (name==='resize') {
        linux('e2fsck -fp disk.img\nresize2fs disk.img 1G');
        assert.equal(fs.statSync(file).size,1024*MiB);
    }
    await boot(item,true);
    if (layout) {
        const fd=fs.openSync(file,'r');
        try {
            assert(readAt(fd,0,layout.guard.length).equals(layout.guard),'28-bit alias changed');
            fs.writeFileSync(path.join(root,'partition.img'),readAt(fd,layout.start,layout.guard.length));
        } finally { fs.closeSync(fd); }
        linux('e2fsck -fn partition.img');
        const positions=['alpha','beta','gamma'].map(n=>layout.start+1024*Number(linux("debugfs -R 'blocks /user/"+n+"' partition.img")));
        assert(Math.min(...positions)<edge && Math.max(...positions)>=edge,JSON.stringify(positions));
        item.positions=positions;
    } else linux('e2fsck -fn disk.img');
    fs.renameSync(file,path.join(root,name+'.img'));
}
(async()=>{
    try {
        for (const name of names) {
            const item={id:id(name),name,result:'FAIL',reports:[]};
            report.cases.push(item);
            await run(item);
            item.result='PASS';
        }
        report.result='PASS';
    } catch(error) { report.error=error.stack; process.exitCode=1; }
    finally {
        const output=path.join(root,'large-disk-report.json');
        fs.writeFileSync(output,JSON.stringify(report,null,2));
        console.log('Report: '+output);
    }
})();
