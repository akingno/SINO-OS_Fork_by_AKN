const fs=require('node:fs'),path=require('node:path'),{execFileSync}=require('node:child_process');
function llvm(name) {
    const bin = process.env.PAVONIS_LLVM || path.join(require('node:os').homedir(),
        'lib','llvm-mingw-20261215-ucrt-x86_64','bin');
    const file = path.resolve(bin,name+'.exe');
    if (!fs.existsSync(file)) throw Error('Missing '+file+' (set PAVONIS_LLVM to LLVM-MinGW bin)');
    return file;
}
function hostCompile(args) {
    const out = args.indexOf('-o');
    if (out < 0 || !args[out+1]) throw Error('Missing host model output');
    const driver = llvm('clang++');
    const flags = ['-std=c++17','-Wall','-Wextra','-Werror'];
    if (!args.includes('-c')) flags.push('-static','-fuse-ld=lld');
    fs.rmSync(args[out+1],{force:true});
    return [driver,flags.concat(args)];
}
module.exports={llvm,hostCompile};
if (require.main===module) {
    for (const name of ['ld.lld','llvm-nm','llvm-objdump','llvm-cxxfilt','llvm-addr2line']) {
        const exe=llvm(name);
        const version=execFileSync(exe,['--version'],{encoding:'utf8',windowsHide:true});
        console.log(exe+' '+version.trim().split(/\r?\n/).slice(0,3).join(' '));
    }
}
