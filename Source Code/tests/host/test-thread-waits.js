/* Independent specialty; runs on an existing ShellBridge build. */
const {runSpecialty} = require('../support/specialty');
runSpecialty({
    name: 'thread-waits',
    cases: require('../support/thread-cases.json'),
    run: require('./suites/threads').run
});
