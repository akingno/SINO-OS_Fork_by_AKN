'use strict';
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const output = require('../../tools/output');
const archive = require('../../tools/archive-build');
const capture = require('../../tools/hardware/capture');
const boot = require('../../tools/boot-image');
const get = (dir,name) => JSON.parse(fs.readFileSync(path.join(dir,name),'utf8'));
const names = ['layout','ownership','temporary','archive','detached','conflict'];
if (process.argv[2]==='--list') {
    console.log(names.map(name=>'output.'+name).join('\n')+'\n'+names.length+' cases');
    return;
}
assert.equal(process.argv.length,3,'Pass a -BuildOnly -SerialLog run');
const source = path.resolve(process.argv[2]);
const run = output.run('output');
const paths = output.layout(path.join(run,'private tree'));
const report = {result:'FAIL',cases:[]};
function check(name,action) {
    assert.equal(name,names[report.cases.length]);
    const item = {id:'output.'+name,result:'FAIL'};
    report.cases.push(item);
    action();
    item.result='PASS';
}
try {
    const build = get(source,'build.json');
    assert.equal(build.sourceSha256,require('../../tools/dev-run').sources().sha256);
    report.buildId = build.buildId;
    const fixture = path.join(paths.runs,build.buildId);
    const guide = path.join(paths.root,'README.md');
    const data = path.join(paths.dev,'data-ext2.img');
    const state = path.join(paths.dev,'current-run.json');
    const saved = path.join(paths.root,'hardware','saved');
    check('layout',()=>{
        paths.init();
        for (const name of ['hardware','release','archive','temp','dev/runs']) {
            assert(fs.statSync(path.join(paths.root,name)).isDirectory());
        }
        assert(fs.readFileSync(guide,'utf8').includes('dev/data-ext2.img'));
        fs.writeFileSync(guide,'personal');
        for (const file of [data,saved,state]) fs.writeFileSync(file,'stale');
        paths.init();
        assert.equal(fs.readFileSync(guide,'utf8'),'personal');
    });
    check('ownership',()=>{
        paths.prepare(fixture,build.buildId);
        assert.throws(()=>paths.prepare(fixture,build.buildId),/EEXIST/);
        assert.throws(()=>paths.prepare(paths.dev,'../dev'),/Expected/);
        const reg = path.join(paths.runs,'regression-private');
        paths.prepare(reg,'regression-private');
        assert(fs.statSync(reg).isDirectory());
    });
    check('temporary',()=>{
        const one=paths.scratch('audit'),two=paths.scratch('audit');
        assert.notEqual(one,two);
        assert.throws(()=>paths.scratch('../dev'));
        fs.rmdirSync(one);
        fs.rmdirSync(two);
        fs.rmdirSync(path.join(paths.root,'temp'));
        assert(fs.statSync(paths.scratch('next')).isDirectory());
    });
    const id=build.buildId;
    const dest=path.join(paths.archive,id);
    const reports=['sample-report.json'];
    check('archive',()=>{
        for (const name of ['build.json','prepare.json','boot-manifest.json','kernel-normal.bin',
            'kernel-normal.exe',boot.filename(build.storagePolicy),'user-symbols',...(build.remote?['sdk']:[])]) {
            fs.cpSync(path.join(source,name),path.join(fixture,name),{recursive:true});
        }
        fs.writeFileSync(path.join(fixture,'data.img'),'private');
        fs.writeFileSync(path.join(fixture,reports[0]),JSON.stringify({buildId:id}));
        assert.equal(archive.save(fixture,reports,paths),dest);
        assert.equal(archive.save(fixture,[],paths),dest);
        assert(!fs.existsSync(path.join(dest,'data.img')));
        if(build.remote){
            assert.equal(get(path.join(dest,'sdk'),'sdk.json').sha256,build.sdkSha256);
            assert(fs.statSync(path.join(dest,'sdk/runtime.o')).size>0);
        }
        assert.equal(get(dest,reports[0]).buildId,id);
    });
    check('detached',()=>{
        fs.renameSync(fixture,path.join(run,'offline'));
        const dir=path.join(paths.root,'hardware','replay');
        capture.prepare(archive.verify(id,paths),dir);
        assert.deepEqual(get(dir,'manifest.json').missing,[]);
        for (const file of [data,saved,state]) assert.equal(fs.readFileSync(file,'utf8'),'stale');
    });
    check('conflict',()=>{
        fs.appendFileSync(path.join(dest,'kernel-normal.exe'),'damaged');
        assert.throws(()=>archive.verify(id,paths),/mismatched/);
        assert.throws(()=>archive.save(source,[],paths),/mismatched/);
        assert.throws(()=>archive.verify('../dev',paths),/Invalid/);
    });
    report.result='PASS';
} catch(error) {
    report.error=error.stack;
    process.exitCode=1;
} finally {
    const file=path.join(run,'output-report.json');
    fs.writeFileSync(file,JSON.stringify(report,null,2)+'\n');
    console.log('Report: '+file);
}
