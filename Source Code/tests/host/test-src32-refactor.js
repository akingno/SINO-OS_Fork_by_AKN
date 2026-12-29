/* Pre-refactor behavior tests. --baseline reports known defects separately;
 * default strict mode fails them. No guest source is edited by this runner. */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync} = require('node:child_process');
const host = require('../../tools/host-tools');

const root = path.resolve(__dirname, '../..');
const baseline = process.argv.includes('--baseline');
const args=process.argv.slice(2).filter(arg=>arg!=='--baseline');
const groupAt=args.indexOf('--group');
const group=groupAt<0 ? 'all' : args[groupAt+1];
const groups={
 'diagnostics':['klog.explicit-length','klog.hex-compatibility','klog.no-prefix-or-newline',
  'runner.runtime-source-unchanged']
};
assert(group==='all'||Object.hasOwn(groups,group),'Unknown refactor group');
const unknown=args.filter((arg,i)=>arg!=='--list' && !(groupAt>=0 && (i===groupAt || i===groupAt+1)));
assert.equal(unknown.length,0,'Unknown arguments: '+unknown.join(' '));
const expected=group==='all' ? Object.values(groups).flat() : groups[group];
if(args.includes('--list')) {console.log(expected.join('\n')+'\n'+expected.length+' cases');process.exit(0);}
const run = path.resolve(process.env.PAVONIS_REFACTOR_REPORT_DIR || path.join(root,
  '../Build Output/dev/runs', `src32-contract-${new Date().toISOString().replace(/[:.]/g, '-')}`));
fs.mkdirSync(run, {recursive: true});
const sha256 = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
const known = new Set(); // Historical baseline mode can no longer excuse repaired defects.
const report = {baseline, runtimeModified: false, checks: [], sourceHashes: {}, testHashes: {},
  started: new Date().toISOString()};
for (const name of ['test-src32-refactor.js', 'test-klog.cpp']) {
  report.testHashes[`tests/host/${name}`] = sha256(path.join(__dirname, name));
}
function hashSources(folder) {
  for (const name of fs.readdirSync(path.join(root, folder)).sort()) {
    const relative = `${folder}/${name}`;
    const file = path.join(root, relative);
    if (fs.statSync(file).isDirectory()) hashSources(relative);
    else report.sourceHashes[relative] = sha256(file);
  }
}
for (const folder of ['src32', 'user', 'tests/guest']) hashSources(folder);
function check(id, ok, detail) {
  assert(!report.checks.some(c => c.id === id), `Duplicate check ${id}`);
  const result = ok ? 'PASS' : baseline && known.has(id) ? 'KNOWN-FAIL' : 'FAIL';
  report.checks.push({id, result, ...(detail === undefined ? {} : {detail})});
  console.log(`${result} ${id}`);
}
try {
 if(group==='all'||group==='diagnostics') {

  const modes = [0,1].map(debug => {
    const exe = path.join(run,'klog-test-'+debug+'.exe');
    const options = {windowsHide:true,timeout:30000};
    execFileSync(host.tool('g++'),[path.join(__dirname,'test-klog.cpp'),'-DPAVONIS_DEBUG_LOG='+debug,
      '-std=c++17','-O2','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-o',exe],options);
    return execFileSync(exe,[],{...options,encoding:'utf8'}).trim().split(/\r?\n/).map(line=>{
      const match=line.match(/^CHECK\t([\w.-]+)\t([01])$/);
      assert(match,line);
      return {id:match[1],ok:match[2]==='1'};
    });
  });
  assert.deepEqual(modes[0].map(c=>c.id),modes[1].map(c=>c.id));
  modes[0].forEach((c,i)=>check(c.id,c.ok && modes[1][i].ok));
 }
} catch (error) {
  console.error(error.stack || String(error));
  check('runner.execution', false, error.stack || String(error));
} finally {
  const changed = Object.entries(report.sourceHashes).filter(([name, hash]) => sha256(path.join(root, name)) !== hash);
  report.runtimeModified = changed.length > 0;
  if(group==='all'||group==='diagnostics') check('runner.runtime-source-unchanged', !changed.length, changed.map(([name]) => name));
  else if(changed.length) check('runner.source-changed',false,changed.map(([name])=>name));
  const actual=report.checks.map(c=>c.id).sort();
  if(JSON.stringify(actual)!==JSON.stringify([...expected].sort())) check('runner.case-plan',false,{expected,actual});
  report.finished = new Date().toISOString();
  report.summary = Object.fromEntries(['PASS', 'KNOWN-FAIL', 'FAIL'].map(result =>
    [result, report.checks.filter(c => c.result === result).length]));
  report.goalSatisfied = !report.checks.some(c => c.result !== 'PASS');
  fs.writeFileSync(path.join(run, 'src32-refactor-report.json'), JSON.stringify(report, null, 2) + '\n');
  console.log(JSON.stringify(report.summary));
  console.log(`Report: ${path.join(run, 'src32-refactor-report.json')}`);
  process.exitCode = report.summary.FAIL ? 1 : 0;
}
