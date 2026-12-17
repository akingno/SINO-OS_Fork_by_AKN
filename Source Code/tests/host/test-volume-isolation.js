const fs = require('node:fs'), path = require('node:path'), assert = require('node:assert/strict');
const crypto = require('node:crypto'), {execFileSync} = require('node:child_process');
const {tool} = require('../../tools/host-tools');
const {sources} = require('../../tools/dev-run');
const {bootPayload} = require('../support/iso-boot');
const {createGuest} = require('../support/guest-context');
const shell = require('../../tools/shell-test'), images = require('../support/vfs-fixture-images');
const {volume} = require('../../tools/test-volume');
const definitions = ['old-and-new', 'protected-volumes', 'bad-selection', 'fixture-lifetime'].map(name => ({id:`vfs.isolation.${name}`, name}));
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
const valueHash = bytes => crypto.createHash('sha256').update(bytes).digest('hex');
async function main(args) {
    if (args.length === 1 && args[0] === '--list') { console.log(definitions.map(item => item.id).join('\n') + '\n4 cases'); return; }
    assert(args.length === 2 && args[0] === '--build-dir', 'Use --list or --build-dir <current ShellBridge build>');
    const input = path.resolve(args[1]), build = JSON.parse(fs.readFileSync(path.join(input, 'build.json')));
    assert.equal(build.sourceSha256, sources().sha256, 'Current source/build identity');
    assert.equal(path.resolve(build.iso), path.join(input, 'SINO.iso'));
    assert.equal(hash(build.iso), build.isoSha256); assert.equal(valueHash(bootPayload(fs.readFileSync(build.iso))), build.bootImageSha256);
    const manifest = JSON.parse(fs.readFileSync(path.join(input, 'boot-manifest.json')));
    for (const name of ['PROBE.SNX', 'FSTEST.SNX']) { assert(manifest.files.some(file => file.name === name), 'ShellBridge probe missing: ' + name); }
    const directory = fs.mkdtempSync(path.join(path.dirname(input), 'vfs-isolation-'));
    const symbolFile = path.join(directory, 'kernel-normal.exe'); fs.copyFileSync(path.join(input, 'kernel-normal.exe'), symbolFile, fs.constants.COPYFILE_EXCL);
    build.symbolsSha256 = hash(symbolFile);
    const binary = path.join(directory, 'kernel-identity.bin');
    execFileSync(tool('objcopy'), ['-O', 'binary', symbolFile, binary], {windowsHide:true, timeout:10000});
    assert.equal(hash(binary), build.kernelSha256, 'Symbols must belong to the tested ISO kernel');
    const report = {result:'FAIL', build, cases:definitions.map(item => ({...item, result:'NOT-RUN'})), phases:[]};
    const protectedSets = [];
    const record = id => report.cases.find(item => item.id === `vfs.isolation.${id}`);
    async function vm(name, fixtures, seed, planned, execute) {
        const folder = path.join(directory, name); fs.mkdirSync(folder);
        const iso = path.join(folder, 'SINO.iso'); fs.copyFileSync(build.iso, iso, fs.constants.COPYFILE_EXCL);
        fs.writeFileSync(path.join(folder, 'build.json'), JSON.stringify({...build, iso}));
        fs.writeFileSync(path.join(folder, 'shell-job.json'), JSON.stringify({selfTest:true, timeoutMs:15000, casePlan:planned}));
        const before = fixtures.map(item => ({...item, sha256:hash(item.file)}));
        const code = await shell.run(folder, {seedDisk:seed, volumeProfile:'isolated', extraVolumes:fixtures, execute:async context => {
            const api = createGuest(context);
            assert(api.symbols.vfs_fixture_stats, 'Current kernel fixture observation symbol');
            api.fixture = async () => {
                const bytes = await api.memory(api.symbols.vfs_fixture_stats, 64);
                assert.equal(bytes.readUInt32LE(0), 64); assert.equal(bytes.readUInt32LE(4), 1);
                return {state:bytes.readUInt32LE(8), selection:bytes.readInt32LE(12), scenario:bytes.readUInt32LE(16),
                    device:bytes.readUInt32LE(20), pins:bytes.readUInt32LE(24), buffers:bytes.readUInt32LE(28), freed:bytes.readUInt32LE(32),
                    rounds:bytes.readUInt32LE(36), failedGets:bytes.readUInt32LE(40), readBytes:bytes.readUInt32LE(44),
                    dispatchStart:bytes.readUInt32LE(48), dispatchEnd:bytes.readUInt32LE(52), cleanupError:bytes.readInt32LE(56), finished:bytes.readUInt32LE(60)};
            };
            await execute(api);
        }});
        const phase = JSON.parse(fs.readFileSync(path.join(folder, 'shell-report.json')));
        report.phases.push({name, report:path.join(folder, 'shell-report.json'), volumeMap:phase.volumeMap});
        assert.equal(code, 0, name + ': shared VM failed'); assert(phase.vmStopped);
        assert.deepEqual(phase.cases.map(item => item.id), planned.map(item => item.id));
        const after = before.map(item => {
            const privateFile = path.join(folder, `volume-${item.ideIndex}.img`);
            assert.equal(hash(item.file), item.sha256, 'Original fixture changed');
            const actual = hash(privateFile); assert.equal(actual, item.sha256, 'Private sentinel/protection image changed');
            return {...item, privateFile, after:actual};
        });
        protectedSets.push({name, images:after});
        return {folder, disk:path.join(folder, 'shell-data.img'), phase};
    }
    try {
        const target = images.image(path.join(directory, 'target.img'), 24 * 1024 * 1024, 1);
        const guard = images.image(path.join(directory, 'protected.img'), 12 * 1024 * 1024, 2);
        // QEMU can write these private copies, so readonly VFS/legacy isolation
        // is proved by full hashes instead of being masked by host write denial.
        const fixtures = [{file:target, ideIndex:1, readonly:false}, {file:guard, ideIndex:3, readonly:false}];
        const write = await vm('write', fixtures, undefined, [definitions[3], definitions[0]], async api => {
            await api.check('fixture-lifetime', async () => {
                const before = await api.resources();
                const waiting = await api.fixture(); assert.equal(waiting.state, 1); assert.equal(waiting.buffers, 257);
                const faults = await api.value('process_faults'), exits = await api.value('process_exits');
                const user = await api.launch('probe', '/vfs-live');
                await api.until(() => api.guestLog().includes('VFS USER live start'), 'concurrent user started');
                await api.check('old-and-new', async () => {
                    assert((await api.fixture()).buffers > 0, 'New VFS still owns its live resources during old commit');
                    const writer = await api.launch('fstest', 'memory-save');
                    await api.until(() => api.guestLog().includes('MEMORY SAVE PASS'), 'legacy commit while new VFS is live');
                    await api.gone(writer);
                    assert((await api.fixture()).buffers > 0, 'Legacy commit completed before fixture teardown');
                });
                await api.until(() => api.guestLog().includes('VFS USER live pass'), 'concurrent user completed');
                await api.gone(user);
                assert.equal(await api.value('process_faults'), faults); assert.equal(await api.value('process_exits'), exits + 2);
                await api.until(async () => (await api.fixture()).state === 3, 'budgeted fixture cleanup');
                const done = await api.fixture();
                assert.equal(done.selection, 0); assert.equal(done.readBytes, 512); assert.equal(done.failedGets, 1);
                assert.equal(done.buffers, 0); assert.equal(done.pins, 0); assert.equal(done.freed, 257); assert.equal(done.finished, 1);
                assert.equal(done.cleanupError, 0); assert(done.rounds > 1 && done.dispatchEnd > done.dispatchStart + 1);
                assert(api.guestLog().includes('VFS FIXTURE cleanup done; namespace and claim released'));
                const after = await api.resources(); assert.equal(after.liveObjects, before.liveObjects); assert.equal(after.objectReferences, before.objectReferences);
                const maintenance = await api.memory(api.symbols.memory_maintenance_stats, 164); assert(maintenance.readUInt32LE(8) <= 256);
                record('fixture-lifetime').observation = done;
            });
        });
        record('fixture-lifetime').result = 'PASS';
        assert(volume(write.disk).current.records.get('/home/user/memory-persist.bin').data.equals(Buffer.from([0,127,255,10,71,0,51])));
        const savedHash = hash(write.disk);
        const cold = await vm('read', fixtures, write.disk, [definitions[0]], async api => {
            await api.check('old-and-new', async () => {
                await api.native('probe', '/vfs-live', 'VFS USER live pass');
                await api.native('fstest', 'memory-read', 'MEMORY READ PASS');
                assert.equal((await api.fixture()).readBytes, 512);
            });
        });
        assert.equal(hash(write.disk), savedHash, 'Cold boot must preserve original seed');
        assert(volume(cold.disk).current.records.get('/home/user/memory-persist.bin').data.equals(Buffer.from([0,127,255,10,71,0,51])));
        record('old-and-new').result = 'PASS'; record('old-and-new').boots = ['write', 'read'];
        record('protected-volumes').result = 'PASS';
        const unknown = images.unknownLegacy(path.join(directory, 'unknown-legacy.img')), unknownHash = hash(unknown);
        for (const [scenario, expected] of [[1, -4], [2, -22], [3, -5]]) {
            const control = images.image(path.join(directory, `control-${scenario}.img`), 10 * 1024 * 1024, 2, scenario);
            const disks = [{file:control, ideIndex:3, readonly:false}];
            if (scenario !== 1) { disks.unshift({file:images.image(path.join(directory, `target-${scenario}.img`), 20 * 1024 * 1024, 1, scenario), ideIndex:1, readonly:false}); }
            const bad = await vm(`rejected-${scenario}`, disks, unknown, [definitions[2]], async api => {
                await api.check('bad-selection', async () => {
                    const state = await api.fixture(); assert.equal(state.state, 4); assert.equal(state.selection, expected);
                    assert.equal(state.pins, 0); assert.equal(state.buffers, 0); assert.equal(state.readBytes, 0);
                    assert(api.guestLog().includes('STORAGE no writable ATA data volume; RAM mode'));
                    await api.native('probe', '/vfs-live', 'VFS USER live pass');
                });
            });
            assert.equal(hash(bad.disk), unknownHash, 'Rejected legacy input must not be initialized');
        }
        assert.equal(hash(unknown), unknownHash);
        record('bad-selection').result = 'PASS'; record('bad-selection').statuses = [-4, -22, -5];
        record('protected-volumes').images = protectedSets;
        assert(report.cases.every(item => item.result === 'PASS')); report.result = 'PASS';
        assert.equal(sources().sha256, build.sourceSha256);
        console.log('PASS VFS isolation: 4 cases, five private VM boots');
    } catch (error) {
        report.error = error.stack;
        const pending = report.cases.find(item => item.result !== 'PASS'); if (pending) { pending.result = 'FAIL'; pending.error = error.message; }
        fs.writeFileSync(path.join(directory, 'failure.log'), error.stack); process.exitCode = 1;
        console.error('FAIL VFS isolation; see failure.log and exact phase report');
    } finally {
        fs.writeFileSync(path.join(directory, 'isolation-report.json'), JSON.stringify(report, null, 2));
        console.log('Report: ' + directory);
    }
}
main(process.argv.slice(2)).catch(error => {console.error(error.stack);process.exitCode = 1;});
