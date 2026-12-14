const fs = require('node:fs'), path = require('node:path'), assert = require('node:assert/strict');
const legacyBytes = 16 * 1024 * 1024, maxBytes = 0x10000000 * 512;
function plan(iso, legacy, {profile = 'legacy', fixtures = []} = {}) {
    assert(profile === 'legacy' || profile === 'isolated', 'Unknown volume profile');
    assert(Array.isArray(fixtures) && fixtures.length <= 2, 'At most two fixture disks');
    assert(profile === 'isolated' || !fixtures.length, 'Fixtures require the explicit isolated profile');
    const files = new Set(), identities = new Set(), indexes = new Set();
    function record(filename, ideIndex, readonly, purpose) {
        const file = fs.realpathSync(filename), stat = fs.statSync(file, {bigint:true});
        assert(stat.isFile() && stat.size > 0n, 'Expected an existing nonempty image');
        const key = process.platform === 'win32' ? file.toLowerCase() : file;
        const identity = stat.ino ? `${stat.dev}:${stat.ino}` : key;
        assert(!files.has(key) && !identities.has(identity) && !indexes.has(ideIndex), 'Duplicate image or IDE slot');
        files.add(key); identities.add(identity); indexes.add(ideIndex);
        if (purpose !== 'boot') {
            assert(stat.size % 512n === 0n && stat.size <= BigInt(maxBytes), 'Image exceeds sector/LBA28 bounds');
            if (purpose === 'legacy') { assert.equal(stat.size, BigInt(legacyBytes), 'Legacy image must remain 16 MiB'); }
        }
        return {file, ideIndex, readonly, purpose, bytes:Number(stat.size), id:`sino-volume-${ideIndex}`};
    }
    const result = [record(legacy, 0, false, 'legacy'), record(iso, 2, true, 'boot')];
    for (const fixture of fixtures) {
        assert(fixture && [1, 3].includes(fixture.ideIndex) && typeof fixture.readonly === 'boolean', 'Fixture needs IDE 1/3 and explicit readonly policy');
        result.push(record(fixture.file, fixture.ideIndex, fixture.readonly, 'fixture'));
    }
    return result.sort((a, b) => a.ideIndex - b.ideIndex);
}
function args(volumes, directory) {
    return volumes.flatMap(volume => ['-drive', `file=${path.relative(directory, volume.file).replaceAll('\\', '/').replaceAll(',', ',,')},format=raw,if=ide,index=${volume.ideIndex},id=${volume.id}${volume.purpose === 'boot' ? ',media=cdrom' : ''},readonly=${volume.readonly ? 'on' : 'off'}`]);
}
function verify(blocks, volumes, directory) {
    const inserted = blocks.filter(block => block.inserted);
    assert.equal(inserted.length, volumes.length, 'Unexpected VM disk attachments');
    for (const volume of volumes) {
        const matches = inserted.filter(block => block.device === volume.id);
        assert.equal(matches.length, 1, 'Missing/duplicate IDE mapping identity');
        const block = matches[0].inserted;
        const file = fs.realpathSync(path.resolve(directory, block.file));
        assert.equal(file, volume.file, 'Mounted image differs from IDE mapping');
        assert.equal(block.ro, volume.readonly, 'Mounted readonly policy differs');
    }
    return volumes.map(volume => ({...volume, verified:true}));
}
module.exports = {legacyBytes, maxBytes, plan, args, verify};
