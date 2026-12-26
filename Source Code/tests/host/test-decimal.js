const assert=require('node:assert/strict');
const fs=require('node:fs'),path=require('node:path');
const {execFileSync}=require('node:child_process');
const {tool}=require('../../tools/host-tools');
const names=['format','parse','roundtrip','bounds'];
if (process.argv[2]==='--list') {
    console.log(names.join('\n')+'\n4 cases');
    return;
}
const dir=fs.mkdtempSync(path.resolve(__dirname,'../../../Build Output/decimal-'));
const exe=path.join(dir,'decimal.exe'), file=path.join(dir,'decimal-report.json');
const report={result:'FAIL',cases:[]};
function check(name,pairs) {
    const item={id:'sdk.decimal.'+name,result:'FAIL'};
    report.cases.push(item);
    const actual=execFileSync(exe,[],{windowsHide:true,encoding:'utf8',maxBuffer:8<<20,
        input:pairs.map(p=>p[0]+'\n').join('')}).trimEnd().split(/\r?\n/);
    assert.equal(actual.length,pairs.length);
    pairs.forEach(([input,expected],i)=>assert.equal(actual[i],expected,input.slice(0,120)));
    item.result='PASS';
}
function bits(x) {const b=Buffer.alloc(8);b.writeDoubleBE(x);return b.toString('hex');}
function format(x) {return ['F'+bits(x)+' 0',Object.is(x,-0)?'-0':String(x)];}
function parse(s,status=0) {return ['P'+s,status+' '+bits(status===1?1:Number(s))];}
try {
    execFileSync(tool('g++'),['-std=c++17','-O2','-Wall','-Wextra','-Werror',
        path.join(__dirname,'test-decimal.cpp'),'-o',exe],{windowsHide:true});
    check('format',[
        ...[0,-0,Infinity,-Infinity,NaN,Number.MAX_VALUE,Number.MIN_VALUE,
            2**-1022,0.1,0.3,1e-6,1e-7,1e20,1e21,1e23,Math.PI].map(format),
        ['F'+bits(1.25)+' 2','1.2'],['F'+bits(1.75)+' 2','1.8'],
        ['F'+bits(9.99)+' 2','10'],['F'+bits(0.1+0.2)+' 15','0.3']
    ]);
    const half='1.00000000000000011102230246251565404236316680908203125';
    const tiny='0.'+(5n**1075n).toString().padStart(1075,'0');
    check('parse',[
        ...[half,half+'0'.repeat(12000)+'1','9007199254740995','-0','+12.','-.125E+2',
            '1'+'0'.repeat(15000)+'e-15000','1.7976931348623157e308',
            '2.2250738585072014e-308','5e-324',tiny+'1','Infinity','-Infinity','NaN'].map(s=>parse(s)),
        parse(tiny,3)
    ]);
    let state=0x7624ad;
    function next() {state=(Math.imul(state,1664525)+1013904223)>>>0;return state;}
    const random=[];
    for (let i=0;i<30000;++i) {
        const b=Buffer.alloc(8);
        b.writeUInt32LE(next(),0); b.writeUInt32LE(next(),4);
        const x=b.readDoubleLE();
        random.push(format(x));
        if(Number.isFinite(x)) random.push(parse(String(x)));
    }
    for(let e=-1074;e<=1023;++e) random.push(format(2**e));
    check('roundtrip',random);
    check('bounds',[
        ...['',' ','+','-.','1..2','1e','1e+','1E-','1xyz','0x10','Inf','NaNx',' 1','1 '].map(s=>parse(s,1)),
        parse('1e99999999999999999999',2),parse('-1.7976931348623159e308',2),
        parse('-1e-99999999999999999999',3),parse('0e99999999999999')
    ]);
    report.result='PASS';
} catch(e) {
    report.error=e.message;
    process.exitCode=1;
    console.error(e.stack);
} finally {
    fs.writeFileSync(file,JSON.stringify(report,null,2));
    console.log('Report: '+file);
}

