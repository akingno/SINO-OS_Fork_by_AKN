const runModel=require('../support/host-model');
const args=process.argv.slice(2);
if(args.some(a=>!['--list','--colors'].includes(a))) throw Error('Expected [--colors] [--list]');
runModel('pvsh',args.includes('--colors')?['palette','config','highlight','layout']:['quotes','syntax']);
