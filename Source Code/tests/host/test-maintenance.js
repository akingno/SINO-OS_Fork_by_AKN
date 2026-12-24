/* Independent specialty; runs on an existing ShellBridge build. */
const {runSpecialty} = require('../support/specialty');
runSpecialty({
    name: 'maintenance',
    cases: require('../support/maintenance-cases.json'),
    run: require('./suites/maintenance').run
});
