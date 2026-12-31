'use strict';
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const boot = require('./boot-image');
const hash = require('./hash-file');
const output = require('./output');

function file(dir, name) {
    let current = dir;
    for (const part of name.split('/')) {
        assert(/^[a-z0-9_][a-z0-9_.-]*$/i.test(part) && !part.endsWith('.'), 'Invalid archive path');
        current = path.join(current, part);
        assert(!fs.lstatSync(current).isSymbolicLink(), 'Archive links are not supported');
    }
    assert(fs.statSync(current).isFile(), 'Expected file: '+name);
    return current;
}
const read = (dir,name) => JSON.parse(fs.readFileSync(file(dir,name),'utf8'));

// Only the deployment inputs, matching symbols and explicitly selected reports.
// Never traverse a VM's private disks or follow build.bootDisk outside the run.
function inventory(dir, id, reports) {
    assert(fs.lstatSync(dir).isDirectory(), 'Expected build directory');
    const build = read(dir,'build.json');
    const manifest = read(dir,'boot-manifest.json');
    const prepared = read(dir,'prepare.json');
    assert(build.buildId===id && prepared.buildId===id && prepared.source.sha256===build.sourceSha256,
        'Source or build ID mismatch');
    assert(build.serialLog && manifest.serialLog && Object.keys(build.userSymbolsSha256||{}).length,
        'A -SerialLog build with recorded symbols is required');
    const image = boot.filename(build.storagePolicy);
    const bytes = fs.readFileSync(file(dir,image));
    boot.verify(bytes,manifest,build.storagePolicy);
    assert.equal(build.imageBytes,bytes.length);
    assert.equal(build.kernelBytes,manifest.kernelBytes);
    const offset = 512 + require('./boot-layout').BOOT_LOADER_BYTES;
    assert(bytes.subarray(offset,offset+build.kernelBytes).equals(fs.readFileSync(file(dir,'kernel-normal.bin'))),
        'Kernel and image mismatch');
    assert.equal(manifest.sha256,build.bootImageSha256);
    const expected = {[image]:build.bootImageSha256,'kernel-normal.exe':build.kernelSymbolsSha256,
        'kernel-normal.bin':build.kernelSha256};
    for (const [name,sum] of Object.entries(build.userSymbolsSha256)) {
        assert(/^[\w-]+\.debug$/.test(name),'Invalid symbol name');
        expected['user-symbols/'+name] = sum;
    }
    for (const [name,sum] of Object.entries(build.sdkFiles||{})) expected['sdk/'+name]=sum;
    const files = {};
    for (const [name,sum] of Object.entries(expected)) {
        files[name] = hash(file(dir,name));
        assert.equal(files[name],sum,'Missing or mismatched build artifact: '+name);
    }
    for (const name of reports) {
        assert(name.endsWith('-report.json') && read(dir,name).buildId===id,'Unrelated report: '+name);
    }
    for (const name of ['build.json','boot-manifest.json','prepare.json',...reports]) {
        files[name] = hash(file(dir,name));
    }
    return {version:1,buildId:id,reports,files};
}

function target(id,paths) {
    assert(/^[a-z0-9][a-z0-9_.-]{0,63}$/i.test(id) && !id.endsWith('.'),'Invalid build ID');
    return path.join(paths.archive,id);
}
function verify(id,paths=output) {
    const dir = target(id,paths);
    const record = read(dir,'archive.json');
    assert.deepEqual(inventory(dir,id,record.reports),record,'Archive checksum mismatch');
    return dir;
}
function save(source,reports=[],paths=output) {
    const id = path.basename(source);
    const dest = target(id,paths);
    const record = inventory(source,id,reports);
    paths.init();
    if (fs.existsSync(dest)) {
        verify(id,paths);
        const saved = read(dest,'archive.json');
        for (const [name,sum] of Object.entries(record.files)) {
            assert.equal(saved.files[name],sum,'Archive conflict: '+name);
        }
        return dest;
    }
    const staging = paths.scratch('archive');
    for (const name of Object.keys(record.files)) {
        const copy = path.join(staging,name);
        fs.mkdirSync(path.dirname(copy),{recursive:true});
        fs.copyFileSync(file(source,name),copy,fs.constants.COPYFILE_EXCL);
    }
    assert.deepEqual(inventory(staging,id,reports),record,'Build changed during archival');
    fs.writeFileSync(path.join(staging,'archive.json'),JSON.stringify(record,null,2)+'\n',{flag:'wx'});
    fs.renameSync(staging,dest);
    return verify(id,paths);
}
module.exports = {save,verify};
if (require.main===module) {
    const [action,value,...reports] = process.argv.slice(2);
    try {
        if (action==='save' && value) console.log(save(path.resolve(value),reports.map(n=>n.replaceAll('\\','/'))));
        else if (action==='verify' && value && !reports.length) console.log(verify(value));
        else throw Error('Use save <build directory> [relative reports...] or verify <build-id>');
    } catch (error) {
        console.error('Archive NOT verified. Keep original run. '+error.message);
        process.exitCode=1;
    }
}
