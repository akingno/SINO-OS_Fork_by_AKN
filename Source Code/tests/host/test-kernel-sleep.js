/* Independent specialty; runs on an existing ShellBridge build. */
const {runSpecialty} = require('../support/specialty');
runSpecialty({
    name: 'kernel-sleep',
    cases: require('../support/kernel-sleep-cases.json'),
    run: require('./suites/kernel-sleep').run
});
