const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {execute}=require('../../support/specialty'),{generate}=require('../../../tools/ext2-image');
const readonly=process.argv[2]==='readonly';if(readonly)process.argv.splice(2,1);
const names=readonly?['readonly','readonly-empty']:['missing','non-ext2','bad','unsupported','unclean','ambiguous','create-user','slot3'];
if(process.argv[2]==='--list'){for(const n of names)console.log('ext2.startup.'+n);console.log(names.length+' cases');process.exit(0);}
const directory=path.resolve(process.argv[2]),build=JSON.parse(fs.readFileSync(path.join(directory,'build.json'))),report={result:'FAIL',buildId:build.buildId,cases:[]};
(async()=>{try{for(const name of names){const success=['create-user','slot3','readonly'].includes(name),label='ext2-matrix-'+name;
 await execute({name:label,noCandidateData:true,cases:[{id:'ext2.startup.'+name,name}],volumes(folder){
  if(name==='missing')return [];
  const file=path.join(folder,'input.img');generate({output:file,capacityBytes:16*1024*1024,entries:[...(name==='readonly'?[{path:'/user',directory:true}]:[]),{path:'/lost+found',directory:true,reserveBytes:12288,mode:0o700}]});
  let data=fs.readFileSync(file);
  if(name==='non-ext2')data.fill(0,1024,2048);
  if(name==='bad')data.writeUInt32LE(0xffffffff,1028);
  if(name==='unsupported')data.writeUInt32LE(data.readUInt32LE(1120)|0x40,1120);
  if(name==='unclean')data.writeUInt16LE(2,1082);
  if(name==='slot3'){
    // A system clone relabelled SINO must not compete with the real data disk.
    const clone=fs.readFileSync(path.join(directory,'system.ext2'));
    clone.fill(0,1144,1160);clone.write('SINO',1144);
    fs.writeFileSync(path.join(folder,'clone.img'),clone);
  }
  if(name==='slot3'){const disk=Buffer.alloc(data.length+2048*512);data.copy(disk,2048*512);disk[510]=0x55;disk[511]=0xaa;disk[450]=0x83;disk.writeUInt32LE(2048,454);disk.writeUInt32LE(data.length/512,458);data=disk;}
  fs.writeFileSync(file,data);const volumes=[{file,ideIndex:name==='slot3'?3:1,readonly:false,verifyUnchanged:readonly||!success}];
  if(name==='slot3')volumes.push({file:path.join(folder,'clone.img'),ideIndex:1,readonly:false,verifyUnchanged:true});
  if(name==='ambiguous')volumes.push({file,ideIndex:3,readonly:false,verifyUnchanged:true});return volumes;
 },async run(api){await api.check(name,async item=>{assert.equal(api.build.ext2System,true);assert.equal(api.build.ext2Readonly,readonly);const status=(await api.value('ext2_boot_status'))|0;item.dataStatus=status;assert.equal(status===0,success);assert.match(api.guestLog(),/EXT2 system root ready/);await api.native('brokerqa',success&&!readonly?'ext2-mounted':'ext2-fallback','EXT2 MATRIX PASS');});}},directory);
 const r=JSON.parse(fs.readFileSync(path.join(directory,label+'-report.json')));report.cases.push({...r.cases[0],vmReport:r.vmReport});
 }report.result='PASS';}catch(e){report.error=e.stack;process.exitCode=1;}finally{const file=path.join(directory,readonly?'ext2-matrix-readonly-report.json':'ext2-matrix-report.json');fs.writeFileSync(file,JSON.stringify(report,null,2));console.log(report.result+' startup matrix\nReport: '+file);}})();
