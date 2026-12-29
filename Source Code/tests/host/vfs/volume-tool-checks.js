const fs = require('node:fs'), path = require('node:path'), assert = require('node:assert/strict');
const crypto = require('node:crypto');
const volumes = require('../../../tools/vm-volumes');
module.exports = directory => {
    const image = (name, bytes) => {
        const file = path.join(directory, name), fd = fs.openSync(file, 'wx');
        try { fs.ftruncateSync(fd, bytes); } finally { fs.closeSync(fd); } return file;
    };
    const bootDisk = image('PAVONIS.img', 2048), legacy = image('legacy.img', 16 * 1024 * 1024);
    const one = image('fixture,one.img', 33 * 1024 * 1024), two = image('protected.img', 9 * 1024 * 1024);
    const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
    const before = [one, two].map(hash);
    const fixture = {file:one, ideIndex:1, readonly:true};
    assert.equal(volumes.plan(bootDisk, one)[0].bytes,33*1024*1024);
    assert.throws(()=>volumes.plan(bootDisk,image('misaligned.img',513)),/bounds/);
    assert.throws(() => volumes.plan(bootDisk, legacy, {fixtures:[fixture]}), /isolated/);
    for (const ideIndex of [0, 2, 4]) {
        assert.throws(() => volumes.plan(bootDisk, legacy, {profile:'isolated', fixtures:[{...fixture, ideIndex}]}));
    }
    assert.throws(() => volumes.plan(bootDisk, legacy, {profile:'isolated', fixtures:[fixture, fixture]}), /Duplicate/);
    assert.throws(() => volumes.plan(bootDisk, legacy, {profile:'isolated', fixtures:[{...fixture, readonly:undefined}]}));
    const plan = volumes.plan(bootDisk, legacy, {profile:'isolated', fixtures:[fixture, {file:two, ideIndex:3, readonly:false}]});
    assert.deepEqual(plan.map(item => item.ideIndex), [0, 1, 2, 3]);
    const args = volumes.args(plan, directory); assert(args.some(arg => arg.includes('fixture,,one.img')));
    assert(args.some(arg => arg.includes('index=1,id=pavonis-volume-1') && arg.endsWith('readonly=on')));
    assert.equal(plan[2].readonly,false);
    assert(args.includes('ide-hd,drive=pavonis-volume-2,bus=ide.1,unit=0,bootindex=1'));
    const blocks = plan.map(item => ({device:item.id, inserted:{file:item.file, ro:item.readonly}}));
    assert(volumes.verify(blocks, plan, directory).every(item => item.verified));
    assert.throws(() => volumes.verify(blocks.slice(1), plan, directory));
    const wrong = JSON.parse(JSON.stringify(blocks)); wrong[1].inserted.ro = false;
    assert.throws(() => volumes.verify(wrong, plan, directory), /readonly/);
    wrong[1].inserted.ro = true; wrong[1].device = 'pavonis-volume-3';
    assert.throws(() => volumes.verify(wrong, plan, directory), /mapping identity/);
    for (const faultSectors of [[], [-1], [1,1], [one.length+33*1024*1024], ['1']]) {
        assert.throws(() => volumes.plan(bootDisk,legacy,{profile:'isolated',fixtures:[{...fixture,faultSectors}]}), /fault sectors/);
    }
    const injected=volumes.plan(bootDisk,legacy,{profile:'isolated',fixtures:[{...fixture,faultSectors:[2,7]}]});
    const entry=injected.find(v=>v.ideIndex===1),wrapped='blkdebug:blkdebug-1.ini:fixture,one.img';
    const observed=injected.map(v=>({device:v.id,inserted:{file:v===entry?wrapped:v.file,ro:v.readonly,image:{'virtual-size':v.bytes}}}));
    assert(volumes.args(injected,directory).some(a=>a.includes('blkdebug:blkdebug-1.ini:fixture,,one.img')));
    assert(volumes.verify(observed,injected,directory).every(v=>v.verified));
    observed[1].inserted.file='blkdebug:wrong.ini:fixture,one.img';assert.throws(()=>volumes.verify(observed,injected,directory),/identity/);
    assert.deepEqual([one, two].map(hash), before, 'Planning/verification must not alter fixture images');
};
