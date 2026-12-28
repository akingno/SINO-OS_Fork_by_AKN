const assert = require('node:assert/strict');
const fs = require('node:fs'), path = require('node:path'), zlib = require('node:zlib');
const {runSpecialty} = require('../support/specialty');
const {RunSession} = require('../../tools/run-channel');
const fixture = require('./ext2-system/fixture');
const files = path.join(__dirname,'../fixtures/ext2');
const blocks = fs.readFileSync(path.join(files,'ext2-4096-blocks.txt'),'utf8').split(/\r?\n/)[1].trim().split(/\s+/).map(Number);
const cases = ['shared','gate','memory','append','rights','chain','run'].map(name=>({id:'streams.file.'+name,name}));
runSpecialty({
  name:'file-streams', cases,
  volumes(folder) {
    return [{file:fixture(folder),ideIndex:1,readonly:false,faultSectors:[blocks[4]*8+1]}];
  },
  async run(api) {
    const session = new RunSession(api.channel);
    await session.hello();
    const program='/boot/fstest.xqtb', baseline=await api.resources(), opens=await api.value('vfs_open_states');
    async function delayed(cancel) {
      const offset=api.guestLog().length;
      const log=()=>api.guestLog().slice(offset);
      const token=await session.start(program,[cancel?'c-stream-cancel':'c-stream-gate'],Buffer.alloc(0),2000);
      await api.until(()=>log().includes('STREAM read ready'),'file opened before delaying data');
      await api.command('disktest 5 100');
      await api.command('probe-continue');
      await api.until(()=>log().includes('ATA test delayed wait'),'real device wait');
      if (cancel) await session.cancel(token);
      else await api.until(()=>log().includes('STREAM revoked'),'destination revoked');
      assert.equal(await session.poll(token),null,'in-flight read has not returned');
      const r=await session.collect(token);
      await session.release(token);
      assert.equal(r.reason,cancel?3:1);
      if (!cancel) assert.equal(r.code,0,r.stderr.toString());
    }
    for (const {name} of cases) await api.check(name,async()=>{
      if (name==='run') {
        const bytes=Buffer.alloc(4*65536);
        for (let i=0;i<bytes.length;i++) bytes[i]=(i*37)^(i>>>8)^(i>>>17);
        const input=bytes.subarray(0,4096);
        const bad=RunSession.encodeStart(program,['c-stream-run'],input,500);
        bad.writeUInt32LE(4097,12);
        assert.equal((await session.rpc(2,bad)).status,-1);
        for (const reverse of [false,true]) {
          const args=reverse?['c-stream-run','reverse']:['c-stream-run'];
          const token=await session.start(program,args,input,3000);
          try {
            assert.equal(await session.poll(token),null,'bulk writer cannot finish before draining');
            const r=await session.collect(token,{hostTimeoutMs:35000});
            assert.equal(r.reason,1); assert.equal(r.code,0); assert(!r.incomplete);
            assert.equal(r.inputBytes,4096);
            assert((reverse?r.stderr:r.stdout).equals(bytes));
            assert((reverse?r.stdout:r.stderr).equals(Buffer.from('M')));
          } finally { await session.release(token); }
        }
      } else if (name==='gate') {
        await delayed(false);
        await delayed(true);
      } else {
        const offset=api.guestLog().length;
        const r=await session.run(program,['c-stream-'+name],Buffer.alloc(0),{timeoutTicks:2000});
        assert.equal(r.reason,1); assert.equal(r.code,0,r.stderr.toString());
        if (name==='memory') {
          const log=api.guestLog().slice(offset);
          assert(log.includes('MM PROBE injected stage=0x00000003') && log.includes('MEM request pid='));
        }
        if (name==='append') {
          const image=zlib.gunzipSync(fs.readFileSync(path.join(files,'ext2-4096.img.gz')));
          const prefix=Buffer.concat(blocks.slice(0,4).map(b=>image.subarray(b*4096,(b+1)*4096)));
          assert(r.stdout.equals(prefix),'confirmed prefix before ATA error');
        }
      }
      await api.until(async()=>await api.value('vfs_open_states')===opens,'all OpenFile references released');
      const end=await api.resources();
      assert.equal(end.objectReferences,baseline.objectReferences);
      assert.equal(end.liveObjects,baseline.liveObjects);
    });
  }
});
