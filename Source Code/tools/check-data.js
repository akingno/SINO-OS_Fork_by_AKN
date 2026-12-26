const path=require('node:path'),{execFileSync}=require('node:child_process');
module.exports=function(image,report,system,distro=process.env.SINO_WSL_DISTRO||'Debian'){
 execFileSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',path.join(__dirname,'../release/check-data.ps1'),'-Image',path.resolve(image),'-SystemImage',path.resolve(system),'-ReportDirectory',path.resolve(report),'-Distro',distro],{windowsHide:true,stdio:'inherit',timeout:1800000});
};
if(require.main===module){if(process.argv.length!==5)throw Error('Usage: node check-data.js <exact stopped image> <report directory> <boot boot image or system.ext2>');module.exports(process.argv[2],process.argv[3],process.argv[4]);}
