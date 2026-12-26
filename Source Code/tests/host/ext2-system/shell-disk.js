const fs = require('node:fs'), path = require('node:path'), assert = require('node:assert/strict');

// Use only the requested build. Never fall back from a failed Shell run.
module.exports = function shellDisk(directory, build) {
  const read = file => JSON.parse(fs.readFileSync(file, 'utf8'));
  const regression = path.join(directory, 'regression-report.json');
  const suite = fs.existsSync(regression)
    ? read(regression).suites.find(s => s.name === 'shell-commands') : null;
  let file;
  if (suite) {
    assert.equal(suite.result, 'PASS');
    assert.equal(suite.checks, 2);
    file = suite.report;
  } else {
    const run = read(path.join(directory, 'ext2-candidate-report.json'));
    assert.equal(run.result, 'PASS');
    assert.equal(run.buildId, build.buildId);
    file = run.vmReport;
  }
  const relative = path.relative(directory, file);
  assert(!path.isAbsolute(relative) && !relative.startsWith('..'), 'VM report outside requested build');
  const vm = read(file);
  for (const key of ['buildId', 'sourceSha256', 'bootImageSha256']) assert.equal(vm.build[key], build[key]);
  assert.equal(vm.vmStopped, true);
  assert.equal(vm.result, 'PASS');
  assert.deepEqual(vm.cases.map(c => c.id), ['ext2.candidate.root', 'ext2.candidate.shell']);
  const disk = path.join(path.dirname(file), 'volume-1.img');
  assert(fs.existsSync(disk));
  return {disk, vmReport:file};
};
