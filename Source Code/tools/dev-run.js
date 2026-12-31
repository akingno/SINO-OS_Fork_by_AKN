/* Local development only: boot a newly built boot image with a separate data disk.
   No release disk updates, guest package upgrades, or physical disk access. */
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const net = require('node:net');
const {spawn, execFileSync} = require('node:child_process');
const {QMP} = require('./qmp');
const host = require('./host-tools');
const vm = require('./vm-config');
const volumes = require('./vm-volumes');
const sourceRoot = path.resolve(__dirname, '..');
const repoRoot = path.dirname(sourceRoot);
const output = require('./output');
const devRoot = output.dev;
const currentFile = path.join(devRoot, 'current-run.json');
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const sha = bytes => crypto.createHash('sha256').update(bytes).digest('hex');
const readJSON = file => JSON.parse(fs.readFileSync(file, 'utf8'));
const writeJSON = (file, value) => fs.writeFileSync(file, JSON.stringify(value, null, 2) + '\n');

function runPath(value) {
    const directory = path.resolve(value || '');
    const relative = path.relative(path.join(devRoot, 'runs'), directory);
    if (!relative || relative.startsWith('..') || path.isAbsolute(relative)) throw Error('Expected a private development run directory.');
    return directory;
}

function sources(appRoot=path.join(sourceRoot,'apps')) {
    const files = [];
    function walk(directory) {
        for (const item of fs.readdirSync(directory, {withFileTypes:true}).sort((a,b) => a.name.localeCompare(b.name))) {
            const file = path.join(directory, item.name);
            if (item.isDirectory()) walk(file);
            else if (item.isFile()) files.push(file);
        }
    }
    for (const name of ['src32','user','disk32','tools','tests']) walk(path.join(sourceRoot, name));
    require('./build-xqtb').systemPlan(appRoot);
    for (const [,source] of require('./user-programs').programs(false).bundled) {
        const file=path.join(appRoot,source.slice('apps/'.length));
        if (fs.statSync(file).isDirectory()) walk(file);
        else files.push(file);
    }
    for (const name of fs.readdirSync(sourceRoot)) if (/^build.*\.(js|ps1)$/.test(name)) files.push(path.join(sourceRoot, name));
    files.push(path.join(sourceRoot, 'LICENSE'));
    for(const name of fs.readdirSync(path.join(sourceRoot,'release')))if(name.endsWith('.ps1') || ['Getting Started.txt','Release Notes.md'].includes(name))files.push(path.join(sourceRoot,'release',name));
    files.push(path.join(repoRoot, 'dev.ps1'));
    files.push(path.join(repoRoot, 'run.ps1'));
    const inputs = files.sort().map(file => ({path:path.relative(repoRoot,file).replaceAll('\\','/'),sha256:sha(fs.readFileSync(file))}));
    return {sha256:sha(Buffer.from(JSON.stringify(inputs))),inputs};
}

async function connect(port, timeout=2000) {
    const qmp = new QMP(port);
    let timer;
    try {
        return await Promise.race([qmp.connect(),new Promise((_,reject) => {
            timer = setTimeout(() => reject(Error('QMP greeting timed out; VM status is unknown.')),timeout);
        })]);
    } catch (error) { qmp.close(); throw error; }
    finally { clearTimeout(timer); }
}

async function check() {
    if (!fs.existsSync(currentFile)) return;
    const prior = readJSON(currentFile);
    if (prior.running === false) return;
    let qmp;
    try { qmp = await connect(prior.qmpPort); }
    catch (error) { if (error.code === 'ECONNREFUSED') return; throw error; }
    try {
        const name = await qmp.call('query-name');
        throw Error(`A VM is still using the recorded development endpoint (${name.name}). Close its window before starting a new run.`);
    } finally { qmp.close(); }
}

function record(directory) {
    const prepared = readJSON(path.join(directory,'prepare.json'));
    const now = sources();
    if (now.sha256 !== prepared.source.sha256) throw Error('Source inputs changed during the build. Rebuild before booting.');
    const storagePolicy=prepared.storagePolicy;
    const bootDisk = fs.readFileSync(path.join(directory,require('./boot-image').filename(storagePolicy)));
    const manifest = readJSON(path.join(sourceRoot,'build32','manifest-normal.json'));
    require('./boot-image').verify(bootDisk,manifest,storagePolicy);
    if (manifest.sha256 !== sha(bootDisk)) throw Error('Boot-image manifest mismatch.');

    if (manifest.serialLog !== prepared.serialLog) throw Error('SerialLog build mismatch.');
    if (manifest.debugLog !== prepared.debugLog) throw Error('DebugLog build mismatch.');
    const header = fs.readFileSync(path.join(sourceRoot,'build32','build-id.h'),'ascii');
    if (!header.includes(`"${prepared.buildId}"`)) throw Error('Build ID header mismatch.');
    if (!bootDisk.subarray(1048576).equals(fs.readFileSync(path.join(sourceRoot,'build32','system-normal.ext2'))))
        throw Error('Boot system partition mismatch');
    const build = {
        version:manifest.version,remote:!!manifest.remote,buildId:prepared.buildId,serialLog:manifest.serialLog,debugLog:manifest.debugLog,sourceCommit:prepared.sourceCommit,sourceSha256:now.sha256,
        storagePolicy,imageBytes:bootDisk.length,systemUuid:manifest.systemUuid,bootDisk:path.join(directory,manifest.filename),bootImageSha256:sha(bootDisk),
        kernelSha256:sha(fs.readFileSync(path.join(sourceRoot,'build32','kernel-normal.bin'))),
        kernelBytes:manifest.kernelBytes,bssEnd:manifest.bssEnd,node:process.version,
        ext2Uuid:storagePolicy==='HpWorkspace'?'36801d74b8454b93a92f39c96308216a':(process.env.PAVONIS_EXT2_UUID || '').replaceAll('-', '').toLowerCase() || null,
        ext2System:true,
        ext2Readonly:['RamOnly','ProbeReadOnly'].includes(storagePolicy)||process.env.PAVONIS_EXT2_READONLY==='1',
        createdAt:new Date().toISOString()
    };
    for (const name of ['boot.bin','loader.bin','kernel-normal.bin'])
        fs.copyFileSync(path.join(sourceRoot,'build32',name),path.join(directory,name));
    const symbols=path.join(directory,'user-symbols');
    fs.mkdirSync(symbols,{recursive:true});
    const user=path.join(sourceRoot,'build32/user/all');
    if (build.remote) {
        const sdk=require('./build-xqtb').exportSdk(path.join(directory,'sdk'));
        const fingerprint=readJSON(path.join(sdk,'sdk.json')).sha256;
        if (!readJSON(path.join(user,'manifest.json')).files.every(f=>f.sdkSha256===fingerprint))
            throw Error('Remote SDK inputs changed');
        for (const f of ['runtime.o','versions.txt','flags.txt','manifest.json'])
            fs.copyFileSync(path.join(user,f),path.join(sdk,f));
        fs.copyFileSync(path.join(sourceRoot,'tools/xqtb/build.sh'),path.join(sdk,'build.sh'));
        build.sdkSha256=fingerprint;
        build.sdkFiles={};
        for (const name of fs.readdirSync(sdk,{recursive:true})) {
            const f=path.join(sdk,name);
            if (fs.statSync(f).isFile()) build.sdkFiles[name.replaceAll('\\','/')]=sha(fs.readFileSync(f));
        }
    }
    const bridge=manifest.files.some(f=>f.name==='PROBE.XQTB');
    for (const {name} of readJSON(path.join(user,'manifest.json')).files) {
        if (name==='pvsh-bridge') continue;
        const target = bridge && name==='pvsh'?'pvsh-bridge':name;
        fs.copyFileSync(path.join(user,target+'.debug'),path.join(symbols,name+'.debug'));
    }
    const fixture = fs.readFileSync(path.join(sourceRoot,'build32/user/all/schedload.xqtb'));
    fs.writeFileSync(path.join(directory,'schedload.xqtb'),fixture);
    build.schedulerFixtureSha256 = sha(fixture);
    build.consoleFixtures = {};
    for (const name of ['screenqa','conaudit','outaudit','shlaudit','hello-fixture','rootqa']) {
        const bytes = fs.readFileSync(path.join(sourceRoot,'build32/user/all/'+name+'.xqtb'));
        fs.writeFileSync(path.join(directory,name+'.xqtb'),bytes);
        build.consoleFixtures[name] = sha(bytes);
    }
    build.ext2Images = {};
    for (const [name,source] of [['system.ext2','system-normal.ext2'],['empty-data.ext2','empty-data.ext2']]) {
        const bytes = fs.readFileSync(path.join(sourceRoot,'build32',source));
        fs.writeFileSync(path.join(directory,name),bytes);
        build.ext2Images[name] = {bytes:bytes.length,sha256:sha(bytes)};
    }
    if (build.serialLog) {
        const exe=path.join(directory,'kernel-normal.exe');
        fs.copyFileSync(path.join(sourceRoot,'build32','kernel-normal.exe'),exe);
        build.kernelSymbolsSha256=sha(fs.readFileSync(exe));
        build.userSymbolsSha256=Object.fromEntries(fs.readdirSync(symbols).map(name=>[name,sha(fs.readFileSync(path.join(symbols,name)))]));
    }
    writeJSON(path.join(directory,'boot-manifest.json'),manifest);
    writeJSON(path.join(directory,'build.json'),build);
    return build;
}

function qemuPath() {
    const folders = [process.env.PAVONIS_QEMU_DIR,path.join(process.env.ProgramFiles || 'C:\\Program Files','qemu')].filter(Boolean);
    for (const name of ['qemu-system-i386w.exe','qemu-system-i386.exe']) {
        try { folders.push(path.dirname(execFileSync('where.exe',[name],{encoding:'utf8',windowsHide:true,stdio:['ignore','pipe','ignore']}).trim().split(/\r?\n/)[0])); } catch {}
    }
    for (const folder of folders) for (const name of ['qemu-system-i386w.exe','qemu-system-i386.exe']) {
        const file = path.join(folder,name);
        if (fs.existsSync(file)) return file;
    }
    throw Error('QEMU not found. Install it or set PAVONIS_QEMU_DIR.');
}

async function availablePort() {
    const server = net.createServer();
    await new Promise((resolve,reject) => {server.once('error',reject);server.listen(0,'127.0.0.1',resolve);});
    const port = server.address().port;
    await new Promise(resolve => server.close(resolve));
    return port;
}

async function run(directory) {
    await check();
    const build = record(directory);
    const dataFile=path.join(devRoot,'data-ext2.img');
    const exe = qemuPath();
    let firmware = path.join(path.dirname(exe),'share');
    if (fs.existsSync(path.join(firmware,'qemu','bios-256k.bin'))) firmware = path.join(firmware,'qemu');
    if (!fs.existsSync(dataFile)) {
        execFileSync('powershell.exe', ['-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
            path.join(sourceRoot, 'release/new-data.ps1'), '-Image', dataFile], {windowsHide:true, stdio:'inherit'});
    }
    if (!fs.statSync(dataFile).isFile()) throw Error('Expected an ext2 data image.');
    // Non-clean ext2 requires an explicit host e2fsck -p gate before QEMU opens it.
    require('./check-data')(dataFile,path.join(directory,'disk-check'),build.bootDisk);
    const volumeMap = volumes.plan(build.bootDisk, dataFile);
    const port = await availablePort();
    const name = `PAVONIS Dev ${build.buildId}`;
    const args = ['-L',firmware,'-name',name,'-machine','pc','-accel','tcg',...vm.args(),'-vga','std','-nic','none',
        ...volumes.args(volumeMap, directory),'-rtc','base=localtime',
        '-display','gtk,show-menubar=off,show-cursor=off,zoom-to-fit=off',
        ...(build.serialLog ? ['-serial','file:serial.bin'] : []),
        '-debugcon','file:kernel.log','-global','isa-debugcon.iobase=0xe9','-qmp',`tcp:127.0.0.1:${port},server=on,wait=off`];
    const logFile = path.join(directory,'kernel.log');
    const stderr = fs.openSync(path.join(directory,'startup.log'),'w');
    let child;
    try {child = spawn(exe,args,{cwd:directory,detached:true,windowsHide:false,stdio:['ignore','ignore',stderr]});}
    finally {fs.closeSync(stderr);}
    let spawnError;
    child.on('error',error => {spawnError=error;});
    child.unref();
    const state = {buildId:build.buildId,runDirectory:directory,qmpPort:port,pid:child.pid,running:true};
    writeJSON(currentFile,state);
    let qmp;
    try {
        const deadline = Date.now()+30000;
        for (;;) {
            if (spawnError) throw spawnError;
            if (child.exitCode !== null) throw Error('QEMU exited: '+fs.readFileSync(path.join(directory,'startup.log'),'utf8'));
            const log = fs.existsSync(logFile)?fs.readFileSync(logFile,'utf8'):'';
            if (log.includes('KERNEL PANIC')) throw Error('Guest kernel panic. See '+logFile);
            if (log.includes(`PAVONIS BUILD ID: ${build.buildId}\n`) && log.includes('PAVONIS CLI ready')) break;
            if (Date.now()>deadline) throw Error('Guest did not confirm this build ID and CLI readiness. See '+logFile);
            await sleep(100);
        }
        qmp = await connect(port);
        if ((await qmp.call('query-name')).name !== name) throw Error('Unexpected QMP VM identity.');
        const profile = await vm.verify(qmp);
        const status = await qmp.call('query-status');
        if (!status.running) throw Error('Guest is not running.');
        const blocks = await qmp.call('query-block');
        const verifiedVolumes = volumes.verify(blocks, volumeMap, directory);
        const mounted = blocks.filter(b=>b.inserted).map(b=>({file:path.resolve(directory,b.inserted.file),readonly:b.inserted.ro}));
        if (!mounted.some(b=>b.file===build.bootDisk&&!b.readonly)) throw Error('The built boot image is not attached as an IDE disk.');
        if (mounted.length!==2 || !mounted.some(b=>b.file===dataFile)) throw Error('Unexpected VM disk attachment.');
        if (sha(fs.readFileSync(build.bootDisk))!==build.bootImageSha256) throw Error('boot image changed after build verification.');
        const checks = ['source fingerprint unchanged during build','boot image matches manifest','guest reports matching build ID','CLI ready without kernel panic','QMP reports running','only development boot image and data disk attached'];
        const report = {...build,result:'PASS',verifiedAt:new Date().toISOString(),qemu:exe,qmpPort:port,pid:child.pid,profile,mounted,volumeMap:verifiedVolumes,checks};
        writeJSON(path.join(directory,'verification.json'),report);
        console.log(`PASS ${build.buildId}\nBoot disk: ${build.bootDisk}\nSHA256: ${build.bootImageSha256}\nReport: ${path.join(directory,'verification.json')}\nDevelopment VM is running. Close its window before the next development launch.`);
    } catch (error) {
        child.kill();
        state.running=false;
        writeJSON(currentFile,state);
        writeJSON(path.join(directory,'verification.json'),{...build,result:'FAIL',error:error.message});
        throw error;
    } finally {if(qmp)qmp.close();}
}

module.exports = {qemuPath, sources};

if (require.main === module) (async()=>{
    const [command,value,buildId] = process.argv.slice(2);
    if (command==='check') return check();
    const directory = runPath(value);
    if (command==='prepare') {
        output.prepare(directory,buildId);
        let commit='unknown';
        try {commit=execFileSync('git',['rev-parse','HEAD'],{cwd:repoRoot,encoding:'utf8',windowsHide:true}).trim();} catch {}
        writeJSON(path.join(directory,'prepare.json'),{buildId,storagePolicy:require('./boot-image').policy(process.argv[7],process.argv[8],process.argv[9]),serialLog:(process.argv[6]||'').toLowerCase()==='true',debugLog:(process.argv[5]||'').toLowerCase()==='true',sourceCommit:commit,source:sources()});
        console.log('Build directory: '+directory);
    } else if (command==='record') {
        console.log(JSON.stringify(record(directory),null,2));
    } else if (command==='run') {
        if (process.argv.length !== 4) throw Error('Use dev.ps1 -VerifyOnly for headless Ring 3 checks.');
        await run(directory);
    } else throw Error('Use check, prepare <run-directory> <build-id>, record <run-directory>, or run <run-directory>.');
})().catch(error=>{console.error(error.message);process.exitCode=1;});
