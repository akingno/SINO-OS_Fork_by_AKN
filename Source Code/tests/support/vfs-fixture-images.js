const fs = require('node:fs'), path = require('node:path');
const source = fs.readFileSync(path.join(__dirname, '../../src32/vfs/test_fixture.h'), 'utf8');
const number = name => Number(source.match(new RegExp(`^#define ${name} (\\d+)$`, 'm'))?.[1]);
const headerOffset = number('VFS_FIXTURE_HEADER_OFFSET'), dataOffset = number('VFS_FIXTURE_DATA_OFFSET');
const dataBytes = number('VFS_FIXTURE_DATA_BYTES'), version = number('VFS_FIXTURE_VERSION');
if (![headerOffset, dataOffset, dataBytes, version].every(Number.isSafeInteger)) { throw Error('Fixture layout declarations changed'); }
function image(file, bytes, role, scenario = 0) {
    const fd = fs.openSync(file, 'wx');
    try {
        fs.ftruncateSync(fd, bytes);
        const header = Buffer.alloc(44); header.write('SINO-VFS-QA1', 'ascii');
        header.writeUInt32LE(version, 16); header.writeUInt32LE(scenario, 20); header.writeUInt32LE(role, 24);
        header[28] = role === 1 ? 0x41 : 0x42;
        fs.writeSync(fd, header, 0, header.length, headerOffset);
        const data = Buffer.from(Array.from({length:dataBytes}, (_, i) => (i * 37 + 11) & 255));
        fs.writeSync(fd, data, 0, data.length, dataOffset);
    } finally { fs.closeSync(fd); }
    return file;
}
function unknownLegacy(file) {
    const fd = fs.openSync(file, 'wx');
    try { fs.ftruncateSync(fd, 16 * 1024 * 1024); fs.writeSync(fd, Buffer.from([0x40]), 0, 1, 0); }
    finally { fs.closeSync(fd); }
    return file;
}
module.exports = {image, unknownLegacy};
