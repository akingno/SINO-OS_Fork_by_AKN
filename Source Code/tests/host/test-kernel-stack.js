const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const {setTimeout: sleep} = require('node:timers/promises');
const {run} = require('../../tools/shell-test');

const caseId = 'task.stack.double-fault-halts-with-diagnostic';

async function main(args) {
    if (args.length === 1 && args[0] === '--list') {
        console.log(`${caseId}\n1 case`);
        return;
    }
    assert.equal(args.length, 1, 'Usage: node tests/host/test-kernel-stack.js <ShellBridge build directory>|--list');
    const source = path.resolve(args[0]);
    const build = JSON.parse(fs.readFileSync(path.join(source, 'build.json'), 'utf8'));
    const directory = fs.mkdtempSync(path.join(source, 'kernel-stack-'));
    build.bootDisk = path.join(directory, 'PAVONIS.img');
    fs.copyFileSync(path.join(source, 'PAVONIS.img'), build.bootDisk, fs.constants.COPYFILE_EXCL);
    fs.writeFileSync(path.join(directory, 'build.json'), JSON.stringify(build));
    fs.writeFileSync(path.join(directory, 'shell-job.json'), JSON.stringify({timeoutMs:5000}));
    return run(directory, {execute: async ({channel, guestLog, qmp, report}) => {
        const item = {id:caseId, result:'FAIL'};
        report.cases.push(item);
        const offset = guestLog().length;
        // The fault can halt the CPU before the shell flushes its reply.
        void channel.request(1, 'run -s /boot/probe.xqtb /kernel-stack-overflow', 5000).catch(() => {});

        const deadline = Date.now() + 5000;
        while (!guestLog().includes('TASK double fault halted\n')) {
            assert(Date.now() < deadline, 'double fault diagnostic timed out');
            assert.doesNotMatch(guestLog(), /KERNEL PANIC/);
            await sleep(25);
        }
        const log = guestLog().slice(offset);
        const pid = Number(log.match(/PROCESS start probe\.xqtb pid=(0x[\da-f]+)/i)?.[1]);
        assert(pid > 0, 'fault probe PID');
        const fields = /TASK double fault pid=(0x[\da-f]+) tid=(0x[\da-f]+) thread=(0x[\da-f]+) stack_slot=(0x[\da-f]+) esp=(0x[\da-f]+) eip=(0x[\da-f]+) cr2=(0x[\da-f]+)/i;
        const diagnostic = log.match(fields);
        assert(diagnostic, 'double fault identifies the affected thread and stack');
        assert.equal(Number(diagnostic[1]), pid);
        assert.equal(Number(diagnostic[3]), 0, 'main thread overflow');
        assert(Number(diagnostic[4]) > 0, 'live stack slot');
        assert(log.includes('[PANIC] cpu exception vector=0x00000008\n'));
        assert(log.includes('KERNEL exception: double fault vector=0x00000008 eip='+diagnostic[6]));
        assert(log.includes(' trace: '+diagnostic[6]), 'trace starts at the saved kernel PC');
        const armed = log.indexOf('TASK kernel stack overflow probe armed');
        assert(armed >= 0 && armed < diagnostic.index, 'diagnostic follows the deliberate overflow');
        assert.match(await qmp.hmp('info registers'), /\bHLT=1\b/, 'CPU halted on the double fault stack');
        assert.equal(guestLog().match(/PAVONIS BUILD ID:/g).length, 1, 'no guest reset');
        item.result = 'PASS';
    }});
}

main(process.argv.slice(2)).then(result => { process.exitCode = result; }).catch(error => {
    console.error(error.stack);
    process.exitCode = 1;
});
