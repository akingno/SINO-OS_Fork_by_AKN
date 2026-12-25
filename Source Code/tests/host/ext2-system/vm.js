const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path');
const {generate}=require('../../../tools/ext2-image');
const cases=['root','files','shell'].map(name=>({id:'ext2.candidate.'+name,name}));
const definition={name:'ext2-candidate',cases,
  volumes(folder){
    const file=path.join(folder,'candidate-input.img');
    const bytes=Buffer.alloc(21*1024*1024+137);for(let i=0;i<bytes.length;++i)bytes[i]=(i*31+(i>>>16))&255;
    const extras=[{path:'/user/space name',data:Buffer.from('COMPLETION space\n')}];
    for(let i=0;i<130;i++)extras.push({path:'/user/many/common-'+String(i).padStart(3,'0'),data:Buffer.from('common\n')});
    extras.push({path:'/user/many/comet',data:Buffer.from('last-prefix\n')});
    generate({output:file,capacityBytes:64*1024*1024,entries:[...extras,{path:'/user/large.bin',data:bytes},{path:'/lost+found',directory:true,mode:0o700,reserveBytes:12288}]});
    return [{file,ideIndex:1,readonly:false}];
  },
  async run(api){
    assert.equal(api.build.ext2System,true,'candidate build required');
    await api.check('root',async()=>{
      assert.equal(await api.value('ext2_boot_status'),0);
      assert.match(api.guestLog(),/EXT2 system root ready/);
      assert.doesNotMatch(api.guestLog(),/FAT12 RAM disk ready/);
      await api.native('brokerqa','ext2-wide','EXT2 CANDIDATE WIDE PASS');
    });
    await api.check('files',async()=>{
      const offset=api.guestLog().length,pid=await api.launch('fstest','suite');
      await api.until(()=>api.guestLog().slice(offset).includes('FILESYS SUITE PASS checks='),'v2 file probes',60000);await api.gone(pid);
    });
    await api.check('shell',async()=>{
      const pid=await api.launch('brokerqa','ext2-shell');
      await api.until(()=>api.guestLog().includes('EXT2 CANDIDATE SHELL PASS'),'real ext2 shell commands',180000);
      await api.gone(pid);
    });
  }
};
module.exports=definition;
if(require.main===module)require('../../support/specialty').runSpecialty(definition);
