const fs = require('node:fs'), path = require('node:path');
const {execFileSync} = require('node:child_process');
const {tool} = require('../../tools/host-tools');
// Compile one model once and keep individual case IDs for failure summaries.
module.exports=function runModel(name,group) {
    const args=process.argv.slice(2);
    const cases=group.map(item=>({id:name+'.'+item,result:'FAIL'}));
    if(args.includes('--list')) {
        console.log(cases.map(c=>c.id).join('\n')+'\n'+cases.length+' cases');
        return;
    }
    const root=path.resolve(__dirname,'../../../Build Output/dev/runs');
    fs.mkdirSync(root,{recursive:true});
    const dir=fs.mkdtempSync(path.join(root,name+'-'));
    const exe=path.join(dir,name+'.exe');
    const report={result:'FAIL',cases};
    const options={windowsHide:true,timeout:30000};
    try {
        execFileSync(tool('g++'),['-std=c++17','-O2','-Wall','-Wextra','-Werror',
            path.join(__dirname,'../host/test-'+name+'.cpp'),'-o',exe],options);
        for(const item of cases) {
            execFileSync(exe,[item.id.slice(name.length+1)],options);
            item.result='PASS';
        }
        report.result='PASS';
    } catch(error) {
        report.error=error.message;
        fs.writeFileSync(path.join(dir,'failure.log'),error.stderr || error.stack);
        process.exitCode=1;
    } finally {
        fs.writeFileSync(path.join(dir,name+'-report.json'),JSON.stringify(report,null,2));
        console.log('Report: '+path.join(dir,name+'-report.json'));
    }
};
