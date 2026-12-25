const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {execFileSync}=require('node:child_process');
const {tool}=require('../../../tools/host-tools'),{sources}=require('../../../tools/dev-run');
const names=['line-edit','line-model','terminal-model'];
if(process.argv[2]==='--list'){for(const n of names)console.log('ext2.editor.'+n);console.log('3 cases');process.exit(0);}
assert.equal(process.argv.length,2);
const root=path.resolve(__dirname,'../../../..'),folder=fs.mkdtempSync(path.join(root,'Build Output/dev/runs/ext2-editor-'));
const report={result:'FAIL',sourceSha256:sources().sha256,cases:[]};
try {
  for(const name of names){
    const exe=path.join(folder,name+'.exe'),options={encoding:'utf8',windowsHide:true,timeout:30000};
    fs.writeFileSync(path.join(folder,name+'-build.log'),execFileSync(tool('g++'),['-std=c++17','-DSINO_EXT2_CANDIDATE=1','-O2',path.join(__dirname,'../../host/test-'+name+'.cpp'),'-o',exe],options));
    fs.writeFileSync(path.join(folder,name+'.log'),execFileSync(exe,[],options));
    report.cases.push({id:'ext2.editor.'+name,result:'PASS'});
  }
  assert.equal(sources().sha256,report.sourceSha256);report.result='PASS';
}catch(e){report.error=e.stack;fs.writeFileSync(path.join(folder,'failure.log'),String(e.stderr||e.stack));process.exitCode=1;}
const file=path.join(folder,'report.json');fs.writeFileSync(file,JSON.stringify(report,null,2));console.log(report.result+' candidate editor '+report.cases.length+'/3\nReport: '+file);
