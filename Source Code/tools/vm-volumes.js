const fs = require('node:fs'), path = require('node:path'), assert = require('node:assert/strict');
const defaultDataBytes = 1024 ** 3, maxBytes = Number.MAX_SAFE_INTEGER;
function plan(bootDisk, data, {profile = 'standard', fixtures = []} = {}) {
    assert(profile === 'standard' || profile === 'isolated', 'Unknown volume profile');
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
            assert(stat.size % 512n === 0n && stat.size <= BigInt(maxBytes), 'Image exceeds sector/safe integer bounds');

        }
        return {file, ideIndex, readonly, purpose, bytes:Number(stat.size), id:`pavonis-volume-${ideIndex}`};
    }
    const result = [record(bootDisk, 2, false, 'boot')];
    if(data)result.push(record(data,0,false,'data'));
    for (const fixture of fixtures) {
        assert(fixture && [1, 3].includes(fixture.ideIndex) && typeof fixture.readonly === 'boolean', 'Fixture needs IDE 1/3 and explicit readonly policy');
        const entry = record(fixture.file, fixture.ideIndex, fixture.readonly, 'fixture');
        if (fixture.faultSectors !== undefined) {
            const sectors = fixture.faultSectors;
            assert(Array.isArray(sectors) && sectors.length > 0 && sectors.length <= 8 && new Set(sectors).size === sectors.length &&
                sectors.every(n => Number.isSafeInteger(n) && n >= 0 && n < entry.bytes / 512), 'Invalid read fault sectors');
            entry.faultSectors = [...sectors];
            entry.faultConfig = path.join(path.dirname(entry.file), `blkdebug-${entry.ideIndex}.ini`);
            entry.faultRules = sectors.map(n => `[inject-error]\nevent = "read_aio"\nerrno = "5"\nsector = "${n}"\nonce = "off"\n`).join('\n');
            fs.writeFileSync(entry.faultConfig, entry.faultRules);
        }
        result.push(entry);
    }
    return result.sort((a, b) => a.ideIndex - b.ideIndex);
}
function transport(volume, directory) {
    const relative = file => path.relative(directory, file).replaceAll('\\', '/');
    return volume.faultConfig ? `blkdebug:${relative(volume.faultConfig)}:${relative(volume.file)}` : relative(volume.file);
}
function bootArgs(file) {
    return ['-drive', 'file='+file.replaceAll(',', ',,')+',format=raw,if=none,id=pavonis-volume-2',
            '-device','ide-hd,drive=pavonis-volume-2,bus=ide.1,unit=0,bootindex=1'];
}
function args(volumes, directory) {
    return volumes.flatMap(volume => {
        const file=transport(volume,directory);
        if (volume.purpose==='boot') return bootArgs(file);
        return ['-drive', `file=${file.replaceAll(',', ',,')},format=raw,if=ide,index=${volume.ideIndex},id=${volume.id},readonly=${volume.readonly ? 'on' : 'off'}`];
    });
}
function verify(blocks, volumes, directory) {
    const inserted = blocks.filter(block => block.inserted);
    assert.equal(inserted.length, volumes.length, 'Unexpected VM disk attachments');
    for (const volume of volumes) {
        const matches = inserted.filter(block => block.device === volume.id);
        assert.equal(matches.length, 1, 'Missing/duplicate IDE mapping identity');
        const block = matches[0].inserted;
        if (volume.faultConfig) {
            assert.equal(block.file, transport(volume, directory), 'Unexpected blkdebug backing/config identity');
            assert.equal(fs.readFileSync(volume.faultConfig, 'utf8'), volume.faultRules, 'Fault rules changed');
            assert.equal(block.image['virtual-size'], volume.bytes, 'Fault volume capacity');
        }
        const file = fs.realpathSync(volume.faultConfig ? volume.file : path.resolve(directory, block.file));
        assert.equal(file, volume.file, 'Mounted image differs from IDE mapping');
        assert.equal(block.ro, volume.readonly, 'Mounted readonly policy differs');
    }
    return volumes.map(volume => ({...volume, verified:true}));
}
module.exports = {defaultDataBytes, maxBytes, plan, args, verify, bootArgs};
