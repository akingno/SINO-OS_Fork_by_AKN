'use strict';
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict'),crypto=require('node:crypto');
const hash=bytes=>crypto.createHash('sha256').update(bytes).digest('hex');
// Explicit run directory only. Never fall back to mutable build32 outputs.
function read(directory,sourceSha256) {
  const build=JSON.parse(fs.readFileSync(path.join(directory,'build.json'),'utf8'));
  assert.equal(build.sourceSha256,sourceSha256,'ext2 build source identity; rebuild required');
  const images={};
  for(const name of ['system.ext2','empty-data.ext2']) {
    const expected=build.ext2Images?.[name];assert(expected,'missing ext2 build artifact '+name);
    const bytes=fs.readFileSync(path.join(directory,name));
    assert.equal(bytes.length,expected.bytes,'ext2 artifact size '+name);
    assert.equal(hash(bytes),expected.sha256,'ext2 artifact hash '+name);images[name]=bytes;
  }
  return {build,images};
}
module.exports={read};
