const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),zlib=require('node:zlib');
const {runSpecialty}=require('../../support/specialty');
const scenarios={mount:0,slot3:0,bad:-22,rollback:-22,ambiguous:-10,unsupported:-15,uuid:0};
const scenario=process.argv.splice(2,1)[0];
assert(Object.hasOwn(scenarios,scenario),'Choose mount, slot3, bad, rollback, ambiguous, unsupported or uuid, then a build directory or --list');
const expected=scenarios[scenario];
runSpecialty({name:'ext2-'+scenario,cases:[{id:'ext2.vm.'+scenario,name:scenario}],
  volumes(folder) {
    const bytes=zlib.gunzipSync(fs.readFileSync(path.join(__dirname,scenario==='unsupported'?'../../fixtures/ext2/ext4.img.gz':'../../fixtures/ext2/ext2-4096.img.gz')));
    if(scenario==='bad')bytes.writeUInt32LE(0xffffffff,1028);
    // Keep selection valid; fail parsing the root inode after acquiring the volume claim.
    if(scenario==='rollback')bytes.writeUInt16LE(0,bytes.readUInt32LE(4096+8)*4096+256);
    if(scenario==='mount')bytes.writeUInt16LE(2,1024+58); // Error flag and not clean; readonly admission must warn.
    const file=path.join(folder,'source-ext2.img');
    // Same kernel, different slot, partition start and total device capacity.
    if(scenario==='slot3') {
      const disk=Buffer.alloc(bytes.length+4096*512);bytes.copy(disk,2048*512);
      disk[510]=0x55;disk[511]=0xaa;disk[450]=0x83;disk.writeUInt32LE(2048,454);disk.writeUInt32LE(bytes.length/512,458);fs.writeFileSync(file,disk);
    }else fs.writeFileSync(file,bytes);
    const volumes=[{file,ideIndex:scenario==='slot3'?3:1,readonly:false,verifyUnchanged:true}];
    if(scenario==='ambiguous')volumes.push({file,ideIndex:3,readonly:false,verifyUnchanged:true});
    if(scenario==='uuid') {
      const ext4=path.join(folder,'source-ext4.img');fs.writeFileSync(ext4,zlib.gunzipSync(fs.readFileSync(path.join(__dirname,'../../fixtures/ext2/ext4.img.gz'))));
      volumes.push({file:ext4,ideIndex:3,readonly:false,verifyUnchanged:true});
    }
    return volumes;
  },
  async run(api) {
    await api.check(scenario,async()=>{
      assert.equal(api.build.ext2Uuid,scenario==='uuid'?'12345678123456789abc123456789abc':null);
      assert.equal((await api.value('ext2_boot_status'))|0,expected);
      assert.equal(await api.value('ext2_temporary_buffers'),0);
      assert.equal(await api.value('ext2_inode_pins'),0);
      assert.equal(await api.value('vfs_volume_claims'),expected===0?2:1);
      assert.equal(await api.value('vfs_live_nodes'),0);
      assert.equal(await api.value('vfs_open_states'),0);
      assert.equal((await api.memory(api.symbols.vfs_mount_references,8)).readBigUInt64LE(),expected===0?2n:0n);
      assert.match(api.guestLog(),/EXT2 mount status=/);
      assert.match(api.guestLog(),/EXT2 skipped slot=0x00000000 reason=0xFFFFFFFB/);
      if(expected===0) {
        assert.match(api.guestLog(),/EXT2 readonly device=0x[0-9a-f]{16} start=0x[0-9a-f]{16} sectors=0x[0-9a-f]{16} block=0x00001000 uuid=12345678-1234-5678-9abc-123456789abc/i);
        assert.match(api.guestLog(),/VFS fixture skipped: root present or unavailable/);
      }
      if(expected!==0)assert.match(api.guestLog(),new RegExp('EXT2 failure phase='+(scenario==='rollback'?'parse':'select')+' status='));
      if(scenario==='ambiguous')for(const device of ['0000000000000002','0000000000000004'])assert.match(api.guestLog(),new RegExp('EXT2 probe device=0x'+device+' start=0x[0-9a-f]{16} status=0x00000000','i'));
      if(scenario==='uuid')assert.match(api.guestLog(),/EXT2 skipped slot=0x00000003 reason=0xFFFFFFF1/);
      if(scenario==='mount')assert.match(api.guestLog(),/EXT2 warning: unclean\/error volume, readonly/);
      assert.equal(await api.command('echo ext2-boot-alive'),'ext2-boot-alive\n');
    });
  }
});
