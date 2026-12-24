/* Independent specialty; runs on an existing ShellBridge build. */
const {runSpecialty} = require('../support/specialty');
runSpecialty({
    name: 'pids',
    cases: require('../support/pid-cases.json'),
    run: require('./suites/pids').run
});
