const path=require('node:path'),{execFileSync}=require('node:child_process');
module.exports=function(image,report,distro=process.env.SINO_WSL_DISTRO||'Debian'){
 execFileSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',path.join(__dirname,'../release/check-data.ps1'),'-Image',path.resolve(image),'-ReportDirectory',path.resolve(report),'-Distro',distro],{windowsHide:true,stdio:'inherit',timeout:1800000});
};
if(require.main===module){if(process.argv.length!==4)throw Error('Usage: node check-data.js <exact stopped image> <report directory>');module.exports(process.argv[2],process.argv[3]);}
