const fs = require('node:fs'), path = require('node:path');
const {execFileSync} = require('node:child_process');
const {tool} = require('../../tools/host-tools');
const cases = ['units','utf8','exact','tab','control','wrap','column','page','jump','search','random','merge','saved','clip','last','crlf','full','oom'].map(name=>({id:'editor.'+name,result:'FAIL'}));
if(process.argv[2]==='--list') {
    console.log(cases.map(c=>c.id).join('\n')+ '\n'+cases.length+' cases');
} else {
    if(process.argv.length!==2) throw Error('Only --list is accepted');
    const root=path.resolve(__dirname,'../../../Build Output/dev/runs');
    fs.mkdirSync(root,{recursive:true});
    const dir=fs.mkdtempSync(path.join(root,'editor-'));
    const exe=path.join(dir,'editor.exe');
    const report={result:'FAIL',cases};
    const options={windowsHide:true,timeout:30000};
    try {
        execFileSync(tool('g++'),['-std=c++17','-O2','-Wall','-Wextra','-Werror',
            path.join(__dirname,'test-editor.cpp'),'-o',exe],options);
        for(const item of cases) {
            execFileSync(exe,[item.id.slice(7)],options);
            item.result='PASS';
        }
        report.result='PASS';
    } catch(error) {
        report.error=error.message;
        fs.writeFileSync(path.join(dir,'failure.log'),error.stderr || error.stack);
        process.exitCode=1;
    } finally {
        fs.writeFileSync(path.join(dir,'editor-report.json'),JSON.stringify(report,null,2));
        console.log('Report: '+path.join(dir,'editor-report.json'));
    }
}
