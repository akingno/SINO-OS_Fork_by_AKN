'use strict';
const path = require('node:path');
const bridge = process.argv[2]?.toLowerCase()==='true';
require('./build-xqtb').build('--all',{
    out:path.resolve(__dirname,'../build32/user'),
    action:bridge?'bridge':'build'
});
