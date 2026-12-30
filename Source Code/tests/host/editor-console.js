const assert=require('node:assert/strict');
const cases=['view','reject','bytes','prompt','typing','clip','undo','persist','conflict','space','exit'].map(n=>'console.edit.'+n);
const lines=Array.from({length:100},(_,i)=>'row '+(i+1)).join('\n');
const samples={lines,crlf:'ab\r\ncd\r\n',utf:'中a文',exact:'x'.repeat(80),plain:'abc'};
function entries(){
    const data={...samples,filler:Buffer.alloc(6<<20,90),large:Buffer.alloc(8<<20,97),huge:Buffer.alloc((8<<20)+1,98),long:Buffer.alloc(1<<20,99)};
    data.large.write('needle',data.large.length-6);
    return Object.entries(data).map(([name,value])=>({path:'/user/'+name,data:Buffer.from(value)}));
}
async function run({check,key,type,screen,until,command,report,guestMemory,snapshot,reboot}){
    const ctrl=k=>key('ctrl',k),alt=k=>key('alt',k);
    const wait=(str)=>until(async()=> (await screen()).includes(str),str,60000);
    const prompt=()=>until(async()=> (await screen()).endsWith('pvsh:~ $'),'prompt');
    const open=async name=>{await type('edit '+name+'\n'); await wait('^G Help');};
    const leave=async()=>{await ctrl('x');await prompt();};
    await prompt();
    await check(cases[0],async()=>{
        await command('help edit','Ctrl+W search');
        assert((await screen()).includes('Y save, N discard, Ctrl+C stay'));
        await type('edi\t');await until(async()=> (await screen()).endsWith('edit'),'complete once');
        await key('ctrl','c');await prompt();
        async function stat(){
            await command('stat lines','change=');
            return (await screen()).replaceAll('\n','').match(/object_key=\d+ change=\d+/)[0];
        }
        await open('+25 lines'); await wait('line 25/100');
        await ctrl('z');await prompt();
        const before=await stat();
        await type('fg\n');await wait('line 25/100');
        await key('pgdn');await wait('line 47/100');
        await alt('g');await type('-1\n'); await wait('line 100/100');
        await ctrl('w');await type('ROW 2\n');await wait('Search wrapped');
        await alt('w');await wait('Match');
        await ctrl('g');await wait('Help   Press');await key('ret');
        await ctrl('z');await prompt();assert.equal(await stat(),before);
        await type('fg\n');await wait('line 20/100');await leave();
        assert(snapshot().get('/home/user/lines').data.equals(Buffer.from(lines)));
    });
    await check(cases[1],async()=>{
        for(const [cmd,error] of [['edit','usage: edit'],['edit /boot','is a directory'],['edit nope/a','not found'],
            ['edit /boot/missing','read-only'],['edit huge','file too large'],['edit lines >out','permission denied'],
            ['edit lines <out','permission denied'],['edit lines &','exit 1 edit lines &']]){
            await command(cmd,error);
        }
        await command('edit huge || echo $?','\n1\n');
        await open('-- +new');await leave();
        assert(!snapshot().has('/home/user/+new'));
    });
    await check(cases[2],async()=>{
        for(const [name,text] of [['/boot/about.txt','Read only'],['crlf','CRLF'],['utf','? a?'],['exact',samples.exact],['plain','abc']]){
            await open(name);await wait(text);
            if(name==='exact'){await key('end');await wait('col 81');}
            await leave();
        }
        const metrics=report.measurements={};
        await type('edit large');let start=Date.now();await key('ret');await wait('^G Help');
        metrics.open8MiBms=Date.now()-start;
        await ctrl('w');await type('needle');start=Date.now();await key('ret');await wait('Match');
        metrics.search8MiBms=Date.now()-start;await leave();
        await open('long');start=Date.now();await key('right');await wait('col 2');
        metrics.longLineKeyMs=Date.now()-start;await leave();
    });
    await check(cases[3],async()=>{
        await open('lines');await key('down');await ctrl('w');await type('ro');
        await wait('Search: ro');await ctrl('z');await prompt();
        await command('ps | grep edit','edit.xqtb');
        {
            const ps=(await screen()).match(/(\d+)\s+edit\.xqtb/);
            assert(ps); report.measurements.smallPages=Number(ps[1])/4;
        }
        await type('fg\n');await wait('Search: ro');
        await type('w 3\n');await wait('Match');await key('right');await wait('line 3/100 col 2');
        await leave();
    });
    const discard=async()=>{await ctrl('x');await wait('Save changes?');await key('n');await prompt();};
    await check(cases[4],async()=>{
        await open('plain');await type('xy\tz\n');await key('delete');await ctrl('d');
        await wait('xy  z\nc');await key('backspace');await wait('xy  zc');
        await discard();assert(snapshot().get('/home/user/plain').data.equals(Buffer.from(samples.plain)));
    });
    await check(cases[5],async()=>{
        await open('lines');await ctrl('k');await ctrl('k');await key('down');await ctrl('u');
        await wait('row 3\nrow 1\nrow 2\nrow 4');
        await alt('6');await ctrl('u');await wait('row 4\nrow 4\nrow 5');await discard();
    });
    await check(cases[6],async()=>{
        await open('empty');await type('hello');await wait('empty *');
        await alt('u');await wait('empty  line 1/1 col 1');
        await alt('e');await wait('empty *');await discard();
        assert(!snapshot().has('/home/user/empty'));
    });
    const save=async()=>{await ctrl('s');await wait('Wrote ');};
    const as=async name=>{await ctrl('o');await wait('Save as:');await ctrl('u');await type(name+'\n');};
    const read=name=>snapshot().get('/home/user/'+name).data;
    await check(cases[7],async()=>{
        await open('note');await type('a');await save();await wait('Wrote 2 bytes');
        await type('b');await save();await wait('Wrote 3 bytes');await leave();
        await open('blank');await save();await leave();
        for(const name of ['crlf','utf','plain']){
            await open(name);await key('right');await type('x');await save();await leave();
        }
        await reboot();
        const files=snapshot();
        for(const [name,text] of Object.entries({note:'ab\n',blank:'',crlf:'axb\r\ncd\r\n',utf:'中xa文',plain:'axbc'})){
            assert.deepEqual(files.get('/home/user/'+name).data,Buffer.from(text),name);
        }
    });
    await check(cases[8],async()=>{
        for(const name of ['note','race']){
            await open(name);await type('mine');await ctrl('z');await prompt();
            await command('echo other >>'+name,'');await type('fg\n');await wait('mine');
            await ctrl('s');await wait('Overwrite?');await key('n');
            assert(read(name).toString().endsWith('other\n'));
            if(name==='note'){
                await as('copy');await wait('Wrote ');await leave();
                assert.equal(read('copy').toString(),'mineab\n');
                assert.equal(read(name).toString(),'ab\nother\n');
            }else{
                await ctrl('s');await wait('Overwrite?');await key('y');await wait('Wrote ');await leave();
                assert.equal(read(name).toString(),'mine\n');
            }
        }
    });
    await check(cases[9],async()=>{
        await open('long');await type('x');await ctrl('s');await wait('* no space left');
        assert((await screen()).startsWith('xcc'));
        await ctrl('z');await prompt();
        await command('rm filler','');
        assert(read('long').equals(Buffer.alloc(1<<20,99)));
        await type('fg\n');await wait('xcc');
        await save();await leave();
        const data=read('long');assert.equal(data.length,(1<<20)+1);assert.equal(data[0],120);
    });
    await check(cases[10],async()=>{
        await open('final');await type('yes');await ctrl('x');await wait('Save changes?');
        await ctrl('c');await wait('Canceled');await ctrl('x');await key('y');await prompt();
        assert.equal(read('final').toString(),'yes\n');
        await open('/boot/about.txt');await type('x');await ctrl('s');await wait('use Ctrl+O');
        await as('final');await wait('Overwrite?');await ctrl('c');await wait('Canceled');
        assert.equal(read('final').toString(),'yes\n');
        await as('final');await wait('Overwrite?');await key('y');await wait('Wrote ');await leave();
        assert(read('final').toString().startsWith('xPAVONIS'));
    });
    require('fs').writeFileSync(require('path').join(require('path').dirname(require.resolve('./editor-console')), '../../../Build Output/dev/runs',report.buildId,'editor-measurements.json'),JSON.stringify(report.measurements));
}
module.exports={run,cases,entries};
