'use strict';
// Offline only. No serial connection, block device, or write-back operation.
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {createHash}=require('node:crypto');
const {plan,sha,p2,end}=require('./system-plan');

function regular(dir,name){
    const file=path.join(dir,name);
    assert(fs.lstatSync(file).isFile(),'expected regular file: '+name);
    return file;
}
async function prepare(buildDir,snapshot,expected,out){
    assert(expected && expected.length>=8,'supply the independently verified full disk serial');
    const read=(dir,name)=>fs.readFileSync(regular(dir,name));
    const build=JSON.parse(read(buildDir,'build.json'));
    const manifest=JSON.parse(read(buildDir,'boot-manifest.json'));
    const image=read(buildDir,'PAVONIS-hp.img');
    const info=JSON.parse(read(snapshot,'disk.json'));
    assert.equal(info.model,'P3-512');
    const prefix=read(snapshot,'prefix.bin');
    assert(prefix.length>=image.length && prefix.length<=p2 && sha(prefix)===info.prefixSha256,'boot region backup');
    const mbr=prefix.subarray(0,512);
    const hash=createHash('sha256'),sb=Buffer.alloc(1024);
    let bytes=0;
    for await(const chunk of fs.createReadStream(regular(snapshot,'p2.bin'))){
        if(bytes<2048 && bytes+chunk.length>1024){
            chunk.copy(sb,Math.max(0,bytes-1024),Math.max(0,1024-bytes),Math.min(chunk.length,2048-bytes));
        }
        bytes+=chunk.length;
        assert(bytes<=end-p2,'oversized backup');
        hash.update(chunk);
    }
    const ranges=plan({image,manifest,build,mbr,sb,bytes:info.bytes,logical:info.logical,
        identity:info.serial,expected,p2Hash:info.p2Sha256,
        backup:{bytes,sha256:hash.digest('hex'),mbr:info.mbrSha256}});
    // Withhold the offline deployment plan unless the exact build is recoverable.
    try {
        require('../archive-build').save(path.resolve(buildDir));
    } catch (error) {
        throw Error('Build NOT archived. Keep original run. '+error.message);
    }
    fs.mkdirSync(out);
    for(const r of ranges){
        const file=path.join(out,r.name+'.bin');
        fs.writeFileSync(file,image.subarray(r.start,r.end),{flag:'wx'});
        assert.equal(sha(fs.readFileSync(file)),r.sha256);
    }
    // Publish only after all segment files have been read back.
    const result={buildId:build.buildId,bootImageSha256:sha(image),prefixSha256:sha(prefix),
        mbrSha256:sha(mbr),preservedSha256:sha(mbr.subarray(440)),p2Sha256:info.p2Sha256,ranges};
    fs.writeFileSync(path.join(out,'plan.json'),JSON.stringify(result,null,2)+'\n',{flag:'wx'});
    return result;
}
module.exports={prepare};
if(require.main===module){
    assert.equal(process.argv.length,6,'prepare-update.js BUILD SNAPSHOT EXPECTED_SERIAL NEW_DIRECTORY');
    prepare(...process.argv.slice(2)).then(result=>console.log(result.buildId,'offline plan ready'))
        .catch(e=>{console.error(e.message);process.exitCode=1;});
}
