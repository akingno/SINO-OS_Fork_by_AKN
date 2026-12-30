'use strict';
const fs = require('node:fs');
const path = require('node:path');

function layout(root = path.resolve(__dirname, '../../Build Output')) {
    const dev = path.join(root, 'dev');
    const runs = path.join(dev, 'runs');
    const temp = path.join(root, 'temp');
    const archive = path.join(root, 'archive');
    function init() {
        for (const dir of [runs, temp, archive, path.join(root,'hardware'), path.join(root,'release')]) {
            fs.mkdirSync(dir, {recursive:true});
        }
        // Do not replace an existing personal README or edit a file through a link.
        const guide = path.join(root, 'README.md');
        try {
            fs.copyFileSync(path.join(__dirname,'output-guide.md'), guide, fs.constants.COPYFILE_EXCL);
        } catch (error) {
            if (error.code !== 'EEXIST' || !fs.lstatSync(guide).isFile()) throw error;
        }
        return root;
    }
    function unique(parent, name) {
        if (!/^[a-z0-9][a-z0-9_-]*$/i.test(name)) throw Error('Expected a simple task name');
        init();
        return fs.mkdtempSync(path.join(parent, name+'-'));
    }
    function prepare(directory, id) {
        if (!/^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/.test(id || '') ||
            path.relative(path.join(runs,id),directory) !== '') throw Error('Expected dev/runs/<build-id>');
        init();
        fs.mkdirSync(directory); // Never merge two builds, even after an interrupted prepare.
    }
    return {root, dev, runs, archive, init, prepare,
        run:name=>unique(runs,name), scratch:name=>unique(temp,name)};
}
module.exports = {...layout(),layout};

if (require.main === module) {
    const [action,name] = process.argv.slice(2);
    const output = module.exports;
    if (action==='init' && !name) console.log(output.init());
    else if (action==='temp' && name) console.log(output.scratch(name));
    else if (action==='run' && name) console.log(output.run(name));
    else throw Error('Usage: node tools/output.js init | temp <task> | run <task>');
}
