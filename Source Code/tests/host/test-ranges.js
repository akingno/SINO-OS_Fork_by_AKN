/* Independent specialty; runs on an existing ShellBridge build. */
const {runSpecialty} = require('../support/specialty');
runSpecialty({
    name: 'ranges',
    cases: require('../support/range-cases.json'),
    run: require('./suites/ranges').run
});
