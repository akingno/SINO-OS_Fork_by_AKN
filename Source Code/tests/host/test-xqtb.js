'use strict';
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const {build,discover} = require('../../tools/build-xqtb');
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
