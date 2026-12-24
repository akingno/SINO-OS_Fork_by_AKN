/* Independent specialty; runs on an existing ShellBridge build. */
const {runSpecialty} = require('../support/specialty');
runSpecialty({
    name: 'event-waits',
    cases: require('../support/event-cases.json'),
    run: require('./suites/events').run
});
