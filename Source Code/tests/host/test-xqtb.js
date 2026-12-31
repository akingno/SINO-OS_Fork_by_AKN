'use strict';
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const {build,discover,systemPlan,verifySystem,exportSdk} = require('../../tools/build-xqtb');
const verified = ['identity','headers','note','layout','bounds','segments','symbols'];
const names = [...verified,'reproducible','failure','discovery'];
const ids = names.map(n=>'xqtb.'+n);
if (process.argv.length===3 && process.argv[2]==='--list') {
    console.log(ids.join('\n')+'\n'+ids.length+' cases');
    process.exit(0);
}
assert.equal(process.argv.length,2);
const base = path.resolve(__dirname,'../../../Build Output/dev/runs');
fs.mkdirSync(base,{recursive:true});
const run = fs.mkdtempSync(path.join(base,'xqtb-'));
const file = path.join(run,'xqtb-report.json');
const report = {result:'FAIL',cases:[]};
function pass(name) {
    const id = 'xqtb.'+name;
    assert.equal(id,ids[report.cases.length]);
    report.cases.push({id,result:'PASS'});
}
try {
    const out = path.join(run,'objects');
    const first = build('--all',{out,action:'test'});
    const checks = fs.readFileSync(path.join(first,'verified.txt'),'utf8').trim().split('\n');
    assert.deepEqual(checks,verified);
    checks.forEach(pass);
    const second = build('--all',{out:path.join(run,'repeat')});
    const manifest = dir => JSON.parse(fs.readFileSync(path.join(dir,'manifest.json')));
    assert.deepEqual(manifest(first).files,manifest(second).files);
    for (const {name} of manifest(first).files)
        assert(fs.readFileSync(path.join(first,name+'.xqtb')).equals(fs.readFileSync(path.join(second,name+'.xqtb'))),name);
    // Cross-check each isolated target against the already verified batch.
    for (const name of ['hello','pvsh','gcmd','edit','conhost']) {
        const isolated=build(name,{out});
        const inputs=fs.readFileSync(path.join(isolated,'inputs.sha256'),'utf8');
        assert(!/ \.\/(?:tests\/|src32\/.*\.cpp)/.test(inputs),name);
        if (name!=='conhost') assert(!inputs.includes('./user/platform/services/'),name);
        if (name==='hello') assert(!/ \.\/user\/(?:commands|shell|editor|platform\/lib)\//.test(inputs));
        assert.deepEqual(manifest(isolated).files,manifest(first).files.filter(f=>f.name===name));
    }
    pass('reproducible');

    const dir = path.join(run,'test apps');
    fs.mkdirSync(dir);
    const multi = path.join(dir,'multi');
    fs.mkdirSync(multi);
    fs.writeFileSync(path.join(multi,'main.cpp'),'int answer(); int main() {return answer();}\n');
    fs.writeFileSync(path.join(multi,'answer.cpp'),'int answer() {return 42;}\n');
    const selected = build('multi',{out,dir});
    assert.deepEqual(manifest(selected).files.map(f=>[f.name,f.sources.length]),[['multi',2]]);
    fs.writeFileSync(path.join(multi,'main.cpp'),'#error deliberate-compile-failure\n');
    assert.throws(()=>build('multi',{out,dir}),e=>e.status>0);
    assert(!fs.existsSync(path.join(selected,'multi.xqtb')) && !fs.existsSync(path.join(selected,'manifest.json')));
    pass('failure');
    for (const bad of ['pvsh','hello-fixture','multi','Upper','a.b','a'.repeat(27)]) {
        const invalid = path.join(dir,bad+'.cpp');
        fs.writeFileSync(invalid,'');
        assert.throws(()=>discover(dir),/Invalid or duplicate/);
        fs.unlinkSync(invalid);
    }
    // Work only in this run. A broken, unbundled target must not enter the
    // production plan, the system fingerprint or the staged compiler inputs.
    const hello=path.join(dir,'hello.cpp');
    assert.throws(()=>systemPlan(dir),/Missing bundled/);
    const original=fs.readFileSync(path.resolve(__dirname,'../../apps/hello.cpp'),'utf8');
    fs.writeFileSync(hello,original);
    const fingerprint=()=>require('../../tools/dev-run').sources(dir).sha256;
    const before=fingerprint();
    fs.appendFileSync(path.join(multi,'main.cpp'),'// changed animation\n');
    assert.equal(fingerprint(),before);
    const built=build('--system',{out:path.join(run,'system'),dir});
    const packed=verifySystem(built,'build',dir);
    assert(packed.has('hello') && !packed.has('multi'));
    assert(!fs.readFileSync(path.join(built,'inputs.sha256'),'utf8').includes('apps/multi/'));
    assert.throws(()=>verifySystem(built,'remote',dir),/Wrong system/);
    const originalManifest=fs.readFileSync(path.join(built,'manifest.json'));
    const list=manifest(built);
    const entry=list.files.find(f=>f.name==='hello');
    const save=()=>fs.writeFileSync(path.join(built,'manifest.json'),JSON.stringify(list));
    entry.sources=['apps/multi/main.cpp']; save();
    assert.throws(()=>verifySystem(built,'build',dir),/mismatched/);
    entry.sources=['apps/hello.cpp']; entry.sha256='0'.repeat(64); save();
    assert.throws(()=>verifySystem(built,'build',dir),/Invalid system artifact/);
    fs.writeFileSync(path.join(built,'manifest.json'),originalManifest);

    const sdk=exportSdk();
    const version=(number)=>{
        fs.writeFileSync(hello,original.replace('Hello, Pavonis!','Hello v'+number+'!'));
        const folder=build('hello',{dir,sdk,out:path.join(run,'version-'+number),requires:['streams']});
        const [item]=manifest(folder).files;
        assert.equal(item.name,'hello');
        assert.equal(item.abi,1);
        assert.equal(item.architecture,'i386');
        assert.equal(item.format,'ELF32');
        assert.deepEqual(item.requires,['streams']);
        assert.equal(item.bytes,fs.statSync(path.join(folder,'hello.xqtb')).size);
        assert.equal(item.sdkSha256,JSON.parse(fs.readFileSync(path.join(sdk,'sdk.json'))).sha256);
        assert(fs.existsSync(path.join(folder,'inputs/apps/hello.cpp')));
        return item;
    };
    const a=version(1), b=version(2);
    assert.notEqual(fingerprint(),before);
    assert.notEqual(a.sha256,b.sha256);
    assert.notEqual(a.buildId,b.buildId);
    assert.equal(a.sdkSha256,b.sdkSha256);
    const sdkCopy=path.join(run,'changed-sdk');
    fs.cpSync(sdk,sdkCopy,{recursive:true});
    fs.appendFileSync(path.join(sdkCopy,'user/platform/include/sdk.h'),'\n// changed\n');
    assert.throws(()=>build('hello',{dir,sdk:sdkCopy,out:path.join(run,'bad-sdk')}),/SDK digest mismatch/);
    pass('discovery');
    assert.deepEqual(report.cases.map(c=>c.id),ids);
    report.result='PASS';
} catch (error) {
    report.error=error.stack;
    process.exitCode=1;
} finally {
    report.checks=report.cases.length;
    fs.writeFileSync(file,JSON.stringify(report,null,2)+'\n');
    console.log('Report: '+file);
}
