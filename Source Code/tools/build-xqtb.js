'use strict';
const fs = require('node:fs');
const path = require('node:path');
const {execFileSync} = require('node:child_process');
const {createHash} = require('node:crypto');
const root = path.resolve(__dirname,'..');
const builtins = require('./user-programs').programs(true,[]).compile;
const extra = {
    probe:['scheduler','event','thread','pid'].map(n=>'tests/guest/'+n+'_probe.cpp'),
    fstest:['tests/guest/file_io_probe.cpp']
};

function valid(name) {
    return /^[a-z][a-z0-9_-]{0,25}$/.test(name) &&
        !/^(con|prn|aux|nul|com[1-9]|lpt[1-9]|entry|runtime|all)$/.test(name);
}
function discover(dir) {
    const apps = new Map();
    for (const [name,source] of builtins) apps.set(name,[source,...(extra[name]||[])]);
    // Keep the old /boot/hello test fixture distinct from the new example app.
    apps.set('hello-fixture',['tests/guest/hello.cpp']);
    apps.set('pvsh-bridge',apps.get('pvsh'));
    for (const file of fs.readdirSync(dir,{withFileTypes:true}).sort((a,b)=>a.name.localeCompare(b.name))) {
        if (file.isFile() && !/\.cpp$/i.test(file.name)) continue;
        const name = file.isDirectory() ? file.name : path.basename(file.name,'.cpp');
        if (!valid(name) || /^elf-(crash|independent|huge|linux|data|large|text|ro|short|other)$/.test(name) || apps.has(name) || file.isSymbolicLink())
            throw Error('Invalid or duplicate XQTB name: '+file.name);
        const files = file.isDirectory()
            ? fs.readdirSync(path.join(dir,name)).filter(f=>f.endsWith('.cpp')).sort().map(f=>name+'/'+f)
            : [file.name];
        if (!files.length || files.some(f=>/[\t\r\n]/.test(f) || !fs.lstatSync(path.join(dir,f)).isFile()))
            throw Error('Expected regular .cpp files for '+name);
        apps.set(name,files.map(f=>'apps/'+f));
    }
    return apps;
}

// One round trip per batch. No drive mount, root account or shell interpolation of paths.
function debian(input, action) {
    const options = {maxBuffer:128*1024*1024,stdio:['pipe','pipe','inherit'],windowsHide:true};
    const archive = execFileSync('tar',['-C',input,'-cf','-','.'],options);
    const script = 'set -eu; work=$(mktemp -d); trap \'rm -rf "$work"\' EXIT; cd "$work"; '+
        'tar -xf -; bash tools/xqtb/build.sh "$1" >&2; tar -C out -cf - .';
    const args = ['bash','-ec',script,'xqtb',action];
    const win = process.platform==='win32';
    const result = execFileSync(win?'wsl.exe':'bash',win?['-d','Debian','--exec',...args]:args.slice(1),
        {...options,input:archive});
    return result;
}
function build(selection,{dir=path.join(root,'apps'),out,action='build'}={}) {
    if (selection!=='--all' && !valid(selection)) throw Error('Usage: node tools/build-xqtb.js <name|--all>');
    if (out===undefined) out=path.join(require('./output').run('xqtb'),'apps');
    fs.mkdirSync(out,{recursive:true});
    const batch = selection==='--all';
    const destination = path.join(out,batch?'all':selection);
    const temp = fs.mkdtempSync(path.join(out,'.work-'));
    try {
        const apps = discover(dir);
        if (!batch && !apps.has(selection)) throw Error('Unknown XQTB program: '+selection);
        const plan = batch ? [...apps] : [[selection,apps.get(selection)]];
        const input = path.join(temp,'input'), result = path.join(temp,'result');
        fs.mkdirSync(input); fs.mkdirSync(result);
        const copy = (source,target)=>fs.cpSync(source,path.join(input,target),{recursive:true});
        // Standalone builds use a closed staging tree. The trusted console
        // and each system command declare their own additional inputs.
        const sdk = ['user/platform/include','user/platform/runtime','src32/api.h',
            'src32/terminal_cells.h','src32/types.h','src32/calendar_day.h','src32/task/xqtb.h'];
        const shell = ['user/shell','user/platform/lib/elf_symbols.h','src32/product-version.h',
            ...['shell_text','shell_echo','filter_args','ls_options','find_args','du_args',
                'path_args','shell_banner','shell_commands','integer'].map(n=>'user/commands/'+n+'.h')];
        const privateInputs = new Map([
            ['pvsh',shell],['pvsh-bridge',shell],
            ['gcmd',['user/commands','user/platform/lib/cpu_name.h','src32/product-version.h']],
            ['edit',['user/editor','user/commands/shell_commands.h']],
            ['conhost',['user/platform/services/conhost','src32/keyboard.h','src32/remote_wire.h']]
        ]);
        const own = privateInputs.get(selection);
        const sources = !batch && (own || plan[0][1][0].startsWith('apps/'))
            ? [...sdk,...(own || [])] : ['user','src32'];
        for (const f of [...sources,'tools/xqtb','tools/build-xqtb.js','tools/user-programs.js'])
            copy(path.join(root,f),f);
        if (plan.some(([,files])=>files.some(f=>f.startsWith('tests/')))) {
            copy(path.join(root,'tests/guest'),'tests/guest');
            for (const f of ['sha256.h','retired-file-wire.h'])
                copy(path.join(root,'tests/support',f),'tests/support/'+f);
        }
        for (const [name,files] of plan) if (files[0].startsWith('apps/')) {
            const item = files[0].split('/')[1];
            copy(path.join(dir,item),'apps/'+item);
        }
        if (action==='test'||action==='bridge') copy(path.join(root,'tests/host/xqtb'),'tests/host/xqtb');
        fs.writeFileSync(path.join(input,'plan.tsv'),plan.map(row=>row.flat().join('\t')+'\n').join(''));
        const bytes = debian(input,action);
        execFileSync('tar',['-C',result,'-xf','-'],{input:bytes});
        const hash = file=>createHash('sha256').update(fs.readFileSync(file)).digest('hex');
        const files = plan.map(([name,sources])=>({name,sources,sha256:hash(path.join(result,name+'.xqtb'))}));
        const manifest = {inputs:hash(path.join(result,'inputs.sha256')),files};
        fs.writeFileSync(path.join(result,'manifest.json'),JSON.stringify(manifest,null,2)+'\n');
        // Only replace a successful previous build of this exact target.
        if (fs.existsSync(destination)) fs.renameSync(destination,path.join(temp,'old'));
        fs.renameSync(result,destination);
        return destination;
    } catch (error) {
        // A failed compilation must not leave a stale deployable binary.
        if (fs.existsSync(destination)) {
            for (const file of fs.readdirSync(destination))
                if (file.endsWith('.xqtb') || file==='manifest.json') fs.unlinkSync(path.join(destination,file));
        }
        throw error;
    } finally { fs.rmSync(temp,{recursive:true,force:true}); }
}
module.exports={build,discover};
if (require.main===module) {
    try {
        if (process.argv.length!==3) throw Error('Specify one program or --all');
        console.log(build(process.argv[2]));
    } catch (error) { console.error(error.message); process.exitCode=1; }
}
