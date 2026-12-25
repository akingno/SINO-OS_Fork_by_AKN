const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict'),crypto=require('node:crypto');
const {spawnSync}=require('node:child_process');
if(process.argv[2]==='--list'){console.log('ext2.candidate.linux  stopped VM disk structure and complete copied bytes\n1 case');process.exit(0);}
assert.equal(process.argv.length,3,'Pass the exact candidate VM build directory');
const directory=path.resolve(process.argv[2]),build=JSON.parse(fs.readFileSync(path.join(directory,'build.json')));
const report={result:'FAIL',buildId:build.buildId,cases:[]},file=path.join(directory,'ext2-candidate-linux-report.json');
try {
  assert.equal(require('../../../tools/dev-run').sources().sha256,build.sourceSha256);
  assert.equal(build.ext2System,true);
  let vm;
  const standalone=path.join(directory,'ext2-candidate-report.json');
  if(fs.existsSync(standalone)){vm=JSON.parse(fs.readFileSync(standalone));assert.equal(vm.result,'PASS');assert.equal(vm.buildId,build.buildId);}
  else {const regression=JSON.parse(fs.readFileSync(path.join(directory,'regression-report.json')));const suite=regression.suites.find(s=>s.name==='shell-commands');assert(suite);assert.equal(suite.result,'PASS');assert.equal(suite.checks,2);vm={vmReport:suite.report};}
  const stopped=JSON.parse(fs.readFileSync(vm.vmReport));assert.equal(stopped.vmStopped,true);assert.equal(stopped.result,'PASS');
  const folder=path.dirname(vm.vmReport),disk=path.join(folder,'volume-1.img');
  assert(fs.existsSync(disk));
  const manifest=JSON.parse(fs.readFileSync(path.join(directory,'boot-manifest.json')));
  fs.writeFileSync(path.join(folder,'expected-readme'),Buffer.from(manifest.files.find(f=>f.name==='README.TXT').payload,'base64'));
  const quote=s=>"'"+s.replaceAll("'","'\"'\"'")+"'";
  const script=`set -eu
export LC_ALL=C
work=$(mktemp -d /root/sino-candidate-XXXXXX)
cleanup() { if mountpoint -q "$work"; then umount "$work"; fi; rmdir "$work"; }
trap cleanup EXIT
mount -t drvfs ${quote(folder)} "$work"
e2fsck -fn "$work/volume-1.img" > "$work/candidate-fsck.txt" 2>&1
! grep -Fq '? no' "$work/candidate-fsck.txt"
for name in large.bin large-copy.bin bootcopy; do
 debugfs -R "dump /user/$name $work/dump-$name" "$work/volume-1.img" > "$work/dump-$name.log" 2>&1
done
cmp "$work/dump-large.bin" "$work/dump-large-copy.bin"
cmp "$work/expected-readme" "$work/dump-bootcopy"
`;
  fs.writeFileSync(path.join(folder,'candidate-linux.sh'),script);
  const r=spawnSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],{input:script,encoding:'utf8',windowsHide:true,timeout:120000,env:{...process.env,WSL_UTF8:'1'}});
  fs.writeFileSync(path.join(folder,'candidate-linux.log'),(r.stdout||'')+(r.stderr||''));assert.equal(r.status,0,'Linux verification; see candidate-fsck.txt/candidate-linux.log');
  const data=fs.readFileSync(path.join(folder,'dump-large-copy.bin'));assert.equal(data.length,21*1024*1024+137);
  for(let i=0;i<data.length;++i)assert.equal(data[i],(i*31+(i>>>16))&255,'copied byte '+i);
  report.copy={bytes:data.length,sha256:crypto.createHash('sha256').update(data).digest('hex')};report.vmReport=vm.vmReport;
  report.result='PASS';report.cases.push({id:'ext2.candidate.linux',result:'PASS'});
}catch(e){report.error=e.stack;report.cases=[{id:'ext2.candidate.linux',result:'FAIL',error:e.message}];process.exitCode=1;}
fs.writeFileSync(file,JSON.stringify(report,null,2));console.log(report.result+' candidate Linux\nReport: '+file);
