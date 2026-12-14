const fs = require('node:fs'), path = require('node:path'), assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const {tool} = require('../../../../tools/host-tools');
const args = process.argv.slice(2);
assert(args.length === 2 || args.length === 3, 'Use --group block|selection [--list]');
assert.equal(args[0], '--group');
const group = args[1]; assert(['block', 'selection'].includes(group));
if (args.length === 3) { assert.equal(args[2], '--list'); }
const names = (group === 'block' ? ['geometry', 'capability', 'errors'] : ['explicit', 'overlap', 'no-format', 'identity']).map(name => `vfs.${group}.` + name);
if (args.length === 3) {
    console.log(names.join('\n') + `\n${names.length} cases`);
} else {
    const root = path.resolve(__dirname, '../../../../..');
    const runs = path.join(root, 'Build Output/dev/runs'); fs.mkdirSync(runs, {recursive:true});
    const directory = fs.mkdtempSync(path.join(runs, `vfs-${group}-`)), exe = path.join(directory, 'vfs.exe');
    const report = {result:'FAIL', group, cases:[]};
    try {
        const build = execFileSync(tool('g++'), ['-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
            '-Wno-missing-field-initializers', '-fno-exceptions', '-fno-rtti',
            path.join(__dirname, `test-${group}.cpp`), path.join(root, 'Source Code/src32/fs/block_device.cpp'),
            ...(group === 'selection' ? [path.join(root, 'Source Code/src32/vfs/volume.cpp')] : []), '-o', exe],
            {encoding:'utf8', windowsHide:true, timeout:30000});
        fs.writeFileSync(path.join(directory, 'build.log'), build);
        const output = execFileSync(exe, [], {encoding:'utf8', windowsHide:true, timeout:10000});
        fs.writeFileSync(path.join(directory, 'output.log'), output);
        const ids = output.trim().split(/\r?\n/).map(line => { assert(line.startsWith('PASS ')); return line.slice(5); });
        assert.deepEqual(ids, names);
        if (group === 'selection') { require('./test-selection-tools')(directory); }
        report.cases = ids.map(id => ({id, result:'PASS'})); report.result = 'PASS';
        console.log(`PASS VFS ${group}: ${names.length} cases`);
    } catch (error) {
        report.error = error.stack; fs.writeFileSync(path.join(directory, 'failure.log'), String(error.stderr || error.stack));
        console.error(`FAIL VFS ${group}; see failure.log`); process.exitCode = 1;
    } finally {
        fs.writeFileSync(path.join(directory, `${group}-report.json`), JSON.stringify(report, null, 2)); console.log('Report: ' + directory);
    }
}
