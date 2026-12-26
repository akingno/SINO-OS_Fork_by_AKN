/* Shared entry of the independent specialties: one private VM on an existing ShellBridge build. */
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const {execFileSync} = require('node:child_process');
const {sources} = require('../../tools/dev-run');
const {tool} = require('../../tools/host-tools');
const {runVM} = require('./regression-vm');
const hash = require('../../tools/hash-file');
const readJSON = file => JSON.parse(fs.readFileSync(file, 'utf8').replace(/^\uFEFF/, ''));

function checkIdentity(build, when) {
    assert.equal(sources().sha256, build.sourceSha256, 'source identity ' + when);
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image identity ' + when);
}
async function execute({name, cases, run, volumes, noCandidateData, memoryMiB}, directory) {
    const build = readJSON(path.join(directory, 'build.json'));
    const folder = name + '-' + crypto.randomBytes(4).toString('hex');
    const file = path.join(directory, name + '-report.json');
    const report = {result:'FAIL', checks:0, buildId:build.buildId, cases:[],
        vmReport:path.join(directory, folder, 'shell-report.json')};
    const save = () => fs.writeFileSync(file, JSON.stringify(report, null, 2) + '\n');
    save(); // An earlier PASS must not outlive a run that fails or is interrupted.
    try {
        checkIdentity(build, 'before ' + name);
        const symbols = path.join(directory, 'kernel-normal.exe');
        const binary = path.join(directory, folder + '-kernel.bin');
        execFileSync(tool('objcopy'), ['-O', 'binary', symbols, binary], {windowsHide:true});
        assert.equal(hash(binary), build.kernelSha256, 'symbols match the built kernel');
        fs.rmSync(binary);
        build.symbolsSha256 = hash(symbols);
        await runVM({directory, build, name:folder,
            definition:{run, cases, checks:cases.length, volumes, noCandidateData, memoryMiB}, seeds:new Map()});
        checkIdentity(build, 'after ' + name);
        report.result = 'PASS';
    } catch (error) {
        report.error = error.message;
        throw error;
    } finally {
        if (fs.existsSync(report.vmReport)) {
            const vm = readJSON(report.vmReport);
            report.cases = vm.cases;
            if (vm.error) { report.error = vm.error; } // The first failure, not the cases missing after it.
        }
        report.checks = report.cases.length;
        save();
        console.log(report.result + ' ' + name + ': ' + report.checks + ' cases\nReport: ' + file);
    }
}
async function runSpecialty(specialty) {
    const args = process.argv.slice(2), {cases} = specialty;
    if (args.length !== 1) {
        console.error('Usage: node ' + path.basename(process.argv[1]) + ' <ShellBridge build directory>|--list');
        process.exitCode = 1;
        return;
    }
    if (args[0] === '--list') {
        for (const item of cases) { console.log(item.id + '  ' + item.name); }
        console.log(cases.length + ' cases');
        return;
    }
    try { await execute(specialty, path.resolve(args[0])); }
    catch (error) { console.error(error.stack); process.exitCode = 1; }
}
module.exports = {runSpecialty, execute};
