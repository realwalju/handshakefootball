import test from 'node:test';
import assert from 'node:assert/strict';
import {createGame,step,action,W,H,CROSSBAR} from '../public/engine.js';

const playable=(options)=>{const g=createGame(options);g.phase='playing';return g;};
const clear=(g,except=[])=>{for(const p of g.players)if(!except.includes(p.id)){if(p.n===1){p.x=p.team?W-20:20;p.y=H/2;}else{p.x=p.team?150:60;p.y=p.n*12+20;}p.vx=p.vy=0;}};
const run=(g,frames,input=[{},{}])=>{for(let i=0;i<frames;i++)step(g,input);};
const carrier=(g,id,x,y)=>{const p=g.players[id];Object.assign(p,{x,y,vx:0,vy:0,cool:0,controlTime:0,fx:p.team?-1:1,fy:0});g.ball={x:x+(p.team?-10:10),y,z:0,vx:0,vy:0,vz:0,owner:id,lock:0,last:p.team};g.selected[p.team]=id;return p;};

test('match length and CPU difficulty are options; bad values fall back to defaults',()=>{
  const g=createGame({duration:300,difficulty:'hard'});assert.equal(g.duration,300);assert.equal(g.clock,300);assert.equal(g.difficulty,'hard');
  const d=createGame({duration:'x',difficulty:'impossible'});assert.equal(d.duration,180);assert.equal(d.difficulty,'normal');
  assert.equal(createGame({duration:5}).duration,60);
});

test('a lofted pass flies over a defender in the lane and reaches the receiver',()=>{
  const g=playable();clear(g,[9,5,13,12]);carrier(g,9,400,340);
  const receiver=Object.assign(g.players[5],{x:700,y:340});Object.assign(g.players[13],{x:550,y:340});Object.assign(g.players[12],{x:780,y:120});
  assert.equal(action(g,0,'lob',1,0),true);assert.equal(g.message,'LOFTED PASS');assert.ok(g.ball.vz>0);
  let peak=0;for(let i=0;i<120&&g.ball.owner===null;i++){step(g);peak=Math.max(peak,g.ball.z);}
  assert.ok(peak>CROSSBAR,`peak ${peak}`);assert.equal(g.ball.owner,receiver.id);
});

test('a cross from the flank arrives at head height and an attacker heads at goal',()=>{
  const g=playable();clear(g,[5,10,12]);carrier(g,5,880,90);const striker=Object.assign(g.players[10],{x:960,y:330});Object.assign(g.players[12],{x:1000,y:560});
  g.players[11].x=W-20;g.players[11].y=H/2;
  assert.equal(action(g,0,'lob',.3,1),true);assert.equal(g.message,'CROSS');
  let header=false;for(let i=0;i<120&&g.phase==='playing';i++){step(g);if(g.events.some(e=>e.type==='header'))header=true;if(header)break;}
  assert.ok(header,'expected a header');assert.equal(striker.motion,'header');assert.equal(g.ball.shot,true);
});

test('an over-hit shot sails over the bar for a goal kick',()=>{
  const g=playable();clear(g,[9]);carrier(g,9,700,340);g.players[11].y=60;
  assert.equal(action(g,0,'shoot',1,0,1),true);
  for(let i=0;i<120&&g.phase==='playing';i++)step(g);
  assert.deepEqual(g.score,[0,0]);assert.equal(g.message,'OVER THE BAR');assert.equal(g.players[g.ball.owner].team,1);
  assert.ok(g.events.some(e=>e.type==='miss'));
});

test('the woodwork keeps the ball in play',()=>{
  const g=playable();clear(g);g.ball={x:W-3,y:H/2+GOAL_EDGE(),z:5,vx:300,vy:0,vz:0,owner:null,lock:0,last:0,shot:true};
  step(g);assert.equal(g.message,'OFF THE POST');assert.ok(g.ball.vx<0);assert.equal(g.phase,'playing');assert.deepEqual(g.score,[0,0]);
  const bar=playable();clear(bar);bar.ball={x:W-3,y:H/2,z:CROSSBAR+.5,vx:300,vy:0,vz:0,owner:null,lock:0,last:0,shot:true};
  step(bar);assert.equal(bar.message,'OFF THE BAR');assert.deepEqual(bar.score,[0,0]);
});
function GOAL_EDGE(){return 36.6;}

test('a through ball to a player beyond the second-last defender is offside',()=>{
  const g=playable();clear(g,[9,10,12,13,11]);carrier(g,9,560,340);
  Object.assign(g.players[12],{x:720,y:260});Object.assign(g.players[13],{x:720,y:420});g.players[11].x=W-30;
  const runner=Object.assign(g.players[10],{x:800,y:340});
  assert.equal(action(g,0,'through',1,0),true);assert.ok(g.ball.offside.includes(runner.id));
  for(let i=0;i<120&&g.phase==='playing';i++)step(g);
  assert.equal(g.message,'OFFSIDE');assert.equal(g.players[g.ball.owner].team,1);
  assert.ok(g.events.some(e=>e.type==='whistle'&&e.kind==='offside'));
});

test('pass assistance prefers an onside teammate over an offside one in the same direction',()=>{
  const g=playable();clear(g,[9,10,6,12,13,11]);carrier(g,9,560,340);
  Object.assign(g.players[12],{x:720,y:200});Object.assign(g.players[13],{x:720,y:480});g.players[11].x=W-30;
  Object.assign(g.players[10],{x:800,y:340});Object.assign(g.players[6],{x:690,y:330});
  assert.equal(action(g,0,'pass',1,0),true);assert.equal(g.pass.to,6);
});

test('a tackle through the back of the carrier is a foul and a free kick',()=>{
  const g=playable();clear(g,[9,20]);const owner=carrier(g,9,400,340);
  const defender=Object.assign(g.players[20],{x:388,y:340,fx:1,fy:0,vx:50,vy:0,cool:0,tackleCool:0});g.selected[1]=20;
  assert.equal(action(g,1,'tackle'),true);
  assert.equal(g.phase,'restart');assert.equal(g.ball.owner,owner.id);assert.match(g.message,/FOUL|YELLOW/);
  assert.ok(g.events.some(e=>e.type==='whistle'&&e.kind==='foul'));
  for(const p of g.players)if(p.team===1)assert.ok(Math.hypot(p.x-g.ball.x,p.y-g.ball.y)>=85||p.id===defender.id&&false);
});

test('a foul in the area gives a penalty that the kicker can take',()=>{
  const g=playable();clear(g,[10,20,11]);const owner=carrier(g,10,W-120,350);
  Object.assign(g.players[20],{x:W-132,y:350,fx:1,fy:0,vx:60,vy:0,cool:0,tackleCool:0});g.selected[1]=20;
  action(g,1,'tackle');
  assert.equal(g.phase,'penalty');assert.equal(g.message,'PENALTY');assert.equal(g.ball.owner,owner.id);assert.equal(g.ball.x,W-110);
  assert.equal(action(g,0,'shoot',1,-1,.7),false,'kicker waits for the whistle');
  run(g,50);assert.equal(action(g,0,'shoot',1,-1,.7),true);assert.equal(g.phase,'playing');
  for(let i=0;i<60&&g.phase==='playing';i++)step(g);
  assert.ok(g.score[0]===1||/SAVE|POST|BAR|WIDE|OVER|GOAL KICK|CORNER/.test(g.message),g.message);
});

test('a computer penalty taker shoots on its own',()=>{
  const g=playable();g.bot=[true,false];clear(g,[10,20,11]);carrier(g,10,W-120,350);
  Object.assign(g.players[20],{x:W-132,y:350,fx:1,fy:0,vx:60,vy:0,cool:0,tackleCool:0});g.selected[1]=20;action(g,1,'tackle');
  assert.equal(g.phase,'penalty');run(g,120);assert.notEqual(g.phase,'penalty');
});

test('a goalkeeper dives at a shot heading for the corner',()=>{
  const g=playable();clear(g,[9,11]);carrier(g,9,820,340);const keeper=Object.assign(g.players[11],{x:W-20,y:H/2});
  action(g,0,'shoot',1,-.6,.7);let dived=false;
  for(let i=0;i<40&&g.phase==='playing';i++){step(g);if(keeper.motion==='dive')dived=true;}
  assert.ok(dived);assert.ok(keeper.diveDir===-1);
});

test('events carry increasing sequence numbers and stay bounded',()=>{
  const g=playable();g.bot=[true,true];run(g,1800);
  assert.ok(g.events.length>0&&g.events.length<=16);
  for(let i=1;i<g.events.length;i++)assert.ok(g.events[i].seq>g.events[i-1].seq);
  assert.equal(g.events.at(-1).seq,g.eventSeq);
});

test('the ball lands and rolls; a bouncing ball never sinks below the grass',()=>{
  const g=playable();clear(g);g.ball={x:300,y:340,z:30,vx:100,vy:0,vz:20,owner:null,lock:1,last:0};
  for(let i=0;i<150;i++){step(g);assert.ok(g.ball.z>=0);}assert.equal(g.ball.z,0);assert.equal(g.ball.vz,0);
});

test('old snapshots without heights still simulate',()=>{
  const g=playable();delete g.ball.z;delete g.ball.vz;delete g.events;delete g.eventSeq;delete g.duration;
  run(g,90);assert.ok(Number.isFinite(g.ball.x+g.ball.y+g.ball.z));
});

test('CPU difficulty changes how the computer plays, deterministically',()=>{
  const sim=difficulty=>{const g=createGame({difficulty});g.bot=[false,true];g.phase='playing';run(g,900);return JSON.stringify(g.players.map(p=>[Math.round(p.x),Math.round(p.y)]));};
  assert.equal(sim('hard'),sim('hard'));assert.notEqual(sim('easy'),sim('hard'));
});
