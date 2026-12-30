'use strict';
const fs=require('node:fs'),path=require('node:path');
const header=fs.readFileSync(path.join(__dirname,'../src32/product-version.h'),'utf8');
const match=header.match(/^#define PAVONIS_VERSION "([0-9]+\.[0-9]+(?:\.[0-9]+)?)"$/m);
if(!match)throw Error('Expected PAVONIS_VERSION in src32/product-version.h');
module.exports=match[1];
if(require.main===module)console.log(module.exports);
