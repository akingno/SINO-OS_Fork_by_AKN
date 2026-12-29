/* Focused probes; full suites belong to their functional owners. */
const assert = require('node:assert/strict');
const {checkedProbe, pipeModes, quietShell} = require('../../support/wait-probes');
async function pipes(api) {
    await pipeModes(api, ['read-wake', 'write-wake', 'read-eof', 'write-closed', 'read-timeout',
        'contended-read', 'local-close', 'unmap', 'wire']);
}
async function completion(api) {
    for (const mode of ['exit', 'timeout', 'multi-cancel', 'local-close', 'unmap', 'wire'])
        await checkedProbe(api, mode, 'comptest', 'w:' + mode, /COMPLETION BLOCK PASS/);
}
async function terminal(api) {
    for (const mode of ['raw', 'canonical', 'eof', 'hangup', 'controller', 'timeout', 'foreground',
        'snapshot', 'unmap', 'local-close', 'wire'])
        await checkedProbe(api, mode, 'termtest', 'b:' + mode, /TERMINAL BLOCK PASS/);
}
async function shell(api) {
    await checkedProbe(api, 'headless Shell result wait', 'brokerqa', 'shell-wait', /SHELL SLEEP PASS/, {
        async observe(context, log) {
            await quietShell(context, log);
            await context.until(() => log().includes('SHELL PASS'), 'Shell regains foreground');
            const echoLog = log().split('SHELL PASS', 1)[0];
            const updates = [...echoLog.matchAll(/PROCESS foreground (pvsh|gcmd)\.xqtb pid=(0x[0-9A-F]{8}) reclaim=(0x[0-9A-F]{8})\n/g)];
            assert.deepEqual(updates.map(([, name, , score]) => [name, Number(score)]),
                [['pvsh', 200], ['gcmd', 0], ['pvsh', 0]]);
            assert.equal(new Set(updates.filter(([, name]) => name === 'pvsh').map(([, , pid]) => pid)).size, 1);
            const shellPid = updates[0][2];
            const command = echoLog.match(/PROCESS start gcmd\.xqtb pid=(0x[0-9A-F]{8}) reclaim=0x00000190\n/);
            assert(command, 'command starts parked at background priority');
            assert.match(echoLog, /PROCESS start pvsh\.xqtb pid=0x[0-9A-F]{8} reclaim=0x00000000\n/);
            const commandPid = command[1];
            assert.deepEqual([...echoLog.matchAll(/PROCESS group pid=(0x[0-9A-F]{8}) id=(0x[0-9A-F]{8})\n/g)]
                .filter(([, pid]) => pid === commandPid).map(([, pid, group]) => [pid, group]), [[commandPid, commandPid]],
                'each command starts its own group, separate from the Shell');
            await quietShell(context, log, {
                waiting: 'SHELL SLEEP WAIT', resumed: 'SHELL SLEEP WAKE', reportKey: 'sleepWait'
            });
        }
    });
    await checkedProbe(api, 'headless Shell broker failure', 'brokerqa', 'shell-error', /SHELL PASS/);
    await checkedProbe(api, 'SDK terminal read wait', 'termtest', 'b:sdk-read', /TERMINAL BLOCK PASS/);
    await checkedProbe(api, 'Shell broker wait interrupted by hangup', 'brokerqa', 'shell-hangup', /SHELL WAIT HANGUP PASS/);
}
module.exports = {pipes, completion, terminal, shell};
