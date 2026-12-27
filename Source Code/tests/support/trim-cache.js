const assert = require('node:assert/strict');

// Only at resource baselines, never between cold and hot reads.
module.exports = async function trimCache(command) {
    const deadline = Date.now() + 30000;
    do {
        const reply = (await command('mmtest-cache-trim')).trim();
        assert.match(reply, /^\d+$/);
        if (reply === '0') { return; }
    } while (Date.now() < deadline);
    assert.fail('Cache drain timeout (outstanding pins or concurrent fills)');
};
