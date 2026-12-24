/* Independent specialty; runs on an existing ShellBridge build. */
const {runSpecialty} = require('../support/specialty');
runSpecialty({
    name: 'memory-waits',
    cases: require('../support/memory-wait-cases.json'),
    run: require('./suites/memory-waits').run
});
