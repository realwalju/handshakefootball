import test from 'node:test';
import assert from 'node:assert/strict';
import vm from 'node:vm';
import {readFile} from 'node:fs/promises';

async function boot(saved,offline=false){
 const html=await readFile(new URL(offline?'../touchline-duel-demo.html':'../public/index.html',import.meta.url),'utf8'),elements=new Map(),events={};
 const noop=()=>{};const ctx=new Proxy({}, {get:(o,k)=>o[k]??noop,set:(o,k,v)=>(o[k]=v,true)});
 function element(id){if(!elements.has(id))elements.set(id,{id,hidden:false,value:'',textContent:'',innerHTML:'',style:{},dataset:{},setPointerCapture:noop,classList:{toggle:noop},matches:()=>false,querySelector:()=>({disabled:false}),showModal(){this.open=true;},close(){this.open=false;},getContext:()=>ctx});return elements.get(id);}
 for(const match of html.matchAll(/id="([^"]+)"/g))element(match[1]);
 const buttons=[...html.matchAll(/data-action="([^"]+)"/g)].map(([,kind])=>({dataset:{action:kind},setPointerCapture:noop})),pad={id:'Test Standard Gamepad',index:0,mapping:'standard',axes:[0,0],buttons:Array.from({length:16},()=>({pressed:false}))};let tick;
 const storage=new Map(saved?[['touchline-cpu',JSON.stringify(saved)]]:[]);
 const sandbox={localStorage:{getItem:k=>storage.get(k),setItem:(k,v)=>storage.set(k,v)},console,URL,URLSearchParams,Math,JSON,Number,String,Map,Set,performance:{now:()=>1500},location:{href:'file:///touchline-duel-demo.html',protocol:'file:',search:''},sessionStorage:{getItem:()=>null,removeItem:noop},navigator:{getGamepads:()=>[pad]},window:{scrollTo:noop},setTimeout:noop,setInterval:noop,requestAnimationFrame:f=>tick=f,addEventListener:(name,fn)=>events[name]=fn,document:{getElementById:id=>{assert.ok(elements.has(id),`missing #${id}`);return element(id);},querySelector:()=>element('brand'),querySelectorAll:()=>buttons,addEventListener:noop}};
 const context=vm.createContext(sandbox);
 if(offline){
   const code=html.split('<script>')[1].split('</script>')[0];
   vm.runInContext(code,context);
 }else{
 let engine=await readFile(new URL('../public/engine.js',import.meta.url),'utf8'),client=await readFile(new URL('../public/client.js',import.meta.url),'utf8');vm.runInContext(engine.replace(/export /g,'')+'\n'+client.replace(/^import [^\r\n]+\r?\n/,''),context);
 }
 return {tick:now=>tick(now),element,buttons,pad,events,context,storage,ctx,run:s=>vm.runInContext(s,context)};
}
const submit={preventDefault(){}};
test('client boots, starts a CPU match, responds to movement and passing, and returns to lobby',async()=>{
 const {tick,element,pad,context}=await boot();
 tick(0);await element('view3dButton').onclick();assert.equal(element('pitch').hidden,false);assert.match(element('viewHint').textContent,/keep playing in 2D/);element('practiceButton').onclick();element('cpuForm').onsubmit(submit);for(let i=1;i<78;i++)tick(i*17);assert.equal(element('lobby').hidden,true);assert.match(element('status').textContent,/PLAY VS CPU/);
 assert.match(element('controllerStatus').textContent,/Test Standard Gamepad/);const selected=vm.runInContext('game.selected[0]',context),before=vm.runInContext('game.players[game.selected[0]].x',context);
 pad.axes[0]=1;for(let i=78;i<88;i++)tick(i*17);pad.axes[0]=0;tick(88*17);assert.ok(vm.runInContext('game.players[game.selected[0]].x',context)>before);
 pad.buttons[0].pressed=true;tick(89*17);pad.buttons[0].pressed=false;tick(90*17);assert.notEqual(vm.runInContext('game.selected[0]',context),selected);assert.equal(vm.runInContext('game.ball.owner',context),null);
 for(let i=91;i<220&&vm.runInContext('game.ball.owner===null',context);i++)tick(i*17);assert.notEqual(vm.runInContext('game.ball.owner',context),null);assert.notEqual(vm.runInContext('game.selected[0]',context),selected);assert.match(element('playerLabel').innerHTML,/CORAL/);
 element('leaveButton').onclick();assert.equal(element('lobby').hidden,false);assert.equal(element('status').textContent,'READY TO PLAY');
});
test('CPU setup validates saved options and uses the chosen seconds and difficulty again on rematch',async()=>{
 const {element,run,storage}=await boot({duration:999,difficulty:'oops'});
 run('const originalCreate=createGame;const setups=[];createGame=options=>{if(options)setups.push({...options});return originalCreate(options);};');
 element('practiceButton').onclick();assert.equal(element('cpuSetup').open,true);assert.equal(run('mode'),'lobby');
 assert.equal(element('cpuDuration').value,'180');assert.equal(element('cpuDifficulty').value,'normal');
 element('cpuDuration').value='480';element('cpuDifficulty').value='hard';element('cpuForm').onsubmit(submit);
 assert.equal(element('cpuSetup').open,false);element('rematchButton').onclick();
 const expected={duration:480,difficulty:'hard'};assert.deepEqual(JSON.parse(run('JSON.stringify(setups)')),[expected,expected]);
 const reloaded=await boot(JSON.parse(storage.get('touchline-cpu')));reloaded.element('practiceButton').onclick();
 assert.equal(reloaded.element('cpuDuration').value,'480');assert.equal(reloaded.element('cpuDifficulty').value,'hard');
});
test('keyboard I, gamepad RB rising edge and touch Cross all send lob',async()=>{
 const {element,events,buttons,pad,tick,run}=await boot();element('practiceButton').onclick();element('cpuForm').onsubmit(submit);
 run('const calls=[];sendAction=kind=>calls.push(kind)');
 const key={key:'I',target:{matches:()=>false},repeat:false,preventDefault(){}};
 events.keydown(key);events.keydown({...key,repeat:true});events.keyup(key);
 pad.buttons[5].pressed=true;tick(10);tick(20);pad.buttons[5].pressed=false;tick(30);
 const lobBtn=buttons.find(b=>b.dataset.action==='lob');lobBtn.onpointerdown({...submit,pointerId:1});lobBtn.onpointerup({...submit,pointerId:1});
 assert.equal(run('calls.join(",")'),'lob,lob,lob');
});
test('score bug uses match duration and the broadcast banner consumes fresh moments once',async()=>{
 const {run,element}=await boot();element('practiceButton').onclick();element('cpuForm').onsubmit(submit);
 run("game.duration=480;game.clock=359.2;game.score=[2,1];draw(100)");
 assert.equal(element('clock').textContent,'06:00');assert.equal(element('scoreA').textContent,2);assert.equal(element('scoreB').textContent,1);
 assert.equal(run('matchClock(undefined,300)'),'05:00');assert.equal(run('matchClock(-.2,300)'),'00:00');assert.equal(run('matchClock(180)'),'03:00');
 for(const [message,expected] of [['GOAL · SKY','GOAL · SKY UNITED'],['GOAL · CORAL','GOAL · CORAL FC'],['OFFSIDE','OFFSIDE'],['FOUL · FREE KICK','FOUL · FREE KICK'],['PENALTY','PENALTY'],['YELLOW CARD','YELLOW CARD'],['HALF TIME','HALF TIME'],['FULL TIME · DRAW','FULL TIME'],['GOAL KICK','']]){
   assert.equal(run(`messageMoment(${JSON.stringify(message)},0)`),expected);
 }
 run("game.message='PLAY';game.events=[{seq:45,type:'goal',team:1}];resetPresentation();presentMatch(true)");
 assert.equal(element('moment').hidden,true);
 run("game.events.push({seq:46,type:'goal',team:0});presentMatch(true)");
 assert.equal(element('moment').textContent,'GOAL · CORAL FC');assert.equal(element('moment').dataset.team,'0');
 run("draw(4100);presentMatch(true)");assert.equal(element('moment').hidden,true);
 run("game.events.push({seq:47,type:'card',color:'yellow'});presentMatch(true)");
 assert.equal(element('moment').textContent,'YELLOW CARD');
 run("game.events.push({seq:48,type:'whistle',kind:'full'});presentMatch(true)");
 assert.equal(element('moment').textContent,'FULL TIME');
});
test('2D ball rises and grows while its shadow stays on the turf',async()=>{
 const {ctx,run}=await boot(),arcs=[];ctx.arc=(...args)=>arcs.push(args);
 run('draw(0)');const [shadow,ground]=arcs.slice(-3);arcs.length=0;
 run('game.ball.z=30;draw(1)');const [nextShadow,air]=arcs.slice(-3);
 assert.deepEqual(nextShadow,shadow);assert.equal(air[0],ground[0]);assert.equal(air[1],ground[1]-15);assert.ok(air[2]>ground[2]);
});

test('keyboard, trigger and touch can hold and release close control',async()=>{
  const {run,events,pad,tick,element}=await boot();
  const key={key:'c',target:{matches:()=>false},repeat:false,preventDefault(){}};
  events.keydown(key);assert.equal(run('readInput().duel'),true);
  events.keyup(key);assert.equal(run('readInput().duel'),false);
  pad.buttons[6].pressed=true;tick(17);assert.equal(run('readInput().duel'),true);
  pad.buttons[6].pressed=false;tick(34);assert.equal(run('readInput().duel'),false);
  const button=element('duelTouch');
  button.onpointerdown({...submit,target:button,pointerId:3});assert.equal(run('readInput().duel'),true);
  button.onpointercancel();assert.equal(run('readInput().duel'),false);
});

test('self-contained demo starts a match without network or WebGL',async()=>{
  const {element,tick}=await boot(null,true);
  element('practiceButton').onclick();element('cpuForm').onsubmit(submit);
  for(let i=0;i<160;i++)tick(i*17);
  assert.equal(element('lobby').hidden,true);
  assert.equal(element('clock').textContent,'02:59');
  assert.equal(element('pitch').hidden,false);
});

test('red card events and the match totals agree on the scoreboard',async()=>{
  const {run,element}=await boot();element('practiceButton').onclick();element('cpuForm').onsubmit(submit);
  run("game.events.push({seq:1,type:'card',color:'second-yellow',team:1,number:7});game.stats.reds[1]=1;presentMatch(true);draw(100)");
  assert.match(element('moment').textContent,/RED CARD.*#7/);
  assert.equal(element('moment').dataset.card,'red');
  assert.ok(element('redB').textContent);assert.equal(element('redA').textContent,'');
});

test('Q and LB switch with neutral aim, right stick latches, and card overlays auto-hide',async()=>{
  const {events,pad,element,ctx,run,tick}=await boot();element('practiceButton').onclick();element('cpuForm').onsubmit(submit);
  run('globalThis._acts=[];const _origAction=action;action=(...a)=>{globalThis._acts.push(a);return _origAction(...a);};');
  events.keydown({key:'d',target:{matches:()=>false},repeat:false,preventDefault(){}});
  events.keydown({key:'q',target:{matches:()=>false},repeat:false,preventDefault(){}});
  events.keyup({key:'q',target:{matches:()=>false}});events.keyup({key:'d',target:{matches:()=>false}});
  assert.deepEqual([...run('globalThis._acts.slice(-1)[0].slice(2,5)')],['switch',0,0]);
  pad.axes[0]=1;pad.buttons[4].pressed=true;tick(30);pad.buttons[4].pressed=false;pad.axes[0]=0;tick(50);
  assert.deepEqual([...run('globalThis._acts.slice(-1)[0].slice(2,5)')],['switch',0,0]);
  const before=run('globalThis._acts.length');
  pad.axes[2]=.9;tick(100);tick(400);tick(750);
  assert.equal(run('globalThis._acts.length')-before,1);
  pad.axes[2]=0;tick(800);pad.axes[2]=.9;tick(1100);
  assert.equal(run('globalThis._acts.length')-before,2);
  run("game.events.push({seq:5,type:'goal',team:0,scorerId:9,scorerName:'SILVA',scorerNumber:10});presentMatch(true);draw(100)");
  assert.equal(element('momentOverlay').hidden,false);assert.equal(element('momentHeading').textContent,'GOAL · CORAL FC');
  assert.match(element('momentSub').textContent,/SILVA/);
  run('draw(5000)');
  assert.equal(element('moment').hidden,true);assert.equal(element('momentOverlay').hidden,true);
  const arcs=[];ctx.arc=(...args)=>arcs.push(args);
  run("game.phase='playing';game.ball.owner=game.selected[0];chargeAction='shoot';chargeStart=100;input={x:1,y:-1,sprint:false,duel:true};draw(400)");
  assert.deepEqual(arcs.slice(-3).map(a=>a[2]),[3.7,3.2,1]);
});
