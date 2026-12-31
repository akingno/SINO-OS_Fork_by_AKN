const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const {spawn} = require('node:child_process');
const net = require('node:net');
const {createHash} = require('node:crypto');
const {setTimeout: sleep} = require('node:timers/promises');
const {qemuPath} = require('../../tools/dev-run');
const {QMP} = require('../../tools/qmp');
const vm = require('../../tools/vm-config');

const hash = bytes => createHash('sha256').update(bytes).digest('hex');

async function boot(executable, directory, buildId, options = {}) {
    let firmware = path.join(path.dirname(executable), 'share');
    if (fs.existsSync(path.join(firmware, 'qemu', 'bios-256k.bin')))
        firmware = path.join(firmware, 'qemu');
    if (!options.drives) fs.copyFileSync(path.join(path.dirname(directory),'empty-data.ext2'),path.join(directory,'data.img'),fs.constants.COPYFILE_EXCL);

    const kernelLog = path.join(directory, 'kernel.log');
    const reservation = net.createServer();
    await new Promise(resolve => reservation.listen(0, '127.0.0.1', resolve));
    const port = reservation.address().port;
    await new Promise(resolve => reservation.close(resolve));
    const stderr = fs.openSync(path.join(directory, 'qemu-stderr.log'), 'wx');
    let child;
    try {
        child = spawn(executable, [
            '-L', firmware, '-machine', 'pc', '-accel', 'tcg', ...vm.args(options.memory,true),
            '-vga', options.vga ? 'cirrus' : 'std', '-nic', 'none', '-display', 'none', '-monitor', 'none',
            '-serial', options.endpoint || (options.serial ? 'file:serial.bin' : 'none'), '-no-reboot', '-qmp', `tcp:127.0.0.1:${port},server=on,wait=off`,
            ...(options.transport || require('../../tools/vm-volumes').bootArgs('PAVONIS.img')),
            ...(options.drives || ['-drive', 'file=data.img,format=raw,if=ide,index=0']),
            '-debugcon', 'file:kernel.log', '-global', 'isa-debugcon.iobase=0xe9'
        ], {cwd:directory, windowsHide:true, stdio:['ignore', 'ignore', stderr]});
    } finally { fs.closeSync(stderr); }

    let spawnError;
    child.on('error', error => { spawnError = error; });
    const stopped = new Promise(resolve => child.once('close', resolve));
    const deadline = Date.now() + 30000;
    let qmp;
    try {
        while (true) {
            if (spawnError) throw spawnError;
            const log = fs.existsSync(kernelLog) ? fs.readFileSync(kernelLog, 'utf8') : '';
            assert(options.panic || !log.includes('KERNEL PANIC'), 'Kernel panic during boot');
            assert(child.exitCode === null && child.signalCode === null, 'QEMU exited during boot');
            if (options.failure && log.includes(options.panic?'KERNEL PANIC':'PAVONIS loader failed')) {
                qmp = await new QMP(port).connect();
                await vm.verify(qmp,options.memory,true);
                await sleep(150);
                if(!options.panic) assert(!fs.readFileSync(kernelLog,'utf8').includes('PAVONIS BUILD ID'));
                return await options.observe(qmp);
            }
            if (log.includes('PAVONIS CLI ready\n') && log.includes('CONSOLE SHELL ready\n')) {
                assert(log.includes(`PAVONIS BUILD ID: ${buildId}\n`), 'Guest build ID mismatch');
                assert(log.includes('EXT2 system root ready'), 'system volume did not mount');
                assert(log.includes('TIMER IRQ0 delivered'), 'Timer interrupt did not arrive');
                assert(log.includes('VFS reclaim worker ready'), 'Reclaim worker did not start');
                assert(log.includes('PAGE allocator self-check passed'), 'Page allocator checks did not pass');
                for (const pool of ['low', 'high']) {
                    assert.match(log, new RegExp(`PAGE watermarks ${pool}=0x[0-9a-f]+ criticalBelow=0x[0-9a-f]+ normalAbove=0x[0-9a-f]+`, 'i'));
                }
                assert(log.includes('SLAB allocator self-check passed'), 'Slab allocator checks did not pass');
                assert(log.includes('KMALLOC allocator self-check passed'), 'Kernel heap checks did not pass');
                assert(log.includes('VMA tree self-check passed'), 'VMA tree checks did not pass');
                assert(log.includes('RANGE transaction ownership self-check passed'), 'Range transaction checks did not pass');
                assert(log.includes('TASK kernel stack area self-check passed (8 KiB usable + 4 KiB guard)'),
                    'Kernel entry stack checks did not pass');
                assert(!log.includes('PAVONIS SHELL BRIDGE'), 'Expected an ordinary build without ShellBridge');
                assert(!options.failure, 'truncated image reached kernel');
                if (!options.drives) assert.match(log,/EXT2 system root ready; data status=0x00000000/);
                assert.doesNotMatch(log,/FAT12 RAM disk ready/);
                assert.doesNotMatch(log, /MEM watermark|MEM reclaim/, 'ordinary startup stays above LOW');
                assert.match(log, /PROCESS start conhost\.xqtb pid=0x[0-9A-F]{8} reclaim=0xFFFFFCE0\n/);
                assert.match(log, /PROCESS start pvsh\.xqtb pid=0x[0-9A-F]{8} reclaim=0x00000000\n/);
                qmp = await new QMP(port).connect();
                const profile = await vm.verify(qmp,options.memory,true);
                if (options.observe) await options.observe(qmp);
                return profile;
            }
            assert(Date.now() < deadline, 'Boot timed out');
            await sleep(50);
        }
    } finally {
        if (qmp) qmp.close();
        if (child.pid && child.exitCode === null && child.signalCode === null) child.kill();
        await stopped;
    }
}

async function main(args) {
    if (args[0] === '--rehearse') return require('./boot-disk')(args.slice(1),boot,false,true,false,true,true,true);
    if (args[0] === '--remote') return require('./boot-disk')(args.slice(1),boot,false,true,false,true,true);
    if (args[0] === '--hp') return require('./boot-disk')(args.slice(1),boot,false,true,false,true);
    if (args[0] === '--probe') return require('./boot-disk')(args.slice(1),boot,false,true,true);
    if (args[0] === '--ram') return require('./boot-disk')(args.slice(1),boot,false,true);
    if (args[0] === '--serial') return require('./boot-serial')(args.slice(1),boot);
    if (args[0] === '--demand') return require('./boot-disk')(args.slice(1),boot,true);
    if (args[0] === '--disk') return require('./boot-disk')(args.slice(1),boot);
    if (args.length === 1 && args[0] === '--list') { console.log('boot.ordinary  boot image identity, ext2 system, timer and ordinary boot (1 case)'); return; }
    assert(args.length === 1, 'Usage: node tests/host/test-boot.js <BuildOnly run directory>');
    const directory = path.resolve(args[0]);
    const build = JSON.parse(fs.readFileSync(path.join(directory, 'build.json'), 'utf8'));
    assert(/^[A-Za-z0-9._-]{1,64}$/.test(build.buildId || ''), 'Invalid build ID');
    const bootDisk = fs.readFileSync(path.join(directory, 'PAVONIS.img'));
    assert.equal(hash(bootDisk), build.bootImageSha256, 'boot image does not match the build record');
    const manifest = JSON.parse(fs.readFileSync(path.join(directory, 'boot-manifest.json'), 'utf8'));
    const version=require('../../tools/product-version');
    assert.equal(manifest.version,version);
    assert.equal(build.version,version);
    assert(bootDisk.subarray(512,1048576).includes('Loading PAVONIS '+version+' 32-bit kernel'));
    const license=fs.readFileSync(path.join(__dirname,'../../LICENSE'),'utf8').replace(/\r?\n/g,'\r\n');
    const entry=manifest.files.find(f=>f.path==='/boot/license.txt');
    assert.equal(Buffer.from(entry.payload,'base64').toString(),license);
    assert(bootDisk.includes(license));
    for(const name of ['Getting Started.txt','Release Notes.md','LICENSE']){
        const source=name==='LICENSE'?'../../LICENSE':'../../release/'+name;
        assert.deepEqual(fs.readFileSync(path.join(directory,name)),fs.readFileSync(path.join(__dirname,source)));
    }
    const probeNames = ['EXT2QA','TERMTEST','PIPETEST','FSTEST','CLITEST','COMPTEST','POLTEST','PROBE','FAULT','IOFAULT','SPIN','UDFAULT','BROKERQA','HEAPTEST','IMAGEPROBE','RECLAIM'].map(n => n + '.XQTB');
    assert.deepEqual(manifest.files.filter(f=>f.path.startsWith('/apps/')).map(f=>f.path).sort(),
        require('../../tools/user-programs').programs(false).bundled.map(([name])=>'/apps/'+name+'.xqtb').sort());
    assert(manifest.files.some(f=>f.path==='/apps/hello.xqtb' &&
        Buffer.from(f.payload,'base64').readUInt32LE(0)===0x464c457f));
    assert(!manifest.files.some(f=>f.path.startsWith('/boot/elf-') || f.name==='HELLO-FIXTURE.XQTB'));
    for (const probe of probeNames) {
        assert(!manifest.files.some(file => file.name === probe), `${probe} belongs to ShellBridge, not the normal image`);
    }
    console.log(`PASS MBR boot image for ${build.buildId}`);

    const executable = qemuPath();
    const run = fs.mkdtempSync(path.join(directory, 'boot-'));
    fs.writeFileSync(path.join(run, 'PAVONIS.img'), bootDisk, {flag:'wx'});
    console.log(`Boot logs: ${run}`);
    const profile = await boot(executable, run, build.buildId);
    const display=fs.readFileSync(path.join(run,'kernel.log'),'utf8');
    assert.match(display,/VIDEO VBE width=0x00000500 height=0x00000320 pitch=0x00001400 base=/i);
    assert.match(display,/CONSOLE SHELL ready/);
    assert.equal(hash(fs.readFileSync(path.join(run,'PAVONIS.img'))),build.bootImageSha256);
    fs.writeFileSync(path.join(run, 'boot-report.json'), JSON.stringify({result:'PASS',
        buildId:build.buildId, profile, cases:[{id:'boot.ordinary', result:'PASS'}]}, null, 2));
    console.log(`PASS headless IDE boot for ${build.buildId} with system volume, timer IRQ0 and ShellBridge disabled`);
}

main(process.argv.slice(2)).catch(error => {
    console.error(error.message);
    process.exitCode = 1;
});
