const assert = require('node:assert/strict');
const {runSpecialty} = require('../../../support/specialty');

const cases = ['identity', 'avl', 'ownership', 'scan', 'pins', 'nowait']
    .map(name => ({id: 'memory.page-cache.' + name, name}));
runSpecialty({
    name: 'page-cache', cases,
    async run({check, command}) {
        await require('../../../support/trim-cache')(command);
        for (const [index, item] of cases.entries()) {
            await check(item.name, async () => {
                const id = index + 1;
                const result = await command('mmtest-cache ' + id);
                assert.equal(result.trim(), 'cache check ' + id + ' line 0');
            });
        }
    }
});
