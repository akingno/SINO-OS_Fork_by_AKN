'use strict';
const fs = require('node:fs');
const path = require('node:path');
const {execFileSync} = require('node:child_process');
const {createHash} = require('node:crypto');
const root = path.resolve(__dirname,'..');
const {programs}=require('./user-programs');
const builtins=programs(true).compile;
const extra = {
    probe:['scheduler','event','thread','pid'].map(n=>'tests/guest/'+n+'_probe.cpp'),
    fstest:['tests/guest/file_io_probe.cpp']
};

function valid(name) {
    return /^[a-z][a-z0-9_-]{0,25}$/.test(name) &&
        !/^(con|prn|aux|nul|com[1-9]|lpt[1-9]|entry|runtime|all)$/.test(name);
}
function targets(dir, selection) {
    const apps = new Map();
    for (const [name,source] of builtins) apps.set(name,[source,...(extra[name]||[])]);
    apps.set('pvsh-bridge',apps.get('pvsh'));
    const system = selection==='--system';
    const shipped = new Map(programs(false).bundled);
    const entries=fs.readdirSync(dir,{withFileTypes:true}).sort((a,b)=>a.name.localeCompare(b.name));
    for (const file of entries) {
        if (file.isFile() && !/\.cpp$/i.test(file.name)) continue;
        const name = file.isDirectory() ? file.name : path.basename(file.name,'.cpp');
        if (system && !shipped.has(name) && !apps.has(name)) continue;
        if (!system && selection!=='--all' && name!==selection) continue;
        if (!valid(name) || /^elf-(crash|independent|huge|linux|data|large|text|ro|short|other)$/.test(name) || apps.has(name) || file.isSymbolicLink())
            throw Error('Invalid or duplicate XQTB name: '+file.name);
        if (system && shipped.get(name)!=='apps/'+file.name)
            throw Error('Unexpected bundled source for '+name);
        const files = file.isDirectory()
            ? fs.readdirSync(path.join(dir,name)).filter(f=>f.endsWith('.cpp')).sort().map(f=>name+'/'+f)
            : [file.name];
        if (!files.length || files.some(f=>/[\t\r\n]/.test(f) || !fs.lstatSync(path.join(dir,f)).isFile()))
            throw Error('Expected regular .cpp files for '+name);
        apps.set(name,files.map(f=>'apps/'+f));
    }
    if (system) for (const name of shipped.keys()) {
        if (!apps.has(name)) throw Error('Missing bundled application '+name);
    }
    if (system || selection==='--all') return apps;
    if (!apps.has(selection)) throw Error('Unknown XQTB program: '+selection);
    return new Map([[selection,apps.get(selection)]]);
}
function discover(dir) { return targets(dir,'--all'); }
function systemPlan(dir=path.join(root,'apps')) { return targets(dir,'--system'); }

function verifySystem(folder,action,dir) {
    const plan=systemPlan(dir);
    const manifest=JSON.parse(fs.readFileSync(path.join(folder,'manifest.json')));
    if (manifest.selection!=='--system' || manifest.action!==action || manifest.files.length!==plan.size)
        throw Error('Wrong system build or target count');
    const files=new Map();
    for (const item of manifest.files) {
        const {name,sources,bytes,sha256}=item;
        if (!plan.has(name) || files.has(name) || JSON.stringify(plan.get(name))!==JSON.stringify(sources))
            throw Error('Unexpected, duplicate or mismatched system target '+name);
        const data=fs.readFileSync(path.join(folder,name+'.xqtb'));
        if (data.length!==bytes || digest(data)!==sha256) throw Error('Invalid system artifact '+name);
        files.set(name,data);
    }
    return files;
}

const sdkInputs = ['user/platform/include','user/platform/runtime','src32/api.h',
    'src32/terminal_cells.h','src32/types.h','src32/calendar_day.h','src32/task/xqtb.h'];
const digest = bytes=>createHash('sha256').update(bytes).digest('hex');
function copyTree(from,to) {
    const stat=fs.lstatSync(from);
    if (stat.isDirectory()) {
        fs.mkdirSync(to,{recursive:true});
        for (const name of fs.readdirSync(from)) copyTree(path.join(from,name),path.join(to,name));
    } else {
        if (!stat.isFile()) throw Error('Expected regular input: '+from);
        fs.mkdirSync(path.dirname(to),{recursive:true});
        fs.copyFileSync(from,to);
    }
}
function treeHash(base,inputs) {
    const rows=[];
    function visit(file) {
        const absolute=path.join(base,file);
        if (fs.lstatSync(absolute).isDirectory()) {
            for (const child of fs.readdirSync(absolute).sort()) visit(file+'/'+child);
        } else rows.push([file,digest(fs.readFileSync(absolute))]);
    }
    inputs.forEach(visit);
    return digest(JSON.stringify(rows));
}
function exportSdk(destination=path.join(require('./output').run('sdk'),'sdk')) {
    for (const f of sdkInputs) copyTree(path.join(root,f),path.join(destination,f));
    fs.writeFileSync(path.join(destination,'sdk.json'),JSON.stringify({sha256:treeHash(destination,sdkInputs)})+'\n');
    return destination;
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
function build(selection,{dir=path.join(root,'apps'),out,action='build',sdk,requires=[]}={}) {
    const batch=selection==='--all'||selection==='--system';
    if (!batch && !valid(selection)) throw Error('Usage: node tools/build-xqtb.js <name|--all>');
    if (out===undefined) out=path.join(require('./output').run('xqtb'),'apps');
    fs.mkdirSync(out,{recursive:true});
    const destination = path.join(out,batch?'all':selection);
    const temp = fs.mkdtempSync(path.join(out,'.work-'));
    try {
        const plan=[...targets(dir,selection)];
        const standalone=!batch && plan[0][1][0].startsWith('apps/');
        if (!standalone && (sdk || requires.length)) throw Error('SDK and features require a single application');
        if (requires.some(f=>!/^[a-z][a-z0-9._-]*$/.test(f)) || new Set(requires).size!==requires.length)
            throw Error('Invalid or duplicate feature');
        const input = path.join(temp,'input'), result = path.join(temp,'result');
        fs.mkdirSync(input); fs.mkdirSync(result);
        const copy = (source,target)=>fs.cpSync(source,path.join(input,target),{recursive:true});
        // Standalone builds use a closed staging tree. The trusted console
        // and each system command declare their own additional inputs.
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
            ? [...sdkInputs,...(own || [])] : ['user','src32'];
        for (const f of [...sources,'tools/xqtb','tools/build-xqtb.js','tools/user-programs.js'])
            copyTree(path.join(sdk && sdkInputs.includes(f)?sdk:root,f),path.join(input,f));
        const sdkSha256=treeHash(input,sdkInputs);
        if (sdk && JSON.parse(fs.readFileSync(path.join(sdk,'sdk.json'))).sha256!==sdkSha256)
            throw Error('SDK digest mismatch');
        if (plan.some(([,files])=>files.some(f=>f.startsWith('tests/')))) {
            copy(path.join(root,'tests/guest'),'tests/guest');
            for (const f of ['retired-file-wire.h'])
                copy(path.join(root,'tests/support',f),'tests/support/'+f);
        }
        for (const [name,files] of plan) if (files[0].startsWith('apps/')) {
            const item = files[0].split('/')[1];
            copyTree(path.join(dir,item),path.join(input,'apps',item));
        }
        if (action==='test'||action==='bridge') copy(path.join(root,'tests/host/xqtb'),'tests/host/xqtb');
        fs.writeFileSync(path.join(input,'plan.tsv'),plan.map(row=>row.flat().join('\t')+'\n').join(''));
        const bytes = debian(input,action);
        execFileSync('tar',['-C',result,'-xf','-'],{input:bytes});
        const hash = file=>createHash('sha256').update(fs.readFileSync(file)).digest('hex');
        const files = plan.map(([name,sources])=>{
            const binary=path.join(result,name+'.xqtb');
            const layout=fs.readFileSync(path.join(result,name+'.layout'),'utf8');
            const abi=/^entry=40000000 abi=(\d+) /.exec(layout);
            if (!abi) throw Error('Missing validated ABI for '+name);
            const item={name,sources,architecture:'i386',format:'ELF32',abi:Number(abi[1]),
                requires:[...requires].sort(),sdkSha256,bytes:fs.statSync(binary).size,sha256:hash(binary)};
            if (sources[0].startsWith('apps/')) {
                item.sourceSha256=treeHash(input,['apps/'+sources[0].split('/')[1]]);
            }
            return {...item,buildId:digest(JSON.stringify(item))};
        });
        const manifest = {selection,action,inputs:hash(path.join(result,'inputs.sha256')),files};
        if (standalone) fs.renameSync(input,path.join(result,'inputs'));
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
module.exports={build,discover,systemPlan,verifySystem,exportSdk};
if (require.main===module) {
    try {
        const [name,...args]=process.argv.slice(2);
        if (name==='--export-sdk' && !args.length) console.log(exportSdk());
        else {
            if (!name || name==='--system' || args.length%2) throw Error('Expected <name|--all> [--apps dir] [--sdk dir] [--requires feature]');
            const options={requires:[]};
            for (let i=0;i<args.length;i+=2) {
                if (args[i]==='--requires') options.requires.push(args[i+1]);
                else if (args[i]==='--apps') options.dir=path.resolve(args[i+1]);
                else if (args[i]==='--sdk') options.sdk=path.resolve(args[i+1]);
                else throw Error('Unknown option '+args[i]);
            }
            if (options.dir && name!=='--all' && (builtins.some(([id])=>id===name) || name==='pvsh-bridge'))
                throw Error('Reserved system target '+name);
            console.log(build(name,options));
        }
    } catch (error) { console.error(error.message); process.exitCode=1; }
}
