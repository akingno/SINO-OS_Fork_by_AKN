const fs = require('node:fs'), path = require('node:path'), assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const {tool} = require('../../../../tools/host-tools');
const names = ['aliases', 'lifetime', 'failure', 'exhaustion', 'observation', 'guard-change']
    .map(name => 'vfs.reference.' + name);
if (process.argv.length === 3 && process.argv[2] === '--list') {
    console.log(names.join('\n') + '\n6 cases');
} else {
    assert.equal(process.argv.length, 2, 'Only --list is accepted');
    const root = path.resolve(__dirname, '../../../../..');
    const runs = path.join(root, 'Build Output/dev/runs');
    fs.mkdirSync(runs, {recursive:true});
    const directory = fs.mkdtempSync(path.join(runs, 'vfs-reference-'));
    const exe = path.join(directory, 'references.exe');
    const report = {result:'FAIL', cases:[]};
    try {
        // Link the production implementations, not a host-side behavioral copy.
        const sources = ['mount', 'node', 'path', 'observation'].map(name =>
            path.join(root, 'Source Code/src32/vfs', name + '.cpp'));
        const build = execFileSync(tool('g++'), ['-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
            '-Wno-missing-field-initializers', '-fno-exceptions', '-fno-rtti',
            path.join(__dirname, 'test-references.cpp'), ...sources, '-o', exe],
            {encoding:'utf8', windowsHide:true, timeout:30000});
        fs.writeFileSync(path.join(directory, 'build.log'), build);
        const output = execFileSync(exe, [], {encoding:'utf8', windowsHide:true, timeout:10000});
        fs.writeFileSync(path.join(directory, 'output.log'), output);
        const ids = output.trim().split(/\r?\n/).map(line => {
            assert(line.startsWith('PASS ')); return line.slice(5);
        });
        assert.deepEqual(ids, names);
        report.cases = ids.map(id => ({id, result:'PASS'})); report.result = 'PASS';
        console.log('PASS VFS reference: 6 cases');
    } catch (error) {
        report.error = error.stack;
        fs.writeFileSync(path.join(directory, 'failure.log'), String(error.stderr || error.stack));
        console.error('FAIL VFS reference; see failure.log'); process.exitCode = 1;
    } finally {
        fs.writeFileSync(path.join(directory, 'reference-report.json'), JSON.stringify(report, null, 2));
        console.log('Report: ' + directory);
    }
}
