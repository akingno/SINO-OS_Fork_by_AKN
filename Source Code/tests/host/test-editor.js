const runModel=require('../support/host-model');
if(process.argv.slice(2).some(a=>a!=='--list')) throw Error('Only --list is accepted');
runModel('editor',[
    'units','utf8','exact','wrap','column','page','jump','search',
    'random','merge','saved','clip','last','crlf','full','oom'
]);
