/* Real VGA text and PS/2 input; no desktop, scene, screenshot or mouse helpers. */
const fs = require('node:fs'), path = require('node:path'), net = require('node:net');
const assert = require('node:assert/strict');
const {spawn, execFileSync} = require('node:child_process');
const {createHash} = require('node:crypto');
const root = path.resolve(__dirname, '../..');
const {QMP} = require(path.join(root, 'tools/qmp'));
const {qemuPath, sources} = require(path.join(root, 'tools/dev-run'));
const vm = require('../../tools/vm-config');
const {tool} = require('../../tools/host-tools');
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const persistence = process.argv.includes('--persistence');
const audit = process.argv.includes('--audit');
const fallback=process.argv.includes('--fallback');
const oomLarge = process.argv.includes('--oom-large-shell');
const oom = oomLarge || process.argv.includes('--oom');
const jobs=process.argv.includes('--jobs'), jobOOM=process.argv.includes('--job-oom');
const memoryMiB = oom || jobOOM ? 1012 : vm.memoryMiB;
const startup=process.argv.includes('--startup');
const roots=process.argv.includes('--root');
const namespace=process.argv.includes('--namespace');
const background=process.argv.includes('--background');
const chainExit=process.argv.includes('--chain-exit');
const colorTest=process.argv.includes('--colors');
const lists=process.argv.includes('--lists');
const editor=process.argv.includes('--edit')?require('./editor-console'):null;
const sdk=process.argv.includes('--sdk');
const escapeFile=Buffer.from('log\x1b[2J\x1b[31mDATA\n');
const pipeline=chainExit || lists || process.argv.includes('--pipeline');
const profile=process.argv.includes('--read-vga') || process.argv.includes('--read-vbe') ?
    require('./read-console')(process.argv.includes('--read-vbe')) : null;
const cases = profile ? profile.cases : colorTest ? ['init','reload','input','rollback','restart'].map(n=>'console.colors.'+n) : editor ? editor.cases : sdk ? ['input','ownership','handoff','boundary','resume','capture','stuck'].map(n=>'console.sdk.'+n)
    : lists ? ['status','cancel-stop','clear-exit','completion-history'].map(n=>'console.lists.'+n)
    : chainExit ? ['console.pipeline.exit-save']
    : pipeline ? ['filters','early','rollback','control','slow'].map(n=>'console.pipeline.'+n)
    : jobOOM ? ['console.jobs.oom']
    : jobs ? ['control','durable','deferred','limit-exit'].map(n=>'console.jobs.'+n)
    : background ? ['console.background-edit']
    : namespace ? ['navigation','completion','path','data'].map(n=>'console.namespace.'+n)
    : roots ? ['noexec','confined','readonly','crossing'].map(n=>'console.root.'+n)
    : startup ? ['console.startup-vector']
    : fallback ? ['console.ext2-fallback-reason']
    : oom ? [oomLarge ? 'console.oom-larger-shell' : 'console.oom-command']
    : audit ? ['console.rejected-keys','console.full-line','console.host-supervision','console.bulk-output','console.handoff-cancel']
    : persistence ? ['console.persist-create', 'console.persist-update', 'console.persist-delete']
    : ['console.autostart', 'console.edit-history', 'console.workspace','console.cancel', 'console.ascii-input',
       'console.restart', 'console.scrollback', 'console.scroll-input', 'console.scroll-output'];
async function main(arg) {
    if (arg === '--list') { console.log(cases.join('\n') + '\n' + cases.length + ' cases'); return; }
    assert(arg, 'Pass an ordinary BuildOnly directory');
    const buildDir = path.resolve(arg), build = JSON.parse(fs.readFileSync(path.join(buildDir,'build.json')));
    assert.equal(sources().sha256, build.sourceSha256, 'current source identity');
    let bootDisk = fs.readFileSync(path.join(buildDir,'PAVONIS.img'));
    assert.equal(createHash('sha256').update(bootDisk).digest('hex'), build.bootImageSha256);
    const directory = fs.mkdtempSync(path.join(buildDir,'console-'));
    let scheduleStats, ticksAddress;
    if (!persistence) {
        const elf = path.join(buildDir,'kernel-normal.exe');
        const binary = path.join(directory,'inspection-kernel.bin');
        execFileSync(tool('objcopy'),['-O','binary',elf,binary],{windowsHide:true});
        assert.equal(createHash('sha256').update(fs.readFileSync(binary)).digest('hex'), build.kernelSha256,
            'matching ordinary kernel symbols');
        const symbols = execFileSync(tool('nm'),['-n',elf],{encoding:'utf8',windowsHide:true});
        scheduleStats = Number.parseInt(symbols.match(/^([0-9a-f]+) \w _task_schedule_stats\s*$/m)?.[1],16);
        ticksAddress = Number.parseInt(symbols.match(/^([0-9a-f]+) \w _ticks\s*$/m)?.[1],16);
        assert(Number.isInteger(scheduleStats) && Number.isInteger(ticksAddress),'scheduler inspection symbols');
    }
    const rootProbe=roots && fs.readFileSync(path.join(buildDir,'rootqa.xqtb'));
    if (profile) {
        const fixture=name=>{
            const data=fs.readFileSync(path.join(buildDir,name+'.xqtb'));
            assert.equal(createHash('sha256').update(data).digest('hex'),build.consoleFixtures[name]);
            return data;
        };
        bootDisk=require('../support/boot-fixture')(bootDisk,buildDir,directory,
            {'CONHOST.XQTB':fixture('conaudit')},null,{'a.xqtb':fixture('outaudit')});
    } else if (roots) {
        assert.equal(createHash('sha256').update(rootProbe).digest('hex'),build.consoleFixtures.rootqa);
        bootDisk=require('../support/boot-fixture')(bootDisk,buildDir,directory,{'CONHOST.XQTB':rootProbe,'PVSH.XQTB':rootProbe});
    } else if (background || jobs || jobOOM || pipeline || sdk) {
        const fixture=name=>{
            const bytes=fs.readFileSync(path.join(buildDir,name+'.xqtb'));
            assert.equal(createHash('sha256').update(bytes).digest('hex'),build.consoleFixtures[name]);
            return bytes;
        };
        if (sdk) bootDisk=require('../support/boot-fixture')(bootDisk,buildDir,directory,{},null,{screenqa:fixture('screenqa')});
        else if (!background) bootDisk=require('../support/boot-fixture')(bootDisk,buildDir,directory,{},null,{a:fixture('outaudit')});
        else bootDisk=require('../support/boot-fixture')(bootDisk,buildDir,directory,{'PVSH.XQTB':fixture('shlaudit')},null,{'bg.xqtb':fixture('outaudit')});
    } else if (startup || namespace) {
        const hello=fs.readFileSync(path.join(buildDir,'hello-fixture.xqtb'));
        assert.equal(createHash('sha256').update(hello).digest('hex'),build.consoleFixtures['hello-fixture']);
        bootDisk=require('../support/boot-fixture')(bootDisk,buildDir,directory,{},hello,namespace ? {
            'app.xqtb':hello, 'hello-fixture.xqtb':Buffer.from('invalid shadow image')
        } : {});
    } else if (audit || oom) {
        const replacements=oom ? [['GCMD','outaudit'],...(oomLarge ? [['PVSH','shlaudit']] : [])] : [['CONHOST','conaudit'],['GCMD','outaudit']];
        {const changed={};for(const [target,name] of replacements){const bytes=fs.readFileSync(path.join(buildDir,name+'.xqtb'));assert.equal(createHash('sha256').update(bytes).digest('hex'),build.consoleFixtures[name]);changed[target+'.XQTB']=bytes;}bootDisk=require('../support/boot-fixture')(bootDisk,buildDir,directory,changed);}
    }
    fs.writeFileSync(path.join(directory,'PAVONIS.img'), bootDisk);
    {require('../../tools/ext2-image').generate({output:path.join(directory,'data.img'),capacityBytes:(editor?24:64)*1024*1024,entries:profile?profile.entries:editor?editor.entries():namespace?[{path:'/user/existing',data:Buffer.from('old contents\n')}]:roots?[
        {path:'/user/program.xqtb',mode:0o755,data:rootProbe},
        {path:'/user/box/local',data:Buffer.from('local')}
    ]:[...(lists?[{path:'/user/esc',data:escapeFile}]:[]),
       {path:'/user/slow.bin',data:Buffer.alloc(4*1024*1024,0x5a)},{path:'/lost+found',directory:true,reserveBytes:12288,mode:0o700}]});}
    if(fallback){assert(build.ext2System);const disk=path.join(directory,'data.img'),bytes=fs.readFileSync(disk);bytes.writeUInt16LE(0,1082);fs.writeFileSync(disk,bytes);}
    const server = net.createServer();await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
    const port = server.address().port;await new Promise(resolve=>server.close(resolve));
    const exe = qemuPath();let firmware=path.join(path.dirname(exe),'share');
    if(fs.existsSync(path.join(firmware,'qemu','bios-256k.bin'))) firmware=path.join(firmware,'qemu');
    let child, stopped, error, q;
    function launch() {
    error = null;
    const stderr = fs.openSync(path.join(directory,'qemu-stderr.log'),'a');
    child = spawn(exe,['-L',firmware,'-machine','pc','-accel','tcg',...vm.args(memoryMiB),'-vga',profile?.pixel?'std':'cirrus',
        '-nic','none','-display','none','-serial','none','-monitor','none','-no-reboot',
        ...require('../../tools/vm-volumes').bootArgs('PAVONIS.img'),
        '-drive','file=data.img,format=raw,if=ide,index=0',
        '-debugcon','file:kernel.log','-global','isa-debugcon.iobase=0xe9',
        '-qmp',`tcp:127.0.0.1:${port},server=on,wait=off`],{cwd:directory,windowsHide:true,stdio:['ignore','ignore',stderr]});
    fs.closeSync(stderr);
    child.on('error',e=>error=e);
    stopped = new Promise(resolve=>child.once('close',resolve));
    }
    async function stop() {
        if(q){q.close();q=null;}
        if(child&&child.pid&&child.exitCode===null)child.kill();
        if(stopped)await stopped;
    }
    launch();
    const report={result:'FAIL',buildId:build.buildId,cases:[]};
    const log=()=>fs.existsSync(path.join(directory,'kernel.log'))?fs.readFileSync(path.join(directory,'kernel.log'),'utf8'):'';
    async function until(fn,label,timeout=20000){const end=Date.now()+timeout;while(true){
        if(error)throw error;assert(child.exitCode===null && !/KERNEL PANIC|USER PROBE FAIL/.test(log()),'guest failed');
        if(await fn())return;assert(Date.now()<end,'Timeout: '+label);await sleep(50);
    }}
    async function guestMemory(address, length, filename) {
        const file=path.join(directory,filename);
        await q.hmp(`pmemsave 0x${address.toString(16)} ${length} "${file.replaceAll('\\','/')}"`);
        const bytes=fs.readFileSync(file);
        assert.equal(bytes.length,length);
        return bytes;
    }
    async function screen(){const b=await guestMemory(0xb8000,4000,'vga.bin');
        if(!sdk && !editor && !colorTest) {
            for(let i=1;i<b.length;i+=2) assert(b[i]<16,'black background at '+(i>>1));
        }
        return Array.from({length:25},(_,y)=>Array.from({length:80},(_,x)=>String.fromCharCode(b[(y*80+x)*2])).join('').trimEnd()).join('\n').trimEnd();}
    async function confirmIdle() {
        const begin=(await guestMemory(ticksAddress,4,'ticks.bin')).readUInt32LE();
        const before=await guestMemory(scheduleStats,68,'schedule.bin');
        await until(async()=>(((await guestMemory(ticksAddress,4,'ticks.bin')).readUInt32LE()-begin)>>>0)>=225,
            'PIT ticks while the console is idle');
        const after=await guestMemory(scheduleStats,68,'schedule.bin');
        assert.equal(after.readUInt32LE(4),before.readUInt32LE(4),'no idle user-thread dispatches');
        assert(after.readUInt32LE(28)>before.readUInt32LE(28),'idle_halt continues during PIT interrupts');
        await type('echo awake\n');
        await until(async()=>(/\nawake\npvsh:~ \$$/).test(await screen()),
            'keyboard resumes the idle console and RTC cache stays fresh');
    }
    async function key(...codes){await q.call('send-key',{keys:codes.map(data=>({type:'qcode',data})),'hold-time':15});await sleep(65);}
    async function type(text) {
        const codes={' ':'spc','\n':'ret','\t':'tab','.':'dot','/':'slash','-':'minus',';':'semicolon',"'":'apostrophe','\\':'backslash','=':'equal'};
        const shifted={'*':'8','|':'backslash','&':'7','~':'grave_accent','>':'dot','<':'comma','"':'apostrophe','$':'4','?':'slash','+':'equal','_':'minus'};
        for(const c of text) {
            if(shifted[c] || /[A-Z]/.test(c)) await key('shift',shifted[c] || c.toLowerCase());
            else await key(codes[c] || c);
        }
    }
    async function command(text,expected,prompt='pvsh:~ $'){await type(text+'\n');await until(async()=>{const s=await screen();return s.includes(expected)&&s.endsWith(prompt);},text);}
    // Keep the resource-exhaustion thresholds, but type each command only once.
    // Match the latest response so a previous success cannot mask a failed retry.
    async function repeatCommand(text,expected,count) {
        const prompt='pvsh:~ $';
        for(let i=0;i<count;i++) {
            if(i) await key('up'); else await type(text);
            await until(async()=> (await screen()).endsWith(prompt+' '+text),'draft '+text);
            await key('ret');
            const suffix=prompt+' '+text+'\n'+expected+'\n'+prompt;
            await until(async()=> (await screen()).endsWith(suffix),text+' attempt '+(i+1));
        }
    }
    async function reboot() {
        await stop(); launch();
        await until(async()=>{try{q=await new QMP(port).connect();return true;}catch{return false;}},'reconnect');
        await until(()=>log().includes('CONSOLE SHELL ready'),'Shell restart');
        await until(async()=>(await screen()).endsWith('pvsh:~ $'),'restarted prompt');
    }
    async function check(id,fn){const item={id,result:'FAIL'};report.cases.push(item);await fn();item.result='PASS';console.log('PASS '+id);}
    try {
        await until(async()=>{try{q=await new QMP(port).connect();return true;}catch{return false;}},'QMP');
        report.profile = await vm.verify(q,memoryMiB);
        if(profile) {
            await profile.run({report,check,log,type,key,until,sleep});
        } else if(roots) {
            await until(()=>log().includes('ROOT done'),'root process completion');
            assert(log().includes('PAVONIS BUILD ID: '+build.buildId));
            assert(!log().includes('PAVONIS SHELL BRIDGE'));
            for(const id of cases) await check(id,async()=>assert(log().includes('ROOT '+id.split('.').pop()+'\n')));
        } else if(chainExit) {
            await check(cases[0],async()=>{
                const prompt=async()=> (await screen()).endsWith('pvsh:~ $');
                await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready');
                await until(prompt,'initial prompt');
                await type('a write >front|a seven\n');
                await until(()=>log().includes('JOB WRITE CONFIRMED'),'foreground file write');
                await key('ctrl','z');
                await until(async()=>await prompt() && (await screen()).includes('stopped a write'),'stopped writer');
                const stopped=log().length;
                await type('fg\n');
                await until(()=>log().slice(stopped).includes('JOB WRITER LIVE'),'foreground writer');
                await key('ctrl','c');
                await until(prompt,'foreground canceled');
                await command('status','status code=130');
                await reboot();
                await command('cat front','\nconfirmed\n');
                const offset=log().length;
                await command('a write >back|a seven &','running a write');
                await until(()=>log().slice(offset).includes('JOB WRITE CONFIRMED'),'background file write');
                await command('exit','repeat exit');
                await type('exit\n');
                await until(()=>log().slice(offset).includes('CONSOLE SHELL restarting'),'exit after group cleanup');
                await until(prompt,'replacement Shell');
                await reboot();
                assert((await screen()).includes('(read-write)'));
                await command('cat back','\nconfirmed\n');
                await command('echo writable >>back','');
                await command('cat back','\nconfirmed\nwritable\n');
            });
        } else if(colorTest) {
            const prompt='pvsh:~ $';
            async function attrs(text,expected) {
                await until(async()=>{
                    const b=await guestMemory(0xb8000,4000,'colors.bin');
                    const at=b.filter((_,i)=>!(i%2)).toString().lastIndexOf(text);
                    return at>=0 && expected.every((a,i)=>b[2*(at+i)+1]===a);
                },'VGA '+text);
            }
            const reset=async()=>until(async()=>await screen()===prompt,'cleared display');
            await check(cases[0],async()=>{
                await until(async()=>(await screen()).endsWith(prompt),'boot');
                const startup=await screen();
                const welcome=startup.slice(startup.indexOf('######'));
                assert(welcome.startsWith('######') && welcome.includes('PavoShell\nPAVONIS '+build.version+' x86 | ') &&
                       welcome.includes('80 x 25\n~ = /home/user (read-write)\nType help for commands.'));
                await command('help pavofetch','managed memory');
                await command('pavofetch extra','usage: pavofetch');
                await command('clear',''); await reset();
                await type('pavof\t\n');
                await until(async()=>{const s=await screen();return s.includes('KiB managed') && s.endsWith(prompt);},'pavofetch');
                const vga=await guestMemory(0xb8000,4000,'fetch.bin');
                const chars=vga.filter((_,i)=>!(i%2)).toString();
                const start=chars.indexOf('OS:')-13;
                assert.equal(start,0,'pavofetch starts in the top left after clearing');
                const labels=['OS:','Shell:','CPU:','Uptime:','Memory:','Terminal:'];
                for(let y=0;y<6;y++) {
                    const pos=start+80*y;
                    assert.equal(chars.slice(pos,pos+10),welcome.split('\n')[y].slice(27,37));
                    assert(chars.startsWith(labels[y],pos+13));
                    assert(chars[pos+23]!==' ');
                }
                assert.equal(vga[(start+2*80)*2+1],10);
                assert.equal(vga[(start+2*80+2)*2+1],9);
                for(let i=0;i<48;i++) {
                    const cell=start+(6+Math.floor(i/24))*80+13+i%24;
                    assert.equal(vga[cell*2+1]>>4,Math.floor(i/3));
                }
                await command('echo afterfetch','\nafterfetch\n');
                await attrs('afterfetch',Array(10).fill(7));
                await command('pavofetch >fetchlog','');
                assert((await screen()).includes('\nafterfetch\n'),'redirect keeps the display');
                await command('help pavoshell','Interactive only.');
                await command('pavoshell extra','usage error');
                await command('pavoshell >bad','Shell builtin redirection unavailable');
                await command('pavoshell | cat','Shell builtins cannot run in pipelines');
                await command('pavoshell &','Shell builtins cannot run in pipelines or background');
                await type('pavos\t\n');
                await until(async()=>await screen()===welcome,'welcome via completion');
                await command('echo marker','\nmarker\n');
                await type('pavoshell\n');
                await until(async()=>await screen()===welcome,'repeat welcome with one prompt');
                await key('up');
                await until(async()=>(await screen()).endsWith(prompt+' pavoshell'),'welcome history');
                await key('ctrl','c');
                await command('aliases reload','aliases.conf: not found');
                await command('aliases init','Created ~/config/aliases.conf');
                await command('aliases init','aliases.conf: already exists');
                const template=require('../support/ext2-snapshot')(path.join(directory,'data.img'))
                    .get('/home/user/config/aliases.conf').data.toString();
                assert(template.includes('# pf=pavofetch') && template.includes('# ll=ls -l'));
                await command('echo pf=pavofetch >config/aliases.conf','');
                await command('echo greet=echo hello >>config/aliases.conf','');
                await command('echo dir=greet friend >>config/aliases.conf','');
                await command('echo ll=ls -l >>config/aliases.conf','');
                await command('echo aa=aliases reload >>config/aliases.conf','');
                await command('aliases reload; pf','KiB managed');
                assert((await screen()).startsWith('  ######     OS:'),'alias also clears');
                await command('dir world | cat','\nhello friend world\n');
                await command('help greet','\ngreet=echo hello\n');
                await command('ll ~/config','aliases.conf');
                await command('aa | cat >blocked','Shell builtins cannot run in pipelines');
                await command('echo hello >guard','');
                await command('aa >guard','Shell builtin redirection unavailable');
                await command('cat guard','\nhello\n');
                await type('gree\tworld\n');
                await until(async()=> (await screen()).endsWith('hello world\n'+prompt),'alias completion');
                await key('up');
                await until(async()=> (await screen()).endsWith(prompt+' greet world'),'alias history');
                await key('ctrl','c');
                await command('aliases reset; aliases | grep dir','\ndir=ls\n');
                await command('aliases reload; dir restored','\nhello friend restored\n');
                await command('colors reload','not found');
                await command('colors init','Created');
                await command('colors init','already exists');
                await command('colors reload',''); await reset();
                await command('help colors','edit ~/config/colors.conf');
                assert((await screen()).includes('Ctrl+S to save, then Ctrl+X'));
                await command('colors','## black');
                await attrs('## black',[112,112,7,7]);
                await command('colors >copy','');
                const files=require('../support/ext2-snapshot')(path.join(directory,'data.img'));
                const fetch=files.get('/home/user/fetchlog').data.toString();
                assert(fetch.startsWith('OS: PAVONIS '+build.version+' x86\n'));
                assert.match(fetch,/^OS: PAVONIS [^\n]+ x86\nShell: PavoShell\nCPU: .+\nUptime: \d+d \d\d:\d\d:\d\d\nMemory: \d+ \/ \d+ KiB managed\nTerminal: 80 x 25\n$/);
                assert(!fetch.includes('\x1b'));
                assert(!files.has('/home/user/blocked'));
                assert.equal(files.get('/home/user/guard').data.toString(),'hello\n');
                const conf=files.get('/home/user/config/colors.conf').data.toString();
                assert(conf.includes('# 8-15: darkgray lightblue') && conf.includes('prompt=lightgreen'));
                const raw=files.get('/home/user/copy').data.toString();
                assert(raw.startsWith('text=lightgray\n') && !raw.includes('\x1b'));
            });
            await check(cases[1],async()=>{
                await command('echo background=blue >config/colors.conf','');
                await command('echo text=blue >>config/colors.conf','');
                await command('colors reload',''); await reset();
                await attrs(prompt,[26,26,26,26,26,27,26,26]);
                await command('pwd','/home/user'); await attrs('/home/user',[17]);
                await type('cd /boot; cls; pavoshell; pwd\n');
                await until(async()=> (await screen()).endsWith('Type help for commands.\n/boot\npvsh:/boot $'),
                    'welcome preserves cwd without an intermediate prompt');
                await attrs('PavoShell',[17,17,17,17]);
                await command('pavofetch','KiB managed','pvsh:/boot $');
                await attrs('KiB managed',Array(11).fill(23));
                await attrs('pvsh:/boot $',[26]);
                await command('cd ~','');
                await command('colors reset',''); await reset();
                await attrs(prompt,[10,10,10,10,10,11]);
                await command('colors reload',''); await reset();
            });
            await check(cases[2],async()=>{
                await type('gre\t');
                await until(async()=> (await screen()).endsWith('grep\ngreet\n'+prompt+' gre'),
                    'command and alias share a prefix');
                await type('p\t-i "xy');
                await until(async()=>(await screen()).endsWith('grep -i "xy'),'completion');
                await key('left'); await key('ctrl','l'); await type('a');
                await until(async()=>await screen()===prompt+' grep -i "xay','Ctrl+L preserves draft and caret');
                await key('backspace');
                await attrs('grep -i "xy',[26,26,26,26,17,27,27,17,30,30,30]);
                await key('ctrl','c');
                await type('echo '+'a'.repeat(68)+'bc');
                await key('left'); await key('left'); await type('x'); await key('ret');
                await until(async()=>(await screen()).endsWith('\n'+'a'.repeat(68)+'xbc\npvsh:~ $'),'wrapped insertion');
                await command('echo hello | grep -i "HEL" >hits','');
                await key('up');
                await until(async()=>(await screen()).endsWith('echo hello | grep -i "HEL" >hits'),'plain history');
                await key('ctrl','c');
                await command('cat hits','\nhello\n');
                await attrs('hello',[7,7,7,7,7]);
            });
            await check(cases[3],async()=>{
                await command('dir active','\nhello friend active\n');
                await command('echo a=b >config/aliases.conf','');
                await command('echo b=a >>config/aliases.conf','');
                await command('aliases reload','aliases.conf:1: alias cycle');
                await command('greet retained','\nhello retained\n');
                await attrs(prompt,[26]);
                await command('echo greet=echo loaded >config/aliases.conf','');
                await command('echo bad=blue >>config/colors.conf','');
                await command('colors reload','colors.conf:3: unknown key');
                await attrs('unknown key',[28]);
                await command('bad','unknown command: bad');
                await attrs('unknown command: bad',Array(20).fill(28));
                await command('bad >errors 2>&1','');
                const files=require('../support/ext2-snapshot')(path.join(directory,'data.img'));
                assert.equal(files.get('/home/user/errors').data.toString(),'unknown command: bad\n');
                await attrs(prompt,[26]);
                await command('echo background=blue >config/colors.conf','');
                await command('echo prompt=yellow >>config/colors.conf','');
            });
            await check(cases[4],async()=>{
                await reboot();
                await attrs(prompt,[30,30,30,30,30,27]);
                await until(async()=>(await guestMemory(0xb8000,4000,'start.bin')).every((a,i)=>!(i%2) || a>>4===1),
                    'configured background fills the start screen');
                await command('greet again','\nloaded again\n');
                await command('colors | grep prompt','\nprompt=yellow\n');
                await command('echo bad >config/colors.conf','');
                await reboot();
                assert((await screen()).includes('colors.conf:1: expected'));
                await attrs(prompt,[10]);
            });
        } else if(editor) {
            await editor.run({check,key,type,screen,until,command,report,guestMemory,reboot,
                snapshot:()=>require('../support/ext2-snapshot')(path.join(directory,'data.img'))});
        } else if(sdk) {
            await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready',60000);
            await until(async()=> (await screen()).endsWith('pvsh:~ $'),'initial prompt');
            await check(cases[0],async()=>{
                await type('screenqa\n');
                await until(async()=> (await screen())==='SDK ready\n @','SDK first frame');
                await type('x'); await key('right'); await key('down'); await key('backspace');
                await until(async()=> (await screen())==='SDK ready xRDB\n\n  @','one action per key');
                await key('ctrl','d');
                await until(async()=> (await screen()).endsWith('SDK done\npvsh:~ $'),'EOF returns prompt');
                await command('echo resumed','\nresumed\n');
            });
            await check(cases[1],async()=>{
                await command('screenqa >out 2>err || cat err','screen: foreground terminal input and output required');
                await command('wc out','\n0 0 0\n');
                await command('screenqa <out || echo input','\ninput\n');
                await command('screenqa &','exit 1 screenqa &');
                await command('jobs','jobs\npvsh:~ $');
                await type('screenqa\n');
                await until(async()=> (await screen())==='SDK ready\n @','second entry');
                await type('q');
                await until(async()=> (await screen()).endsWith('SDK done\npvsh:~ $'),'normal exit');
            });
            const pids=name=>Array.from(log().matchAll(/PROCESS start (\S+) pid=(0x[0-9A-Fa-f]+)/g))
                .filter(m=>m[1]===name).map(m=>Number(m[2]));
            const original=pids('pvsh.xqtb');
            assert.equal(original.length,1);
            const prompt='pvsh:/boot $';
            async function run(text='screenqa') {
                await type(text+'\n');
                await until(async()=> (await screen())==='SDK ready\n @','fresh app');
                const b=await guestMemory(0xb8000,4000,'app.bin');
                assert.equal(b[1],0x1c);
            }
            async function returned(contains='') {
                await until(async()=>{
                    const s=await screen();
                    return s.endsWith(prompt) && s.includes(contains);
                },'original prompt after '+contains);
                const b=await guestMemory(0xb8000,4000,'returned.bin');
                const pos=b.filter((_,i)=>!(i%2)).toString().lastIndexOf(prompt);
                assert(pos>=0);
                for(let i=0;i<prompt.length;i++) assert.equal(b[2*(pos+i)+1],i>="pvsh:".length && i<prompt.length-2?11:10);
                assert.deepEqual(pids('pvsh.xqtb'),original);
            }
            await check(cases[2],async()=>{
                await command('export TAG=kept','');
                await command('cd /boot','',prompt);
                for(const [action,status] of [['q','0 reason=1'],['f','134 reason=2'],['cancel','130 reason=3']]) {
                    await run();
                    if(action==='cancel') await key('ctrl','c'); else await key(action);
                    await returned(action==='f'?'crashed: illegal instruction':'');
                    await command('status','status code='+status,prompt);
                    await command('pwd','\n/boot\n',prompt);
                    await command('echo $TAG','\nkept\n',prompt);
                    await key('up');
                    await until(async()=> (await screen()).endsWith(prompt+' echo $TAG'),'history');
                    await key('down');
                    await type('echo ox'); await key('backspace'); await type('k\n');
                    await returned('\nok\n');
                }
            });
            await check(cases[3],async()=>{
                for(const [op,action] of [['&&','n'],['||','f']]) {
                    await run('screenqa '+op+' echo ok');
                    await key(action);
                    await returned('\nok\n');
                    const b=await guestMemory(0xb8000,4000,'boundary.bin');
                    const pos=b.filter((_,i)=>!(i%2)).toString().lastIndexOf('ok');
                    assert(pos>=0 && b[2*pos+1]===7 && b[2*pos+3]===7);
                    await command('echo next','\nnext\n',prompt);
                }
            });
            await check(cases[4],async()=>{
                await run();
                const started=pids('screenqa');
                assert(started.length);
                await type('x'); await key('right');
                let trace='xR';
                for(let i=0;i<2;i++) {
                    await until(async()=> (await screen())==='SDK ready '+trace+'\n  @','retained position');
                    await key('ctrl','z');
                    await returned('[1] stopped screenqa');
                    assert.equal((await screen()).split('[1] stopped screenqa').length,2);
                    await command('jobs','jobs\n[1] stopped screenqa\n'+prompt,prompt);
                    await command('echo awake','\nawake\n',prompt);
                    await type('fg\n');
                    trace+='+';
                    await until(async()=> (await screen())==='SDK ready '+trace+'\n  @','automatic redraw');
                    assert.deepEqual(pids('screenqa'),started);
                }
                await key('q'); await returned('SDK done');
                await run(); await key('ctrl','z'); await returned('[1] stopped screenqa');
                await command('kill '+pids('screenqa').at(-1),'',prompt);
                await until(async()=> (await screen()).includes('ended reason='),'stopped job ended');
                await command('fg','no such job',prompt);
                await command('jobs','jobs\n'+prompt,prompt);
            });
            await check(cases[5],async()=>{
                await command('export CAPTURE=1','',prompt);
                await run();
                for(const trace of ['CDu','CDu+CDu']) {
                    await key('ctrl','c'); await key('ctrl','d'); await key('alt','u');
                    await until(async()=> (await screen()).startsWith('SDK ready '+trace+'\n'),'capture '+trace);
                    if(trace==='CDu') {
                        await key('ctrl','z'); await returned('[1] stopped screenqa');
                        await type('fg\n');
                        await until(async()=> (await screen()).startsWith('SDK ready CDu+'),'resume capture');
                    }
                }
                await key('q'); await returned('SDK done');
            });
            await check(cases[6],async()=>{
                await command('echo scrollmark','\nscrollmark\n',prompt);
                await run(); await type('s');
                await until(async()=> (await screen()).endsWith('STUCK'),'wedged');
                await type('a'.repeat(80)); await key('ctrl','z');
                await returned('STUCK\n[1] stopped screenqa');
                await key('shift','pgup');
                await until(async()=> (await screen()).includes('scrollmark'),'prior screen retained');
                await key('shift','pgdn');
                await command('kill '+pids('screenqa').at(-1),'',prompt);
                await until(async()=> (await screen()).includes('ended reason='),'kill wedged');
            });
        } else if(pipeline) {
            async function command(text,expected) {
                const draft='pvsh:~ $ '+text;
                await type(text);
                await until(async()=> (await screen()).endsWith(draft),'draft '+text);
                await key('ret');
                await until(async()=>{
                    const s=await screen(), pos=s.lastIndexOf(draft+'\n');
                    return pos>=0 && s.endsWith('pvsh:~ $') && s.slice(pos+draft.length).includes(expected);
                },text);
            }
            const prompt=async()=> (await screen()).endsWith('pvsh:~ $');
            await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready');
            await until(prompt,'pipeline prompt');
            if(lists) {
                await check(cases[0],async()=>{
                    await command('a negative; status && echo $?','\n-7\n');
                    await command('a cancelcode || echo $?','\n130\n');
                    await command('a stopcode; echo $?','\n148\n');
                    await command('a seven|wc && echo last','\n0 0 0\nlast\n');
                    // A fast job may finish before the next command. Check the
                    // notice, retained status, released slot and saved file.
                    await command('ps | wc >snapshot &','done ps | wc >snapshot &');
                    // A nonzero background exit distinguishes launch success
                    // from the asynchronous result reported by the notice.
                    await command('a seven &','exit 7 a seven &');
                    await command('echo $?','\n0\n');
                    await command('jobs >slots; wc slots','\n0 0 0\n');
                    await command('cat snapshot','');
                    assert.match(await screen(),/cat snapshot\n[1-9]\d* [1-9]\d* [1-9]\d*\npvsh:~ \$$/);
                    await command('echo intact >xno','');
                    await command('a notify &','[1] running a notify &');
                    await type('cat "no'); await key('left'); await key('left');
                    await type('x'); await key('backspace');
                    const draft='pvsh:~ $ cat "no', notice='[1] done a notify &';
                    const editing=await screen();
                    assert(editing.endsWith(draft) && !editing.includes('utf8:'),'editing before output');
                    await until(async()=> (await screen()).endsWith('utf8:? !\n'+notice+'\n'+draft),
                        'notice then restored draft');
                    const restored=await screen();
                    for(const text of [notice,draft]) assert.equal(restored.split(text).length-1,1,text);
                    await type('x'); await key('end'); await type('"\n');
                    await until(async()=> (await screen()).endsWith('pvsh:~ $ cat "xno"\nintact\npvsh:~ $'),
                        'caret retained before n');
                });
                await check(cases[1],async()=>{
                    await type('a linger|echo last; a mark\n');
                    await until(()=>log().includes('LIST READER GONE'),'last stage closed its input');
                    await key('ctrl','c');
                    await until(async()=> (await screen()).endsWith('\ncanceled\npvsh:~ $'),'whole job canceled');
                    await command('status','status code=130 reason=3');
                    await type('echo prefix; a; a mark\n');
                    await until(()=>log().includes('JOB HOLD'),'foreground hold');
                    await key('ctrl','z');
                    await until(async()=>await prompt() && (await screen()).includes('[1] stopped a'),'stopped');
                    await command('status','status code=148 reason=7');
                    await command('jobs >stopped; cat stopped','\n[1] stopped a\n');
                    const at=log().length;
                    await type('fg; a mark\n');
                    await until(()=>log().slice(at).includes('JOB ALIVE'),'resumed');
                    await key('ctrl','c');
                    await until(prompt,'fg canceled');
                    assert(!log().includes('PIPE MARK RAN'),'no suffix after input cancel or stop');
                });
                await check(cases[2],async()=>{
                    await command('echo oldtext','\noldtext\n');
                    await type('clear; ls\n');
                    await until(async()=>{
                        const s=await screen();
                        return s.includes('slow.bin') && !s.includes('oldtext') && s.endsWith('pvsh:~ $');
                    },'clear before ls');
                    assert.equal((await screen()).split('pvsh:~ $').length,2,'one prompt');
                    await command('a &','running a &');
                    await type('export KEEP=yes; pavoshell; echo $KEEP; jobs\n');
                    await until(async()=>{
                        const s=await screen();
                        return s.includes('Type help for commands.\nyes\n[1] running a &') && s.endsWith('pvsh:~ $');
                    },'welcome preserves environment and job');
                    assert.equal((await screen()).split('pvsh:~ $').length,2,'one final prompt');
                    const at=log().length;
                    await command('exit; exit','repeat exit');
                    await command('jobs','[1] running');
                    assert(!log().slice(at).includes('CONSOLE SHELL restarting'));
                    await command('exit','repeat exit');
                    await type('exit; a mark\n');
                    await until(()=>log().slice(at).includes('CONSOLE SHELL restarting'),'confirmed exit');
                    await until(async()=>await prompt() && !(await screen()).includes('repeat exit'),'new list session');
                    assert(!log().includes('PIPE MARK RAN'));
                });
                await check(cases[3],async()=>{
                    await command('touch "space name"','');
                    await type('pwd >"space na\t');
                    await until(async()=> (await screen()).endsWith('pwd >space\\ name'),'quoted target');
                    await type('&& pw\t');
                    await until(async()=> (await screen()).endsWith('&& pwd'),'command after &&');
                    await key('ret');
                    await until(async()=> (await screen()).endsWith('\n/home/user\npvsh:~ $'),'one terminal copy');
                    await command('cat "space name"','\n/home/user\n');
                    await command('export WORD=first','');
                    const original='echo "$WORD" $?; export WORD=again; bad';
                    await command(original,'\nfirst 0\nunknown command: bad\n');
                    await key('up');
                    await until(async()=> (await screen()).endsWith('pvsh:~ $ '+original),'raw list recalled once');
                    await key('ret');
                    await until(async()=> (await screen()).endsWith('\nagain 127\nunknown command: bad\npvsh:~ $'),'fresh expansion');
                    await command('cat esc','\nlog?[2J?[31mDATA\n');
                    await command('cat esc >copy','');
                    await command('cat esc | tee duplicate','\nlog?[2J?[31mDATA\n');
                    const files=require('../support/ext2-snapshot')(path.join(directory,'data.img'));
                    for(const name of ['esc','copy','duplicate'])
                        assert.deepEqual(files.get('/home/user/'+name).data,escapeFile);
                    await type('a paint\n');
                    // Check application and prompt attributes across all 2000 cells.
                    await until(async()=>{
                        const b=await guestMemory(0xb8000,4000,'paint.bin');
                        const start=2*80+4, prompt=4*80;
                        if(b[2*start]!==65 || b[2*prompt]!==112) return false;
                        const colors=[4,10,7,0x41,0];
                        for(let i=0;i<2000;i++) {
                            const ch='ABCDE'[i-start] || 'pvsh:~ $'[i-prompt] || ' ';
                            assert.equal(b[2*i],ch.charCodeAt(0),'glyph '+i);
                            assert.equal(b[2*i+1],colors[i-start] ?? [10,10,10,10,10,11,10,10,10][i-prompt] ?? 7,'attribute '+i);
                        }
                        return true;
                    },'addressed VGA colors and default prompt');
                    await key('ctrl','l');
                    await until(async()=> (await guestMemory(0xb8000,4000,'clear.bin'))[0]===112,'clear color scene');
                    assert.equal(await screen(),'pvsh:~ $');
                });
            } else {
                await check(cases[0],async()=>{
                    await command('echo "A_B=<"','\nA_B=<\n');
                    await command('a mark; echo "bad','syntax error');
                    await command('echo "$?"|cat','\n2\n');
                    await command('echo alpha beta|grep beta|wc','\n1 2 11\n');
                    await command('cat nofile|wc','\ncat: file error -4: /home/user/nofile (not found)\n0 0 0\n');
                    await command('echo x|wc > out','');
                    assert((await screen()).endsWith('echo x|wc > out\npvsh:~ $'));
                    await command('cat out','\n1 1 2\n');
                    await command('echo x|wc >','syntax error');
                    await command('echo x|cat|cat|cat|cat|cat|cat|cat|wc','\n1 1 2\n');
                    await command('date | wc -c','\n20\n');
                    await command('pavofetch | cat','\nTerminal: 80 x 25\n');
                    assert((await screen()).includes('\nShell: PavoShell\nCPU: '));
                    assert((await screen()).includes('pavofetch | cat'),'pipeline keeps the display');
                    await command('uptime | wc -w','\n3\n');
                    await command('free | wc -w','\n4\n');
                    await command('echo red > colors','');
                    await command('mkdir sized','');
                    await command('echo red > sized/a','');
                    await command('echo blue > sized/z','');
                    await command('ls -lhS sized','\nf 5B z\nf 4B a\n');
                    await command('ls -Sr sized | head -n 1','\na\n');
                    await command('grep red colors|cat','\nred\n');
                    await command('wc colors','\n1 1 4\n');
                    await command('grep -in RED colors','\n1:red\n');
                    await command('cat -n colors | wc -cl','\n1 6\n');
                    await command('stat colors /boot | wc -l','\n2\n');
                    await command('cat colors colors | sort | uniq -c','\n2 red\n');
                });
                await check(cases[1],async()=>{
                    await type('a send|a seven\n');
                    await until(async()=>log().includes('PIPE EARLY CLOSE') && await prompt(),'writer observed close');
                    // The upstream writer failed on close. Only the last exit code counts.
                    await command('status','status code=7');
                    await command('echo red|head -n 1','\nred\n');
                    await command('tail -n 0','');
                    await command('echo blue|tail -n 1','\nblue\n');
                });
                await check(cases[2],async()=>{
                    await command('a mark|cd|a mark','builtins cannot run in pipelines');
                    await repeatCommand('a mark|bad|cat|a mark','unknown command: bad',9);
                    assert(!log().includes('PIPE MARK RAN'));
                    await command('echo eight|cat|cat|cat|cat|cat|cat|cat','\neight\n');
                });
                await check(cases[3],async()=>{
                    const holds=()=> (log().match(/JOB HOLD/g)||[]).length;
                    await command('a|a &','[1] running a|a &');
                    await until(()=>holds()===2,'both running');
                    await type('fg\n');await key('ctrl','z');
                    await until(async()=> (await screen()).includes('[1] stopped a|a &') && await prompt(),'pipeline stopped');
                    await sleep(200);
                    const at=log().length;await sleep(1100);
                    assert(!log().slice(at).includes('JOB ALIVE'));
                    await type('fg\n');
                    await until(()=>log().slice(at).includes('JOB ALIVE'),'continued');
                    await key('ctrl','c');await until(prompt,'pipeline canceled');
                    const end=log().length;await sleep(1100);
                    assert(!log().slice(end).includes('JOB ALIVE'));
                });
                await check(cases[4],async()=>{
                    await command('echo first|tee saved|wc -c','\n6\n');
                    await command('echo last|tee -a saved','\nlast\n');
                    await type('a send|cat|cat|cat|cat|cat|cat|cat|a slow\n');
                    await until(async()=>log().includes('PIPE SLOW OK') && await prompt(),'slow consumer',30000);
                    await reboot();
                    await command('cat saved','\nfirst\nlast\n');
                });
            }
        } else if(jobs || jobOOM) {
            const prompt=async()=> (await screen()).endsWith('pvsh:~ $');
            const held=()=> (log().match(/JOB HOLD/g)||[]).length;
            const shells=()=> (log().match(/PROCESS start pvsh[.]xqtb /g)||[]).length;
            const hold=async()=>{
                const count=held(); await type('a\n');
                await until(()=>held()>count,'foreground started');
            };
            const cancel=async()=>{await key('ctrl','c');await until(prompt,'return to prompt');};
            await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready',60000);
            await until(prompt,'initial prompt');
            if(jobOOM) await check(cases[0],async()=>{
                const before=shells();
                await command('a resident &','[1] running');
                await until(()=>log().includes('JOB RESIDENT'),'background allocation');
                const victim=log().match(/PROCESS start a pid=(0x[0-9A-Fa-f]+)/)[1];
                await type('a pressure\n');
                await until(()=>log().includes('MEM reclaim pid='+victim+' '),'background reclaimed',60000);
                await until(async()=>log().includes('JOB PRESSURE OK') && await prompt(),'foreground allocation succeeded',30000);
                assert((await screen()).includes('[1] not enough memory'));
                assert.equal(shells(),before);
                await command('status','status code=0');
            });
            else {
                await check(cases[0],async()=>{
                    await command("echo '&'",'\n&\n');
                    await command('echo x & y','syntax error');
                    await command('a &','[1] running a &');
                    await hold(); await key('ctrl','z');
                    await until(async()=> (await screen()).includes('[2] stopped a'),'ctrl-z');
                    await command('bg','[2] running a');
                    await command('jobs','jobs\n[1] running a &\n[2] running a');
                    await type('fg\n');await cancel();
                    await command('jobs','jobs\n[1] running a &\npvsh:~ $');
                    await type('fg 1\n');await cancel();
                    const pids=name=>Array.from(log().matchAll(/PROCESS start (\S+) pid=(0x[0-9A-Fa-f]+)/g))
                        .filter(m=>m[1]===name).map(m=>Number(m[2]));
                    const shell=pids('pvsh.xqtb').at(-1), host=pids('conhost.xqtb').at(-1);
                    assert(shell && host);
                    for(const pid of [shell,host]) {
                        const cmd='kill '+pid+' || echo $?';
                        await command(cmd,cmd+'\nkill: permission denied\n1\n');
                    }
                    // The last stage is created first. All three ignore their pipes.
                    const count=held();
                    await command('a | a | a &','[1] running a | a | a &');
                    await until(()=>held()===count+3,'all pipeline members started');
                    const [leader,middle,first]=pids('a').slice(-3);
                    assert.equal(new Set([leader,middle,first]).size,3);
                    await command('kill '+middle+' && echo mid','\nmid\n');
                    await command('jobs','jobs\n[1] running a | a | a &\npvsh:~ $');
                    await command('kill '+leader+' && echo leader','\nleader\n');
                    await command('kill '+first+' && echo last','\nlast\n');
                    const notice='[1] ended reason=3 a | a | a &';
                    await until(async()=> (await screen()).includes(notice) && await prompt(),'pipeline completion');
                    await command('kill '+middle+' || echo $?','kill: process not found\n1\n');
                    await command('jobs','jobs\npvsh:~ $');
                    assert.equal((await screen()).split(notice).length-1,1,'one completion notice');
                    await hold(); await key('ctrl','z');
                    await until(async()=> (await screen()).includes('[1] stopped a') && await prompt(),'slot reused');
                    await command('kill '+pids('a').at(-1)+' && echo stopped','\nstopped\n');
                    await until(async()=> (await screen()).includes('[1] ended reason=3 a\n') && await prompt(),'stopped member canceled');
                    assert.equal(pids('pvsh.xqtb').at(-1),shell);
                });
                await check(cases[1],async()=>{
                    await command('echo durable > saved &','[1] done echo durable');
                    await reboot();await command('cat saved','\ndurable\n');
                });
                await check(cases[2],async()=>{
                    await command('cp slow.bin copied &','[1] running cp');
                    await hold();
                    // ext2 marks the superblock clean only after the Shell commits.
                    const disk=path.join(directory,'data.img');
                    const state=Buffer.alloc(2);
                    const fd=fs.openSync(disk,'r');
                    const clean=()=>{fs.readSync(fd,state,0,2,1082);return state.readUInt16LE()===1;};
                    try {
                        await until(()=>!clean(),'mutation in progress');
                        await until(clean,'commit during foreground',90000);
                    } finally { fs.closeSync(fd); }
                    const file=require('../support/ext2-snapshot')(disk).get('/home/user/copied');
                    assert(file?.data.equals(Buffer.alloc(4*1024*1024,0x5a)));
                    assert(!(await screen()).includes('[1] done cp'));
                    await cancel();
                    await until(async()=> (await screen()).includes('[1] done cp'),'deferred notice');
                });
                await check(cases[3],async()=>{
                    await repeatCommand('echo ok','ok',25);
                    for(let i=1;i<=10;i++) await command('a &','['+i+'] running a &');
                    await command('jobs','[10] running a &');
                    await type('fg 10\n'); await cancel();
                    await command('a &','[10] running a &');
                    const before=shells();
                    await command('exit','repeat exit'); assert.equal(shells(),before);
                    await command('pwd','\n/home/user\n');
                    await key('ctrl','d');
                    await until(async()=> (await screen()).endsWith('active jobs; repeat exit or Ctrl+D to end them\npvsh:~ $'),'EOF warns again');
                    assert.equal(shells(),before);
                    await key('ctrl','d');
                    await until(()=>log().includes('CONSOLE SHELL restarting') && shells()>before,'new Shell');
                    await until(async()=>await prompt() && !(await screen()).includes('repeat exit'),'new prompt');
                    const offset=log().length;
                    await sleep(1200);
                    assert(!log().slice(offset).includes('JOB ALIVE'),'old session jobs stopped');
                    await command('jobs','jobs\npvsh:~ $');
                    await command('echo restarted','\nrestarted\n');
                });
            }
        } else if(background) {
            await until(()=>log().includes('CONSOLE SHELL ready'),'background Shell');
            await check(cases[0],async()=>{
                await type('echo helo'); await key('left');
                await until(async()=>{const s=await screen();return s.includes('background row') && s.endsWith('pvsh:~ $ echo helo');},'redrawn draft');
                await key('l');
                await until(async()=>(await screen()).endsWith('pvsh:~ $ echo hello'),'caret preserved');
                await key('ret');
                await until(async()=>{const s=await screen();return s.includes('\nhello\n') && s.endsWith('pvsh:~ $');},'command during background output');
            });
        } else if(namespace) {
            await until(()=>log().includes('CONSOLE SHELL ready'),'namespace console');
            await until(async()=>(await screen()).endsWith('pvsh:~ $'),'home prompt');
            await check(cases[0],async()=>{
                await command('pwd','\n/home/user\n');
                await command('ls /','apps/');
                for(const name of ['boot/','home/'])assert((await screen()).includes(name));
                await command('cd /boot','','pvsh:/boot $');
                await command('pwd','\n/boot\n','pvsh:/boot $');
                await command('cd ~','');
                await command('cd -','','pvsh:/boot $');
                await command('cd ~','');
            });
            await check(cases[1],async()=>{
                await type('cd /ho\tus\t');
                await until(async()=>(await screen()).endsWith('cd /home/user/'),'complete across mount');
                await key('ret');
                await until(async()=>(await screen()).endsWith('pvsh:~ $'),'completed cd');
            });
            await check(cases[2],async()=>{
                await command('app.xqtb one two','\nhello one two\n');
                await command('hello-fixture.xqtb one two','pvsh:~ $ hello-fixture.xqtb one two\nhello one two\n');
            });
            await check(cases[3],async()=>{
                await command('cat existing','\nold contents\n');
                await command('echo new > saved','');
                await reboot();
                await command('cat existing','\nold contents\n');
                await command('cat saved','\nnew\n');
            });
        } else if(startup) {
            await check(cases[0],async()=>{
                await until(()=>log().includes('CONSOLE SHELL ready'),'startup console');
                assert(log().includes(`PAVONIS BUILD ID: ${build.buildId}`));
                assert(!log().includes('PAVONIS SHELL BRIDGE'));
                await until(async()=> (await screen()).endsWith('pvsh:~ $'),'startup shell');
                await command('hello-fixture.xqtb one two','\nhello one two\n');
                await command('status','status code=42 ');
            });
        } else if(fallback){
            await check(cases[0],async()=>{
                await until(()=>log().includes('CONSOLE SHELL ready'),'fallback Shell');
                await until(async()=>{
                    const s=await screen();
                    return s.includes('damaged or unclean') && s.includes('Files were not erased.') &&
                        s.includes('~ = /home/user (read-only)') && s.endsWith('pvsh:~ $');
                },'visible fallback reason');
                await type('pavoshell\n');
                await until(async()=>{
                    const s=await screen();
                    return s.startsWith('######') && !s.includes('Files were not erased.') &&
                        s.includes('~ = /home/user (read-only)') && s.endsWith('pvsh:~ $');
                },'redisplay keeps read-only status without replaying disk warnings');
                await command('pwd','/');
                await command('aliases init','read-only filesystem');
                await command('colors init','read-only filesystem');
            });
        }else if (oom) {
            await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready',60000);
            await until(async()=>(await screen()).endsWith('pvsh:~ $'),'initial prompt');
            await check(cases[0],async()=> {
                if(oomLarge) assert(log().includes('LARGE SHELL READY'));
                const before=(log().match(/CONSOLE SHELL ready/g)||[]).length;
                await type('echo oom\n');
                await until(async()=>{const s=await screen();return s.includes('ended: not enough memory')&&s.endsWith('pvsh:~ $');},'OOM returns to surviving Shell',60000);
                assert.equal((log().match(/CONSOLE SHELL ready/g)||[]).length,before,'same Shell survives');
                assert(!log().includes('CONSOLE OOM UNEXPECTED SUCCESS'));
                await command('echo bulk','OUTPUT DONE');
            });
        } else if (audit) {
            await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready');
            await until(async()=>(await screen()).endsWith('pvsh:~ $'),'initial prompt');
            const readyCount=()=> (log().match(/CONSOLE SHELL ready/g)||[]).length;
            await check(cases[0],async()=> {
                const before=readyCount(); await type('echo read\n');
                await until(async()=>(await screen()).includes('INPUT READY'),'reader');
                await key('up'); await key('esc'); await key('shift','1'); await until(()=>log().includes('CONSOLE input rejected: not enough memory'),'injected input OOM'); await key('ctrl','c');
                await until(async()=>(await screen()).endsWith('pvsh:~ $'),'cancel after rejected keys');
                assert.equal(readyCount(),before,'input rejection keeps original session');
            });
            await check(cases[1],async()=> {
                const before=readyCount(); await type('echo read\n');
                await until(async()=>(await screen()).endsWith('INPUT READY'),'line reader');
                await type('x'.repeat(1025)+'\n');
                await until(async()=>{const s=await screen();return s.includes('LINE PASS')&&s.endsWith('pvsh:~ $');},'full line still accepts Enter');
                assert.equal(readyCount(),before,'line overflow keeps session');
            });
            await check(cases[2],async()=> {
                for(let i=0;i<6;++i) {
                    const before=readyCount(); await key('ctrl','r');
                    await until(()=>readyCount()===before+1,'kernel restarts exited conhost',5000);
                    await until(async()=>(await screen()).endsWith('pvsh:~ $'),'replacement prompt');
                }
            });
            await check(cases[3],async()=> {
                await command('echo bulk','OUTPUT DONE');
                assert(log().includes('CONSOLE BULK PASS')&&!log().includes('CONSOLE BULK FAIL'),'300 lines finish within 40 guest ticks');
            });
            await check(cases[4],async()=> {
                const before=readyCount();
                for(let i=0;i<8;++i) {
                    await type('echo read\n'); await key('ctrl','c');
                    await until(async()=>(await screen()).endsWith('pvsh:~ $'),'handoff cancellation');
                }
                assert.equal(readyCount(),before,'handoff cancellation never terminates Shell');
            });
        } else if (persistence) {
            const snapshot = () => require('../support/ext2-snapshot')(path.join(directory,'data.img'));
            await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready');
            await check(cases[0],async()=>{
                const history='/home/user/.pvsh_history';
                assert(!snapshot().has(history));
                await command('history on','');
                await command('echo $HOME','/home/user');
                await command(' echo private','\nprivate\n');
                await command('history save','');
                const first=snapshot().get(history).data.toString();
                assert(first.includes('echo $HOME\n') && !first.includes('private'));
                // Another writer publishes one complete record before this session exits.
                await command('echo external >> .pvsh_history','');
                await command('echo local','\nlocal\n');
                const offset=log().length;
                await type('exit\n');
                await until(()=>log().slice(offset).includes('CONSOLE SHELL restarting'),'history exit');
                await until(async()=> (await screen()).endsWith('pvsh:~ $'),'restarted shell');
                const merged=snapshot().get(history).data.toString();
                assert(merged.includes('\nexternal\n') && merged.includes('echo local\n'));
                assert.equal(merged.split('echo $HOME\n').length,2);
                await command('mkdir work persist-dir','');
                await command('echo original > work/file','');
                // Run the installed example, then verify the same bytes after
                // glob expansion, a pipeline, redirected output and reboot.
                await command('hello >persist-dir/file.txt && echo ready','\nready\n');
                await command('cat persist-dir/*.txt | grep Hello >result','');
                await command("find persist-dir -name '*.txt' | wc -l","\n1\n");
                await command('echo ok || rm persist-dir/*.txt','\nok\n');
                await command('touch kept.txt','');
                await command('cp -r persist-dir backup','');
                const hello='Hello, Pavonis!\n';
                assert.equal(snapshot().get('/home/user/persist-dir/file.txt')?.data.toString(),hello);
                assert(snapshot().has('/home/user/kept.txt'));
                await command('mkdir -p work/a work/file/b work/c','mkdir: file error -18: work/file/b');
                await command('status','status code=1 ');
                await reboot();
                await command('history','echo $HOME');
                await command('history clear','');
                assert.equal(snapshot().get(history).data.length,14);
                await command('history off','');
                assert(snapshot().get(history).data.toString().startsWith('PVH1-'));
                const tree=snapshot();
                assert.equal(tree.get('/home/user/backup/file.txt')?.data.toString(),hello);
                assert.equal(tree.get('/home/user/result')?.data.toString(),hello);
                await command('rm -r backup','');
                assert(tree.get('/home/user/work/a')?.dir && tree.get('/home/user/work/c')?.dir);
                assert.equal(tree.get('/home/user/work/file')?.data.toString(),'original\n');
                assert(!tree.has('/home/user/work/file/b'));
                await command('cat persist-dir/file.txt','\nHello, Pavonis!\n');
            });
            await check(cases[1],async()=>{
                await command('echo beta >> persist-dir/file.txt','');
                await command('mv persist-dir/file.txt persist-dir/moved.txt','');
                const saved=snapshot();assert(!saved.has('/home/user/persist-dir/file.txt'));
                assert.equal(saved.get('/home/user/persist-dir/moved.txt')?.data.toString(),'Hello, Pavonis!\nbeta\n');
                await command('echo corrupt > .pvsh_history','');
                await reboot();
                assert(!snapshot().has('/home/user/backup'));
                assert.equal(snapshot().get('/home/user/.pvsh_history').data.toString(),'corrupt\n');
                await command('cat persist-dir/moved.txt','\nHello, Pavonis!\nbeta\n');
            });
            await check(cases[2],async()=>{
                await command('rm persist-dir/moved.txt work/file','');
                await command('rmdir work/a work/c work persist-dir','');
                assert(![...snapshot().keys()].some(p=>p==='/home/user/persist-dir'||p.startsWith('/home/user/persist-dir/')));
                await reboot();await command('ls','kept.txt');
                const saved=snapshot();assert(!saved.has('/home/user/work'));assert(saved.has('/home/user/kept.txt'));
                assert(![...saved.keys()].some(p=>p==='/home/user/persist-dir'||p.startsWith('/home/user/persist-dir/')));
            });
        } else {
        await check(cases[0],async()=>{await until(()=>log().includes('CONSOLE SHELL ready'),'autostart');
            assert(log().includes(`PAVONIS BUILD ID: ${build.buildId}`));assert(!log().includes('PAVONIS SHELL BRIDGE'));
            await until(async()=>(await screen()).endsWith('pvsh:~ $'),'visible prompt');
            await sleep(100);
            await confirmIdle();});
        await check(cases[1],async()=>{await type('echo helo');await key('left');await type('l');await key('ret');
            await until(async()=>/\nhello\n/.test(await screen()),'cursor edit');await key('up');await key('ret');
            await until(async()=>((await screen()).match(/\nhello\n/g)||[]).length===2,'history');});
        await check(cases[2],async()=>{await command('ps','PPID'); assert((await screen()).includes('user '),'session user scheduling class');
            await command('status','elapsed_us=');
            assert((await screen()).includes('system_us='), 'status uses completion accounting');
            await command('echo saved > console.txt','');
            await command('cat console.txt','\nsaved\n');
            await command("echo -e '" + 'row\\n'.repeat(24) + "last' > page.txt",'');
            await command('cat page.txt','\nlast\n');});
        await check(cases[3],async()=>{
            const starts=()=>log().match(/PROCESS start (pvsh|conhost)\.xqtb /g).length;
            const before=starts();
            await type('cp slow.bin canceled.bin\n');await sleep(300);
            await key('ctrl','c');await key('ctrl','c');
            await until(async()=>(await screen()).endsWith('pvsh:~ $'),'cancel');await command('echo resumed','\nresumed\n');
            assert.equal(starts(),before,'repeat cancel keeps the same console and shell');
            const offset=log().length;
            await type('cat >partial\n');
            await until(()=>log().slice(offset).includes('PROCESS start gcmd.xqtb'),'worker launched');
            await sleep(250); await type('alpha\nbeta\n');
            await until(async()=> (await screen()).includes('\nalpha\nbeta'),'two lines accepted');
            await sleep(250); await key('ctrl','c');
            await until(async()=> (await screen()).endsWith('pvsh:~ $'),'cancel interactive cat');
            await command('cat partial','cat partial\nalpha\nbeta\npvsh:~ $');
            await command('clear',''); await key('ctrl','c'); await command('status','status code=130');
            await command('clear',''); await type('echo unwanted'); await key('ctrl','c');
            await until(async()=>(await screen()).endsWith('pvsh:~ $'),'draft canceled');
            await key('up'); await key('down');
            assert((await screen()).endsWith('pvsh:~ $'),'history does not restore canceled draft');
            await command('status','status code=130'); await command('echo fresh','\nfresh\n');
            assert(!(await screen()).includes('\nunwanted\n'),'canceled draft never executes');});
        await check(cases[4],async()=>{await key('ctrl','spc');await command('echo nihao','\nnihao\n');});
        await check(cases[5],async()=>{const before=log().length;await key('ctrl','d');
            await until(()=>log().slice(before).includes('CONSOLE SHELL restarting'),'restart');
            await until(async()=>{const s=await screen();return !s.includes('nihao')&&s.endsWith('pvsh:~ $');},'new prompt');await command('echo restarted','\nrestarted\n');});
        await check(cases[6],async()=>{
            // A long wrapped command plus its output exercises the same circular history.
            await command('echo '+ 'abcdefghij'.repeat(16),'abcdefghij');
            await command('help','');
            const live = await screen();
            await key('shift','pgup');
            await until(async()=>{const s=await screen();return s!==live&&s.split('\n')[24]==='pvsh:~ $';},'pinned prompt');
            const older=await screen();
            await sleep(200);assert.equal(await screen(),older,'history stays still while idle');
            await key('shift','pgdn');
            await until(async()=>(await screen())===live,'return to live output');
        });
        await check(cases[7],async()=>{
            await type('echo draft');await key('shift','pgup');
            await until(async()=>(await screen()).split('\n')[24]==='pvsh:~ $ echo draft','pinned draft');
            await key('left');await type('x');await key('ret');
            await until(async()=>{const s=await screen();return s.includes('\ndrafxt\n')&&s.endsWith('pvsh:~ $');},'resume draft editing');
        });
        await check(cases[8],async()=>{
            await type('cp slow.bin scroll.bin\n');await sleep(300);
            await key('shift','pgup');
            const before=(await screen()).split('\n').slice(0,24).join('\n');
            await sleep(3400);
            await until(async()=>{const lines=(await screen()).split('\n');
                return lines[24]==='pvsh:~ $'&&lines.slice(0,24).join('\n')===before;
            },'new output keeps history anchored',60000);
            await key('shift','pgdn');
            await until(async()=>{const s=await screen();return s.includes('pvsh:~ $ cp slow.bin scroll.bin\n')&&s.endsWith('pvsh:~ $');},'completed command retained');
        });
        }
        assert.deepEqual(report.cases.map(item=>item.id),cases,'console cases match --list');
        assert.equal(sources().sha256,build.sourceSha256,'source unchanged during tests');report.result='PASS';
    } catch(e){report.error=e.stack;throw e;}
    finally{await stop();
        assert(fs.readFileSync(path.join(directory,"PAVONIS.img")).equals(bootDisk),"boot disk changed");
        fs.writeFileSync(path.join(directory,'console-report.json'),JSON.stringify(report,null,2));console.log('Report: '+directory);}
}
main(process.argv[2]).catch(e=>{console.error(e);process.exitCode=1;});
