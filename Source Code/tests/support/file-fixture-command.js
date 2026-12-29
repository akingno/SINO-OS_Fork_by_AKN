const assert=require('node:assert/strict'),{RunSession}=require('../../tools/run-channel');
// Explicit test-fixture transport. Production pvsh is verified through sessions.
module.exports=async function fileFixtureCommand(channel,text){
 const tokens=[];let word='',quote='',active=false;
 for(let i=0;i<text.length;i++){let c=text[i];if(c==='\\'&&quote!=="'"){assert(i+1<text.length);word+=text[++i];active=true;}
 else if((c==='"'||c==="'")&&(!quote||quote===c)){quote=quote?'':c;active=true;}
 else if(!quote&&(c===' '||c==='\t')){if(active){tokens.push(word);word='';active=false;}}
 else if(!quote&&c==='>'){if(active){tokens.push(word);word='';active=false;}if(text[i+1]==='>'){tokens.push('>>');++i;}else tokens.push('>');}
 else {word+=c;active=true;}}
 if(active)tokens.push(word);if(quote||!tokens.length)return null;
 const command=tokens[0];let args;
 const redir=tokens.findIndex(t=>t==='>'||t==='>>');
 const relative=p=>p.startsWith('/')?p.slice(1):'home/user/'+p;
 if(command==='echo'&&redir>0){assert.equal(tokens.length,redir+2);args=[tokens[redir]==='>>'?'append-text':'write-text',relative(tokens[redir+1]),...tokens.slice(1,redir)];}
 else if(['cp','mv','rm','rmdir','mkdir','touch','cat','ls','sync'].includes(command)){args=tokens.map((t,i)=>i===0||t.startsWith('-')?t:relative(t));if(command==='ls'&&args.length===1)args.push('home/user');}
 else return null;
 const session=new RunSession(channel);await session.hello();const r=await session.run('/boot/fstest.xqtb',['fixture',...args],Buffer.alloc(0),{timeoutTicks:60000});
 assert.equal(r.reason,1);return {status:r.code,overflow:false,output:r.stdout};
};
