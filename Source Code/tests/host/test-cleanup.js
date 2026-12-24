/* Independent specialty; runs on an existing ShellBridge build. */
const {runSpecialty} = require('../support/specialty');
runSpecialty({
    name: 'cleanup',
    cases: require('../support/cleanup-cases.json'),
    run: require('./suites/cleanup').run
});
