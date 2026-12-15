import test from 'node:test';
import assert from 'node:assert/strict';
import {createGame,step,action,switchPlayer,bestDefenderForSwitch,shotPreview,W,H,CROSSBAR,GOAL_HALF} from '../public/engine.js';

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
  assert.equal(g.phase,'setpiece');assert.equal(g.setPiece.kind,'freekick');assert.equal(g.ball.owner,owner.id);assert.match(g.message,/FOUL|YELLOW|RED/);
  assert.ok(g.events.some(e=>e.type==='whistle'&&e.kind==='foul'));
  for(const p of g.players)if(p.team===1)assert.ok(Math.hypot(p.x-g.ball.x,p.y-g.ball.y)>=85||p.id===defender.id&&false);
});

test('a foul in the area gives a penalty that the kicker can take',()=>{
  const g=playable();clear(g,[10,20,11]);const owner=carrier(g,10,W-120,350);
  Object.assign(g.players[20],{x:W-132,y:350,fx:1,fy:0,vx:60,vy:0,cool:0,tackleCool:0});g.selected[1]=20;
  action(g,1,'tackle');
  assert.equal(g.phase,'setpiece');assert.equal(g.setPiece.kind,'penalty');assert.match(g.message,/PENALTY/);assert.equal(g.players[g.ball.owner].team,0);assert.equal(g.ball.x,W-110);
  assert.equal(action(g,0,'shoot',1,-1,.7),false,'kicker waits for the whistle');
  run(g,20);assert.equal(action(g,0,'shoot',1,-1,.7),true);assert.equal(g.phase,'playing');
  for(let i=0;i<60&&g.phase==='playing';i++)step(g);
  assert.ok(g.score[0]===1||/SAVE|POST|BAR|WIDE|OVER|GOAL KICK|CORNER/.test(g.message),g.message);
});

test('a computer penalty taker shoots on its own',()=>{
  const g=playable();g.bot=[true,false];clear(g,[10,20,11]);carrier(g,10,W-120,350);
  Object.assign(g.players[20],{x:W-132,y:350,fx:1,fy:0,vx:60,vy:0,cool:0,tackleCool:0});g.selected[1]=20;action(g,1,'tackle');
  assert.equal(g.phase,'setpiece');assert.equal(g.setPiece.kind,'penalty');run(g,120);assert.notEqual(g.phase,'setpiece');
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

test('free travel and turf impact agree between the 30 and 60 Hz clocks',()=>{
  function flight(rate){
    const g=playable();
    g.ball={x:350,y:340,z:14,vx:131,vy:15,vz:23,spin:.12,lock:10,owner:null,last:0};
    for(let n=0;n<rate*2;n++)step(g,[{},{}],1/rate);
    return g.ball;
  }
  const a=flight(30),b=flight(60);
  for(const key of ['x','y','vx','vy','z','vz'])assert.ok(Math.abs(a[key]-b[key])<.01,key);
  assert.equal(a.z,0);
  const g=playable();
  g.ball={x:400,y:200,z:0,vx:8,vy:0,vz:0,owner:null,lock:10,last:0};
  run(g,30);assert.equal(g.ball.vx,0);assert.ok(g.ball.x>400&&g.ball.x<404);
});

test('a placed shot bends and a driven shot stays straight from the boot',()=>{
  for(const team of [0,1]){
    const g=playable();clear(g);
    carrier(g,team*11+9,team?320:W-320,340);
    const start=g.ball.x,drive=structuredClone(g);
    action(g,team,'shoot',0,1,.65);action(drive,team,'shoot',0,1,1);
    assert.equal(g.ball.x,start);assert.equal(Math.abs(drive.ball.spin),0);
    const slope=Math.abs(g.ball.vy/g.ball.vx);run(g,9);
    assert.ok(Math.abs(g.ball.vy/g.ball.vx)>slope);
  }
});

test('a diagonal shot is judged at the line even if it finishes the tick wide',()=>{
  const g=playable();
  g.ball={x:W-1,y:H/2+31,z:6,vx:300,vy:230,vz:0,owner:null,lock:1,last:0,shot:true};
  step(g);assert.deepEqual(g.score,[1,0]);
  assert.ok(g.events.find(e=>e.type==='goal').y<H/2+36);
});

test('a late pass command is released on contact and cancelled on interception',()=>{
  const g=playable();clear(g,[9,10,20]);
  carrier(g,9,410,340);Object.assign(g.players[10],{x:600,y:340});
  Object.assign(g.players[20],{x:820,y:100});
  g.ball={x:560,y:340,z:0,vx:170,vy:0,vz:0,lock:0,owner:null,last:0};
  g.pass={team:0,from:9,to:10,x:600,y:340,time:1};
  assert.ok(action(g,0,'pass',-1,0));
  assert.equal(g.selected[0],9);
  const intercepted=structuredClone(g);
  Object.assign(intercepted.players[20],{x:568,y:340});
  step(intercepted);assert.equal(intercepted.ball.owner,20);
  assert.equal(intercepted.pass,null);assert.equal(intercepted.players[20].buffer,null);
  run(g,9);assert.equal(g.selected[0],9);assert.equal(g.pass?.to,9);assert.equal(g.pass?.from,10);assert.ok(g.ball.vx<0);
});

test('a defender can jockey backwards while a carrier keeps the ball shielded',()=>{
  const g=playable();clear(g,[9,20]);
  const owner=carrier(g,9,400,340),marker=g.players[20];
  Object.assign(marker,{x:435,y:340,fx:-1,fy:0});
  run(g,15,[{duel:true},{duel:true,x:1}]);
  assert.ok(marker.vx>0&&marker.fx<-.9);
  assert.ok(owner.fx<-.8&&g.ball.x<owner.x);
  assert.equal(g.ball.owner,9);
});

test('a standing tackle connects during extension and cannot take a second swing',()=>{
  const g=playable();clear(g,[9,20]);carrier(g,9,400,340);
  const p=Object.assign(g.players[20],{x:430,y:340,fx:-1,fy:0,vx:-65});
  action(g,1,'tackle');assert.equal(g.ball.owner,9);
  run(g,4,[{x:1},{x:-1}]);assert.equal(g.ball.owner,null);
  assert.equal(action(g,1,'tackle'),false);assert.ok(p.tackleCool>0);
  assert.equal(g.events.filter(e=>e.type==='tackle').length,1);
});

test('referee patrols outside the roster and signals a reckless foul',()=>{
  const g=playable(),x=g.referee.x;run(g,10);assert.notEqual(g.referee.x,x);
  carrier(g,9,410,340);Object.assign(g.players[20],{x:398,y:340,vx:55,fx:1,fy:0});
  action(g,1,'tackle');assert.equal(g.referee.card,true);assert.equal(g.referee.point,1);
  assert.equal(g.players.length,22);run(g,52);assert.equal(g.referee.signalTime,0);
});

test('a keeper parries back into play and cannot gather during recovery',()=>{
  const g=playable();clear(g);
  Object.assign(g.players[11],{x:W-25,y:340});
  g.ball={x:W-40,y:340,z:6,vx:290,vy:0,vz:0,owner:null,lock:0,last:0,shot:true};
  step(g);assert.ok(g.ball.vx<0);assert.equal(g.ball.owner,null);
  run(g,6);assert.equal(g.ball.owner,null);
});

test('a direct throw-in can find a teammate beyond the second-last defender',()=>{
  const g=playable();clear(g,[9,10,12,13]);
  Object.assign(g.players[9],{x:650,y:24});
  Object.assign(g.players[10],{x:810,y:80});
  Object.assign(g.players[12],{x:730,y:220});
  Object.assign(g.players[13],{x:725,y:400});
  g.ball={x:650,y:1,z:0,vx:0,vy:-150,vz:0,owner:null,lock:1,last:1};
  step(g);assert.equal(g.message,'THROW IN');run(g,25);
  assert.ok(action(g,0,'pass',1,.32));assert.ok(g.pass);
  assert.ok(!g.ball.offside?.length);
});

test('a reckless slide dismisses the offender and the referee shows red',()=>{
  const g=playable();clear(g,[9,20]);carrier(g,9,420,330);
  const defender=Object.assign(g.players[20],{x:405,y:330,fx:1,fy:0});
  assert.ok(action(g,1,'slide',1,0));
  assert.equal(g.setPiece.kind,'freekick');assert.equal(g.referee.red,true);
  assert.equal(g.stats.reds[1],1);assert.equal(defender.sentOff,true);
  assert.notEqual(g.selected[1],20);
  run(g,16);assert.ok(action(g,0,'pass',-1,0));
  const x=defender.x;run(g,10);assert.equal(defender.x,x);
  assert.notEqual(g.ball.owner,20);
});

test('a charged pass prefers a longer option in the same lane',()=>{
  const g=playable();clear(g,[9,6,10,12]);carrier(g,9,400,340);
  Object.assign(g.players[12],{x:950,y:480});
  Object.assign(g.players[6],{x:500,y:340});
  Object.assign(g.players[10],{x:690,y:340});
  const long=structuredClone(g);
  action(g,0,'pass',1,0,.18);action(long,0,'pass',1,0,1);
  assert.equal(g.selected[0],6);assert.equal(long.selected[0],10);
  assert.ok(long.ball.vx>g.ball.vx);
});

test('feints have a cooldown and finesse shots carry more spin',()=>{
  const g=playable(),drive=structuredClone(g),curl=structuredClone(g);
  assert.ok(action(g,0,'skill',0,1));assert.equal(g.players[9].motion,'feint');
  assert.equal(action(g,0,'skill',1,0),false);
  action(drive,0,'shoot',1,1,.65);action(curl,0,'shoot',1,1,.65,true);
  assert.ok(Math.abs(curl.ball.spin)>Math.abs(drive.ball.spin));
  assert.equal(curl.stats.shots[0],1);
});

test('only the attacking team can aim and release a corner after setup',()=>{
  const g=playable();
  g.ball={x:W-1,y:50,z:0,vx:140,vy:0,vz:0,owner:null,lock:1,last:1};
  step(g);assert.equal(g.setPiece.kind,'corner');
  assert.equal(action(g,0,'lob'),false);
  const start=g.setPiece.targetY;run(g,16,[{y:1},{}]);
  assert.ok(g.setPiece.targetY>start);
  assert.equal(action(g,1,'lob'),false);assert.ok(action(g,0,'lob'));
  assert.ok(g.pass.cross&&g.ball.vz>0);assert.equal(g.selected[0],g.pass.to);
  assert.equal(g.phase,'playing');
});

test('flank finesse shot curls toward corner, previews curved arc, and mirrors symmetry',()=>{
  const g=playable();clear(g,[9,11]);const shooter=carrier(g,9,W-260,H-120);g.players[11].y=60;
  const preview=shotPreview(g,shooter,-1,.65,true);
  assert.equal(preview.finesse,true);assert.ok(Math.abs(preview.spin)>.35);assert.ok(preview.points.length>=6);
  const startP=preview.points[0],endP=preview.points[preview.points.length-1],midP=preview.points[Math.floor(preview.points.length/2)];
  const chordY=startP.y+(endP.y-startP.y)*((midP.x-startP.x)/(endP.x-startP.x||1));
  assert.ok(Math.abs(midP.y-chordY)>2,'expected visibly curved shot preview trajectory');
  assert.equal(action(g,0,'shoot',1,-1,.65,true),true);
  assert.equal(g.ball.finesse,true);assert.ok(Math.abs(g.ball.spin)>.35);
  for(let i=0;i<90&&g.phase==='playing';i++)step(g);
  assert.ok(g.ball.x>W-40||g.phase==='goal'||g.phase==='setpiece');
  const away=playable();clear(away,[20,0]);carrier(away,20,260,120);away.players[0].y=H-60;
  assert.equal(action(away,1,'shoot',-1,1,.65,true),true);
  assert.equal(away.ball.finesse,true);assert.ok(Math.abs(away.ball.spin)>.35);
});

test('short tap pass selects nearby support option with controlled pace',()=>{
  const g=playable();clear(g,[9,6,10]);carrier(g,9,260,340);
  const near=Object.assign(g.players[6],{x:385,y:345}),far=Object.assign(g.players[10],{x:720,y:340});
  assert.equal(action(g,0,'pass',1,0,.18),true);
  assert.equal(g.pass.to,near.id);assert.notEqual(g.pass.to,far.id);
  assert.ok(Math.hypot(g.ball.vx,g.ball.vy)<260);
});

test('auto-switch responds to opponent passes and loose balls while respecting manual lock',()=>{
  const g=playable();clear(g,[4,5,13,20]);g.selected[0]=5;
  carrier(g,20,520,340);Object.assign(g.players[13],{x:340,y:340});
  Object.assign(g.players[5],{x:760,y:120});Object.assign(g.players[4],{x:410,y:355});
  assert.equal(action(g,1,'pass',-1,0,.45),true);
  step(g);
  assert.equal(g.selected[0],bestDefenderForSwitch(g,0,5)?.id??4);
  switchPlayer(g,0,0,0);
  assert.ok(g.switchLock[0]>0);
  const lockedId=g.selected[0];
  g.ball={x:200,y:340,z:0,vx:-140,vy:0,vz:0,owner:null,lock:0,last:1};g.pass=null;
  Object.assign(g.players[lockedId],{x:650,y:540});Object.assign(g.players[4],{x:250,y:340});
  step(g);assert.equal(g.selected[0],lockedId);
  run(g,25);assert.equal(g.switchLock[0],0);
  g.ball={x:420,y:340,z:0,vx:-80,vy:0,vz:0,owner:null,lock:0,last:1};g.pass=null;
  Object.assign(g.players[lockedId],{x:650,y:540});Object.assign(g.players[4],{x:435,y:340});
  step(g);assert.equal(g.selected[0],4);
});

test('late slide foul positions referee and goal emits scorer metadata without AI crashes',()=>{
  const g=playable();clear(g,[9,5,13]);const passer=carrier(g,9,520,340);
  Object.assign(g.players[5],{x:680,y:340});const tackler=Object.assign(g.players[13],{x:504,y:340,fx:1,fy:0,tackleCool:0,cool:0});
  assert.equal(action(g,0,'pass',1,0,.45),true);
  step(g);
  assert.equal(action(g,1,'slide',1,0,.8),true);
  run(g,2);
  assert.equal(g.phase,'setpiece');assert.ok(g.lastFoul);assert.equal(g.lastFoul.team,1);
  assert.ok(Math.hypot(g.referee.x-g.lastFoul.x,g.referee.y-g.lastFoul.y)<75);
  const goalGame=playable();clear(goalGame,[9]);const scorer=carrier(goalGame,9,W-120,H/2);goalGame.players[11].y=40;
  assert.equal(action(goalGame,0,'shoot',1,0,.6),true);
  for(let i=0;i<90&&goalGame.phase==='playing';i++)step(goalGame);
  assert.equal(goalGame.phase,'goal');
  const goalEvt=goalGame.events.find(e=>e.type==='goal');
  assert.equal(goalEvt?.scorerId,scorer.id);assert.equal(goalEvt?.scorerNumber,scorer.n);
  const fullAi=createGame({difficulty:'hard'});fullAi.bot=[true,true];fullAi.phase='playing';
  run(fullAi,360);
  assert.ok(fullAi.players.every(p=>Number.isFinite(p.x)&&Number.isFinite(p.y)));
  const awaySlide=playable();clear(awaySlide,[9,5,13]);carrier(awaySlide,9,520,340);
  Object.assign(awaySlide.players[5],{x:680,y:340});
  Object.assign(awaySlide.players[13],{x:502,y:340,fx:-1,fy:0,tackleCool:0,cool:0});
  assert.equal(action(awaySlide,0,'pass',1,0,.45),true);
  assert.equal(action(awaySlide,1,'slide',-1,0,.8),true);
  step(awaySlide);assert.equal(awaySlide.phase,'playing');assert.equal(awaySlide.stats.fouls[1],0);
  const og=playable();clear(og);og.players[11].y=40;og.players[12].x=400;
  og.ball={x:W-2,y:H/2,z:0,vx:180,vy:0,vz:0,owner:null,lock:0,last:1,lastPlayer:12};
  step(og);
  const ogEvt=og.events.find(e=>e.type==='goal');
  assert.equal(ogEvt?.ownGoal,true);assert.equal(ogEvt?.scorerId,-1);assert.match(ogEvt?.scorerName||'',/\(OG\)/);
});
