export const W = 1050, H = 680, DURATION = 180, CROSSBAR = 24.4, GOAL_HALF = 36.6;
// Ten simulation units equal one metre on the 105 x 68 metre pitch.
export const PACE = Object.freeze({jog:58,sprint:88,dribble:50,dribbleSprint:72,passMin:155,passMax:245,throughMin:195,throughMax:285,shotMin:220,shotMax:310});
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
const dist = (a,b) => Math.hypot(a.x-b.x,a.y-b.y);
const unit = (x,y) => {const d=Math.hypot(x,y)||1;return [x/d,y/d];};
// Aerial ball: 9.8 m/s^2 at ten units per metre, less drag in the air than rolling.
const GRAVITY=98,AIR_DRAG=.12,GROUND_DRAG=.48,FOOT_REACH=15,HEAD_REACH=25,KEEPER_REACH=27;
const SKILL={easy:.72,normal:1,hard:1.22};
const skill=(g,team)=>g.bot?.[team]?SKILL[g.difficulty]||1:1;
const elapsed=g=>(g.duration??DURATION)-g.clock;
// Deterministic 0..1 noise so the shared server simulation stays reproducible.
const noise=(a,b=0)=>{const v=Math.sin(a*12.9898+b*78.233)*43758.5453;return v-Math.floor(v);};
function emit(g,type,data={}){g.eventSeq=(g.eventSeq||0)+1;(g.events||=[]).push({seq:g.eventSeq,type,...data});if(g.events.length>16)g.events.splice(0,g.events.length-16);}
const inBox=(team,x,y)=>(team?x>W-165:x<165)&&y>138&&y<542;
const formation = [[55,340],[230,95],[200,255],[200,425],[230,585],[430,130],[385,275],[385,405],[430,550],[650,260],[650,420]];
const roles = ['GK','LB','CB','CB','RB','LM','CM','CM','RM','ST','ST'];
const traits = [
  [.8,.74,.9],[.96,.8,.84],[.84,.78,.91],[.86,.8,.92],[.95,.79,.84],
  [1,.9,.86],[.9,.92,.92],[.92,.94,.94],[.99,.9,.87],[.97,.89,.94],[.95,.87,.92]
];
export function createGame(options={}) {
  const duration=clamp(Math.round(Number(options?.duration)||DURATION),60,900),difficulty=SKILL[options?.difficulty]?options.difficulty:'normal';
  const g={players:[],ball:{x:525,y:340,z:0,vx:0,vy:0,vz:0,owner:null,lock:0,last:0},selected:[9,20],score:[0,0],clock:duration,duration,difficulty,events:[],eventSeq:0,phase:'kickoff',pause:1.2,message:'KICKOFF',kickTeam:0,bot:[false,false],aiTick:0,pass:null,press:[-1,-1],pressHold:[0,0]};
  for(let t=0;t<2;t++) formation.forEach(([x,y],n)=>g.players.push({id:t*11+n,team:t,n:n+1,role:roles[n],x:t?W-x:x,y,homeX:t?W-x:x,homeY:y,vx:0,vy:0,fx:t?-1:1,fy:0,stamina:1,cool:0,pace:traits[n][0],control:traits[n][1],awareness:traits[n][2]}));
  resetPositions(g,0);return g;
}
function resetPositions(g,team) {
  for(const p of g.players){p.x=p.homeX;p.y=p.homeY;p.vx=p.vy=0;p.fx=p.team?-1:1;p.fy=0;p.cool=0;p.tackleCool=0;p.challengeTime=0;p.controlTime=0;p.buffer=null;p.motionTime=0;p.planTime=0;p.runTime=0;p.keeperHold=0;p.possessionTime=0;p.decisionTime=0;p.diveTime=0;}
  const k=g.players[team*11+9];k.x=team?540:510;k.y=340;
  const other=g.players[team*11+10];other.x=team?600:450;other.y=400;
  for(const p of g.players) if(p.team!==team) p.x=p.team?Math.max(p.x,570):Math.min(p.x,480);
  g.selected=[9,20];g.selected[team]=k.id;g.ball={x:k.x+(team?-12:12),y:k.y,z:0,vx:0,vy:0,vz:0,owner:k.id,lock:0,last:team};
  g.kickTeam=team;
  g.pass=null;g.press=[-1,-1];g.pressHold=[0,0];
}
function nearest(g,team,x,y,exclude=-1,keeper=false) {
  return g.players.filter(p=>p.team===team&&p.id!==exclude&&(keeper||p.n!==1)).sort((a,b)=>Math.hypot(a.x-x,a.y-y)-Math.hypot(b.x-x,b.y-y))[0];
}
export function switchPlayer(g,team) {
  if(![0,1].includes(team)||g.phase==='ended')return;
  const owner=g.players[g.ball.owner];
  if(owner?.team===team){g.selected[team]=owner.id;return;}
  const next=nearest(g,team,g.ball.x,g.ball.y,g.selected[team]);if(next)g.selected[team]=next.id;
}
export function action(g,team,kind,aimX=0,aimY=0,power=.65) {
  // A penalty is taken by the selected kicker once the referee allows it.
  const penalty=g.phase==='penalty'&&kind==='shoot'&&g.pause<=0&&g.penalty?.team===team;
  if((g.phase!=='playing'&&!penalty)||![0,1].includes(team))return false;
  if(!Number.isFinite(aimX)||!Number.isFinite(aimY)||!Number.isFinite(power))return false;
  const p=g.players[g.selected[team]], b=g.ball;
  if(kind==='switch'){switchPlayer(g,team);return true;}
  if(p.cool>0)return false;
  if(kind==='tackle') {
    if(p.tackleCool>0)return false;
    challenge(g,p);
    return true;
  }
  if(b.owner!==p.id)return false;
  if(!['pass','through','shoot','lob'].includes(kind))return false;
  // A tap during a first touch is retained and released when the feet are set.
  if(p.controlTime>0){p.buffer={kind,aimX,aimY,power};return true;}
  let dx=aimX,dy=aimY;if(Math.hypot(dx,dy)<.1){dx=p.fx;dy=p.fy;}
  [dx,dy]=unit(dx,dy);
  let speed=0,vz=0,kickPower=.35;
  // Pass assistance prefers onside receivers; an offside one is only chosen deliberately.
  const flagged=new Set(kind==='shoot'?[]:offsideIds(g,team,p));
  if(kind==='pass'||kind==='through'){
    const sign=team?-1:1;
    const candidates=g.players.filter(q=>q.team===team&&q.id!==p.id&&q.n!==1).map(q=>{
      const future={x:q.x+q.vx*.35,y:q.y+q.vy*.35},d=dist(p,future),dot=((future.x-p.x)*dx+(future.y-p.y)*dy)/(d||1);
      const forwardSpeed=sign*q.vx,runBonus=/run|overlap/.test(q.intent||'')?70:0;
      return {q,d,dot,rank:dot*420-d*.3+passSpace(g,p,future)*1.45+(kind==='through'?Math.max(0,forwardSpeed)*1.5+runBonus:0)-(flagged.has(q.id)?260:0)};
    }).filter(q=>q.d>25&&q.d<500).sort((a,b)=>b.rank-a.rank);
    const target=(candidates.find(c=>c.dot>.15)||candidates[0])?.q;if(!target)return false;
    const baseDistance=dist(p,target),nearbyDefenders=g.players.filter(q=>q.team!==team).sort((a,c)=>dist(a,target)-dist(c,target)),space=nearbyDefenders[0]?clamp(dist(nearbyDefenders[0],target),0,120):120;
    const lead=kind==='through'?clamp(45+Math.max(0,sign*target.vx)*.7+space*.32,55,125):0;
    const arrival=kind==='through'?clamp(.68+baseDistance/300,.85,1.75):clamp(.52+baseDistance/260,.72,1.65);
    let tx=target.x+target.vx*arrival*.72+(kind==='through'?sign*lead:0),ty=target.y+target.vy*arrival*.72;
    // Fast, blind changes of direction lose a little precision without turning
    // ordinary passes into dice rolls.
    const bodyAlignment=clamp(p.fx*dx+p.fy*dy,-1,1),error=(1-bodyAlignment)*Math.hypot(p.vx,p.vy)*.035;
    ty+=Math.sin(p.id*2.17+elapsed(g)*.7)*error;
    [dx,dy]=unit(clamp(tx,15,W-15)-p.x,clamp(ty,15,H-15)-p.y);
    const kickDistance=dist(p,{x:tx,y:ty}),required=kickDistance*.48/(1-Math.exp(-.48*arrival));
    speed=kind==='through'?clamp(required,PACE.throughMin,PACE.throughMax):clamp(required,PACE.passMin,PACE.passMax);
    g.pass={team,from:p.id,to:target.id,x:clamp(tx,15,W-15),y:clamp(ty,15,H-15),through:kind==='through',time:clamp(dist(p,target)/speed*2+1.2,2,5)};
    p.runTime=3.6;p.runX=clamp(p.x+(team?-100:100),40,W-40);p.runY=clamp(p.y+(p.y<H/2?-38:38),45,H-45);p.planTime=0;
    // The intended receiver attacks the target under AI control. Selection only
    // changes in receive(), after somebody has physically controlled the ball.
    g.message=kind==='through'?'THROUGH BALL':'PASS';kickPower=.25+speed/900;
  }else if(kind==='lob'){
    // Lofted pass or cross: chooses longer, wider and box targets, then flies
    // over the defence. From a wide final-third position into the box it is a
    // cross that arrives at head height.
    const sign=team?-1:1,attackX=team?0:W;
    const candidates=g.players.filter(q=>q.team===team&&q.id!==p.id&&q.n!==1).map(q=>{
      const d=dist(p,q),dot=((q.x-p.x)*dx+(q.y-p.y)*dy)/(d||1),box=Math.abs(q.x-attackX)<200&&Math.abs(q.y-H/2)<170;
      return {q,d,dot,rank:dot*380+Math.min(d,420)*.25+passSpace(g,p,q)*1.2+(box?90:0)-(flagged.has(q.id)?260:0)};
    }).filter(c=>c.d>80&&c.d<720).sort((a,c)=>c.rank-a.rank);
    const target=(candidates.find(c=>c.dot>.2)||candidates[0])?.q;if(!target)return false;
    const cross=Math.abs(p.y-H/2)>140&&Math.abs(p.x-attackX)<400&&Math.abs(target.x-attackX)<210&&Math.abs(target.y-H/2)<175;
    const T=clamp(.85+dist(p,target)/430,1,2.1);
    let tx=target.x+target.vx*T*.6+(cross?sign*14:sign*Math.max(0,sign*target.vx)*.3),ty=target.y+target.vy*T*.6;
    const bodyAlignment=clamp(p.fx*dx+p.fy*dy,-1,1),error=(1-bodyAlignment)*Math.hypot(p.vx,p.vy)*.06+(1-(p.control??.86))*25;
    tx+=Math.cos(p.id*1.3+elapsed(g)*.9)*error*.5;ty+=Math.sin(p.id*2.17+elapsed(g)*.7)*error;
    tx=clamp(tx,20,W-20);ty=clamp(ty,20,H-20);[dx,dy]=unit(tx-p.x,ty-p.y);
    speed=Math.hypot(tx-p.x,ty-p.y)*AIR_DRAG/(1-Math.exp(-AIR_DRAG*T));
    vz=((cross?17:0)+GRAVITY*T*T/2)/T;
    g.pass={team,from:p.id,to:target.id,x:tx,y:ty,through:false,lob:true,cross,time:T+1.6};
    p.runTime=3.6;p.runX=clamp(p.x+sign*90,40,W-40);p.runY=clamp(p.y+(p.y<H/2?38:-38),45,H-45);p.planTime=0;
    g.message=cross?'CROSS':'LOFTED PASS';kickPower=.45;
  }else if(kind==='shoot'){
    g.pass=null;
    power=clamp(Number(power)||.65,.2,1);
    // Shooting is goal-relative: vertical input selects a part of the goal
    // instead of sending a literal diagonal toward the touchline.
    const goalX=team?0:W,goalY=H/2+clamp(aimY,-1,1)*31;
    [dx,dy]=unit(goalX-p.x,goalY-p.y);
    speed=PACE.shotMin+power*(PACE.shotMax-PACE.shotMin);g.message='SHOT';kickPower=.55+power*.45;
    // A clean strike rises gently; an over-hit one climbs toward or over the bar.
    const d=Math.hypot(goalX-p.x,goalY-p.y),flight=-Math.log(Math.max(.05,1-d*AIR_DRAG/speed))/AIR_DRAG;
    const height=clamp(3+power*13+Math.max(0,power-.85)*110+(noise(elapsed(g),p.id)-.5)*6*(1.6-skill(g,team)),1,60);
    vz=(height+GRAVITY*flight*flight/2)/flight;
    if(penalty)startPenaltyKick(g,team);
  }else return false;
  b.owner=null;b.x=p.x+dx*10;b.y=p.y+dy*10;b.z=0;b.vx=dx*speed;b.vy=dy*speed;b.vz=vz;b.lock=.06;b.last=team;b.control=0;b.shot=kind==='shoot';p.cool=.28;
  // Attackers beyond the second-last defender when the ball is played are offside if they play it.
  b.offside=kind==='shoot'?null:[...flagged];
  p.fx=dx;p.fy=dy;p.motion=kind==='lob'?'lob':'kick';p.motionTime=.32;emit(g,'kick',{power:Math.round(kickPower*100)/100});
  return true;
}
function turn(p,x,y,dt,rate=7){
  if(Math.hypot(x,y)<.01)return;
  const current=Math.atan2(p.fy,p.fx),target=Math.atan2(y,x),difference=Math.atan2(Math.sin(target-current),Math.cos(target-current));
  const angle=current+clamp(difference,-rate*dt,rate*dt);p.fx=Math.cos(angle);p.fy=Math.sin(angle);
}
function locomotion(p,vx,vy,dt,human=false,carrying=false){
  const dx=vx-p.vx,dy=vy-p.vy,d=Math.hypot(dx,dy),braking=vx*p.vx+vy*p.vy<0||Math.hypot(vx,vy)<Math.hypot(p.vx,p.vy);
  const current=Math.hypot(p.vx,p.vy),ratio=clamp(current/(carrying?PACE.dribbleSprint:PACE.sprint),0,1);
  const acceleration=braking?(human?230:190):(human?(carrying?205-ratio*95:185-ratio*70):145-ratio*45),amount=Math.min(1,acceleration*dt/(d||1));
  p.vx+=dx*amount;p.vy+=dy*amount;
  if(Math.hypot(vx,vy)<.1&&Math.hypot(p.vx,p.vy)<2)p.vx=p.vy=0;
  const x=p.x+p.vx*dt,y=p.y+p.vy*dt;p.x=clamp(x,9,W-9);p.y=clamp(y,9,H-9);
  if(p.x!==x)p.vx=0;if(p.y!==y)p.vy=0;
  if(Math.hypot(p.vx,p.vy)>5){const rate=human?(carrying?6.4-ratio*2.7:6.8-ratio*2.5):5-ratio*1.6;turn(p,p.vx,p.vy,dt,rate);}
}
// True when p is behind the carrier, i.e. a challenge would go through the player.
function fromBehind(p,owner){const [ox,oy]=unit(p.x-owner.x,p.y-owner.y);return owner.fx*ox+owner.fy*oy<-.55;}
function challenge(g,p){
  const b=g.ball,owner=g.players[b.owner];p.tackleCool=.85;p.cool=.16;p.motion='tackle';p.motionTime=.4;p.challengeTime=0;emit(g,'tackle');
  if(!owner||owner.team===p.team||b.lock>0)return;
  const [dx,dy]=unit(b.x-p.x,b.y-p.y),reach=dist(p,b)<=19&&dx*p.fx+dy*p.fy>=-.15;
  // Going through the carrier (from behind, or into the body without reaching the ball) is a foul.
  if(dist(p,owner)<17&&(fromBehind(p,owner)||!reach)){foul(g,p,owner);return;}
  // Reach the exposed ball, rather than stealing it through the carrier's body.
  if(!reach)return;
  b.owner=null;b.vx=dx*70+p.vx*.3;b.vy=dy*70+p.vy*.3;b.lock=.07;b.last=p.team;b.control=0;b.shot=false;b.offside=null;
  owner.cool=.35;owner.controlTime=0;owner.buffer=null;g.pass=null;g.message='BALL CHALLENGED';
}
function foul(g,p,owner){
  const reckless=fromBehind(p,owner)&&Math.hypot(p.vx,p.vy)>40;p.fouls=(p.fouls||0)+1;
  emit(g,'whistle',{kind:'foul'});
  const card=!p.booked&&(reckless||p.fouls>=3);
  if(card){p.booked=true;emit(g,'card',{team:p.team,color:'yellow'});}
  if(inBox(p.team,owner.x,owner.y)){awardPenalty(g,owner.team,owner.id);return;}
  restart(g,owner.team,owner.x,owner.y,card?'YELLOW CARD':'FOUL · FREE KICK',91.5,owner.id);
}
function offsideLine(g,team){
  // Progress (toward the attacking goal) of the second-last opponent, keeper included.
  const depth=g.players.filter(q=>q.team!==team).map(q=>team?W-q.x:q.x).sort((a,c)=>c-a);
  return depth[1]??W;
}
function offsideIds(g,team,passer){
  const progress=q=>team?W-q.x:q.x,line=Math.max(offsideLine(g,team),progress(g.ball),W/2);
  return g.players.filter(q=>q.team===team&&q.id!==passer.id&&progress(q)>line+3).map(q=>q.id);
}
function offside(g,p){
  emit(g,'whistle',{kind:'offside'});
  restart(g,1-p.team,p.x,p.y,'OFFSIDE',91.5);
}
function receive(g,p,x,y){
  const b=g.ball;
  if(b.offside?.includes(p.id)&&b.last===p.team){offside(g,p);return;}
  const incoming=Math.hypot(b.vx-p.vx,b.vy-p.vy),alignment=p.fx*(-b.vx)+p.fy*(-b.vy);
  const touchQuality=p.control??.86,chest=(b.z||0)>9?.1:0;
  p.controlTime=clamp((.12+incoming/1300+(alignment<0?.06:0))*(1.18-touchQuality*.2)+chest,.12,.5);
  p.motion='touch';p.motionTime=p.controlTime;p.vx*=.7;p.vy*=.7;p.challengeTime=0;p.touchPhase=0;
  b.owner=p.id;b.x=x;b.y=y;b.z=0;b.vz=0;b.last=p.team;b.lock=.07;b.control=p.controlTime;b.shot=false;b.offside=null;
  g.pass=null;g.selected[p.team]=p.id;emit(g,'touch');
}
function header(g,p,x,y,z){
  const b=g.ball;
  if(b.offside?.includes(p.id)&&b.last===p.team){offside(g,p);return;}
  const goalX=p.team?0:W,sign=p.team?-1:1,chance=Math.abs(goalX-x)<220&&Math.abs(y-H/2)<170,t=elapsed(g);
  p.motion='header';p.motionTime=.45;p.challengeTime=0;
  b.owner=null;b.x=x;b.y=y;b.z=z;b.lock=.12;b.last=p.team;b.offside=null;b.control=0;g.pass=null;g.message='HEADER';emit(g,'header');
  let dx,dy,speed,vz;
  if(chance){
    // Head it down toward the side of the goal the keeper is not covering.
    const keeper=g.players[(1-p.team)*11],aimY=H/2+(keeper.y<H/2?1:-1)*(14+noise(t,p.id)*16)+(noise(p.id,t)-.5)*30*(1.4-(p.awareness??.9));
    [dx,dy]=unit(goalX-x,aimY-y);speed=150+(p.awareness??.9)*55;
    const flight=Math.abs(goalX-x)/Math.max(1,Math.abs(dx*speed));vz=(4+noise(t*3,p.id)*10-z+GRAVITY*flight*flight/2)/Math.max(.15,flight);
    b.shot=true;
  }else{
    // Clear it away from goal, or nod it on toward the attack.
    [dx,dy]=unit(sign,(y-H/2)/H*1.4+(noise(t,p.id)-.5)*.8);speed=135;vz=42;b.shot=false;
  }
  b.vx=dx*speed;b.vy=dy*speed;b.vz=vz;p.fx=dx;p.fy=dy;
}
function awardPenalty(g,team,takerId){
  const sign=team?-1:1,spotX=team?110:W-110,goalX=team?0:W,keeper=g.players[(1-team)*11];
  const kicker=g.players[takerId]??g.players[team*11+9];
  for(const q of g.players){q.vx=q.vy=0;q.planTime=0;q.controlTime=0;q.challengeTime=0;q.buffer=null;q.motionTime=0;q.diveTime=0;q.cool=0;}
  // Everyone except the kicker and the keeper waits outside the area, behind the ball.
  g.players.filter(q=>q.id!==kicker.id&&q.id!==keeper.id&&!(q.n===1&&q.team===team)).forEach((q,i)=>{q.x=goalX-sign*(185+(i%2)*22);q.y=150+i*20;});
  kicker.x=spotX-sign*16;kicker.y=H/2;kicker.fx=sign;kicker.fy=0;keeper.x=goalX-sign*8;keeper.y=H/2;keeper.fx=-sign;keeper.fy=0;
  g.ball={x:spotX,y:H/2,z:0,vx:0,vy:0,vz:0,owner:kicker.id,lock:0,last:team};g.selected[team]=kicker.id;g.pass=null;
  g.phase='penalty';g.pause=1.4;g.penalty={team,kicker:kicker.id};g.message='PENALTY';emit(g,'whistle',{kind:'penalty'});
}
function keeperDive(g,p){
  // Commit to a dive when a shot is about to cross the line out of reach.
  const b=g.ball;if(!b.shot||b.owner!==null||p.diveTime>0)return;
  const goalX=p.team?W:0;if(p.team?b.vx<=0:b.vx>=0)return;
  const t=(goalX-b.x)/b.vx;if(t<=0||t>.42)return;
  const y=b.y+b.vy*t,z=b.z+b.vz*t-GRAVITY*t*t/2,level=skill(g,p.team);
  if(z>CROSSBAR+4||Math.abs(y-H/2)>GOAL_HALF+12||Math.abs(y-p.y)<10)return;
  p.diveY=clamp(y+(noise(elapsed(g),p.id)-.5)*(1.3-level)*24,H/2-GOAL_HALF-6,H/2+GOAL_HALF+6);
  p.diveDir=Math.sign(p.diveY-p.y)||1;p.diveTime=.7;p.diveDelay=.2/level;p.motion='dive';p.motionTime=.8;
}
function startPenaltyKick(g,team){
  // The keeper guesses a side at the moment of the kick (sometimes stays central).
  const keeper=g.players[(1-team)*11],guess=noise(elapsed(g)*1.7,g.score[0]*3+g.score[1]);
  keeper.diveDir=guess<.4?-1:guess<.8?1:0;keeper.diveY=H/2+keeper.diveDir*30;keeper.diveTime=keeper.diveDir?.62:.3;keeper.diveDelay=.1;
  if(keeper.diveDir){keeper.motion='dive';keeper.motionTime=.8;}
  g.phase='playing';g.penalty=null;
}
function laneDistance(p,a,b){
  const dx=b.x-a.x,dy=b.y-a.y,t=clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/(dx*dx+dy*dy||1),0,1);
  return Math.hypot(p.x-a.x-t*dx,p.y-a.y-t*dy);
}
function passSpace(g,carrier,target){
  let space=120,lane=80;
  for(const q of g.players)if(q.team!==carrier.team){space=Math.min(space,dist(q,target));lane=Math.min(lane,laneDistance(q,carrier,target));}
  return space*.45-Math.max(0,32-lane)*4;
}
function receivingPoint(g,p){
  const b=g.ball,pass=g.pass,speed=Math.hypot(b.vx,b.vy),time=clamp(dist(p,b)/(speed||1),.06,.45),travel=(1-Math.exp(-.48*time))/.48;
  const future={x:clamp(b.x+b.vx*travel,15,W-15),y:clamp(b.y+b.vy*travel,15,H-15)};
  const ballBehind=(b.x-p.x)*b.vx+(b.y-p.y)*b.vy<0;
  if(pass?.lob&&((b.z||0)>FOOT_REACH||dist(p,b)>60))return {x:pass.x,y:pass.y};
  return pass?.through&&(dist(p,b)>95||ballBehind)?{x:pass.x,y:pass.y}:future;
}
function steeringVelocity(g,p,target,speed,avoid=true){
  const d=dist(p,target),desired=Math.min(speed,Math.sqrt(1100*Math.max(0,d-1)),speed*d/38);
  let [dx,dy]=unit(target.x-p.x,target.y-p.y),vx=dx*desired,vy=dy*desired;
  if(avoid)for(const q of g.players){
    if(q.id===p.id||q.id===g.ball.owner&&p.intent==='press')continue;
    const px=p.x+p.vx*.16-q.x-q.vx*.16,py=p.y+p.vy*.16-q.y-q.vy*.16,separation=Math.hypot(px,py);
    const radius=q.team===p.team?52:g.ball.owner===p.id?72:30;
    if(separation<radius&&separation>.01){const force=(1-separation/radius)*speed*.9;vx+=px/separation*force;vy+=py/separation*force;}
  }
  const magnitude=Math.hypot(vx,vy);if(magnitude>speed){vx*=speed/magnitude;vy*=speed/magnitude;}
  return {vx,vy};
}
function teamContext(g,team,inputs,dt){
  const sign=team?-1:1,b=g.ball,owner=g.players[b.owner],possession=owner?.team??g.pass?.team;
  const players=g.players.filter(p=>p.team===team&&p.n!==1),selected=g.players[g.selected[team]],input=inputs[team]||{};
  const manual=!g.bot[team],engaged=manual&&dist(selected,b)<95&&Math.hypot(input.x||0,input.y||0)>.15;
  const candidates=players.filter(p=>!manual||p.id!==selected.id);
  const score=p=>dist(p,b)+(p.role==='CB'&&sign*(b.x-W/2)>-80?65:0);
  candidates.sort((a,c)=>score(a)-score(c));
  g.pressHold[team]=Math.max(0,(g.pressHold[team]||0)-dt);
  const previous=candidates.find(p=>p.id===g.press[team]);
  let presser=engaged?selected:candidates[0];
  if(!engaged&&previous&&g.pressHold[team]>0&&score(previous)<score(presser)+75)presser=previous;
  if(presser?.id!==g.press[team]){g.press[team]=presser?.id??-1;g.pressHold[team]=.65;}
  const coverPoint={x:b.x-sign*65,y:b.y};
  const cover=candidates.filter(p=>p.id!==presser?.id).sort((a,c)=>dist(a,coverPoint)-dist(c,coverPoint))[0];
  const progress=p=>team?W-p.x:p.x,ballU=progress(b),marks=new Map(),used=new Set(),support=new Map();let runner=-1;
  if(owner?.team===team){
    const available=players.filter(p=>p.id!==owner.id),ahead=available.filter(p=>progress(p)>progress(owner)+20);
    const runnerPool=(ahead.length?ahead:available).filter(p=>p.n>=6).sort((a,c)=>(dist(a,owner)-progress(a)*.08-(a.awareness??.9)*35)-(dist(c,owner)-progress(c)*.08-(c.awareness??.9)*35));
    runner=runnerPool[0]?.id??-1;
    const options=available.filter(p=>p.id!==runner).sort((a,c)=>dist(a,owner)-dist(c,owner));
    ['wall','forward','recycle'].forEach((role,index)=>{if(options[index])support.set(options[index].id,role);});
  }
  if(possession!==team){
    const threats=g.players.filter(p=>p.team!==team&&p.n!==1&&p.id!==owner?.id&&progress(p)<670).sort((a,c)=>progress(a)-progress(c));
    for(const defender of players.filter(p=>p.n<=5||p.n===7||p.n===8)){
      if(defender.id===presser?.id||defender.id===cover?.id)continue;
      const threat=threats.filter(p=>!used.has(p.id)).sort((a,c)=>(dist(defender,a)+Math.abs(defender.homeY-a.y)*.3)-(dist(defender,c)+Math.abs(defender.homeY-c.y)*.3))[0];
      if(threat){marks.set(defender.id,threat);used.add(threat.id);}
    }
  }
  // Attackers hold the offside line; a defender attacks the landing point of a lofted ball.
  const onside=Math.max(offsideLine(g,team)-16,ballU);
  const contest=g.pass?.lob&&g.pass.team!==team?players.slice().sort((a,c)=>dist(a,g.pass)-dist(c,g.pass))[0]?.id:-1;
  return {team,sign,b,owner,possession,ballU,progress,presser:presser?.id,cover:cover?.id,marks,support,runner,onside,contest};
}
function openPosition(g,p,candidates,carrier){
  let best=candidates[0],bestScore=-Infinity;
  for(const target of candidates){
    target.x=clamp(target.x,45,W-45);target.y=clamp(target.y,35,H-35);
    let score=carrier?passSpace(g,carrier,target):0;
    for(const q of g.players)if(q.team===p.team&&q.id!==p.id)score-=Math.max(0,65-dist(q,target))*.8;
    score-=dist(p,target)*.055;
    if(score>bestScore){bestScore=score;best=target;}
  }
  return best;
}
function plan(g,p,context){
  const {sign,b,owner,possession,ballU,marks}=context,time=elapsed(g);
  const lane=p.homeY<H/2?-1:1,phase=time*.65+p.id*2.17,pulse=(Math.sin(phase)+1)/2;
  const point=(u,y)=>({x:p.team?W-u:u,y});let target,speed=43+(p.n*7%12),intent='shape';
  if(p.n===1){
    target={x:p.team?W-32:32,y:clamp(340+(b.y-340)*.3,312,368)};speed=70;
    const ownDistance=p.team?W-b.x:b.x;
    if(ownDistance<140&&Math.abs(b.y-340)<145&&(!owner||possession!==p.team))target={x:clamp(b.x+b.vx*.12,p.team?W-105:20,p.team?W-20:105),y:clamp(b.y+b.vy*.12,210,470)};
    intent='keeper';
  }else if(g.pass?.to===p.id&&b.owner===null){target=receivingPoint(g,p);speed=78;intent='receive';}
  else if(p.id===context.contest&&b.owner===null){target={x:g.pass.x,y:g.pass.y};speed=76;intent='contest';}
  else if(owner?.id===p.id){
    target=point(W-45,340+(p.homeY-340)*.2);speed=PACE.dribble;
    const opponent=g.players.filter(q=>q.team!==p.team).sort((a,c)=>dist(p,a)-dist(p,c))[0];
    if(opponent&&dist(p,opponent)<100)target.y=clamp(p.y+(p.y>=opponent.y?85:-85),80,H-80);
    intent='carry';
  }else if(possession!==p.team&&p.id===context.presser){
    target={x:clamp(b.x+(owner?owner.vx:b.vx)*.18-sign*(owner?15:0),15,W-15),y:clamp(b.y+(owner?owner.vy:b.vy)*.18,15,H-15)};speed=68;intent='press';
  }else if(possession!==p.team&&p.id===context.cover){
    target={x:b.x-sign*68,y:clamp(b.y+lane*48,45,H-45)};speed=54;intent='cover';
  }else if(possession===p.team){
    if(p.runTime>0){target={x:p.runX,y:p.runY};speed=73;intent='pass-and-move';}
    else if(owner&&p.id===context.runner&&ballU>220&&ballU<880){
      const channel=p.homeY<H/2?-1:1;
      target={x:owner.x+sign*clamp(145+Math.max(0,sign*owner.vx),145,205),y:clamp(owner.y+channel*(95+Math.abs(owner.y-H/2)*.15),55,H-55)};
      speed=78;intent='line-breaking run';
    }
    else if(owner&&context.support.has(p.id)){
      const role=context.support.get(p.id),side=p.homeY<owner.y?-1:1;
      if(role==='wall')target={x:owner.x-sign*35,y:owner.y+side*72};
      else if(role==='forward')target={x:owner.x+sign*82,y:owner.y-side*92};
      else target={x:owner.x-sign*115,y:owner.y-side*48};
      target=openPosition(g,p,[target,{x:target.x-sign*24,y:target.y+side*32},{x:target.x+sign*28,y:target.y-side*30}],owner);
      speed=role==='forward'?64:52;intent=role==='wall'?'wall pass option':role==='forward'?'forward diagonal':'recycle option';
    }
    else{
      let u,y=p.homeY;
      if(p.n<=5){
        u=clamp(ballU-285,95,650)+(p.role==='CB'?-12:20);y=340+(p.homeY-340)*.94+(b.y-340)*.12;
        if(p.role!=='CB'&&ballU>430&&lane*(b.y-340)>80){u=ballU-30+pulse*105;y=lane<0?55:H-55;intent='overlap';}
      }else if(p.n===6||p.n===9){
        u=clamp(ballU+35+pulse*95,300,W-65);y=lane<0?58:H-58;
        if(ballU>650&&lane*(b.y-340)>70){u=Math.min(W-45,ballU+110);y=340+lane*(105+40*pulse);}
        intent='wide run';
      }else if(p.n===7||p.n===8){
        const forward=p.n===8&&pulse>.4;u=clamp(ballU+(forward?45:-100),160,W-105);y=clamp(b.y+lane*(95+25*pulse),105,H-105);intent=forward?'support run':'show for pass';
      }else{
        const run=(Math.sin(time*.7+(p.n===10?0:Math.PI))+1)/2;
        u=clamp(ballU+(run>.45?135+run*65:15),430,W-48);y=340+lane*(75+55*run)+(b.y-340)*.19;intent=run>.45?'channel run':'drop for pass';
      }
      const base=point(u,y),options=[base,point(u-32,y+lane*32),point(u+35,y-lane*35)];
      target=openPosition(g,p,options,owner);speed=intent==='channel run'||intent==='overlap'?75:45+(p.n*7%12);
    }
  }else{
    const back=clamp(ballU-125,80,580),depth=p.n<=5?0:p.n<=9?125:255;
    target=point(clamp(back+depth+(p.n%2?12:-12),45,W-65),340+(p.homeY-340)*.78+(b.y-340)*.25);
    const mark=marks.get(p.id);
    if(mark){const weight=context.progress(mark)<400?.76:.45;target.x+=(mark.x-sign*27-target.x)*weight;target.y+=(mark.y+(b.y-mark.y)*.08-target.y)*weight;intent='track runner';}
  }
  if(possession===p.team&&p.n!==1&&!['receive','carry','pass-and-move'].includes(intent)){
    // Stay onside: hold the line until the pass is played.
    const u=p.team?W-target.x:target.x;if(u>context.onside)target={x:p.team?W-context.onside:context.onside,y:target.y};
  }
  p.intent=intent;
  const responsiveness=intent==='receive'||intent==='press'||intent==='keeper'||intent==='contest'?.78:.48;
  p.targetX=clamp(Number.isFinite(p.targetX)?p.targetX+(target.x-p.targetX)*responsiveness:target.x,12,W-12);
  p.targetY=clamp(Number.isFinite(p.targetY)?p.targetY+(target.y-p.targetY)*responsiveness:target.y,15,H-15);p.targetSpeed=speed;
  p.planTime=.45+(p.id*13%37)/100;
}
function restart(g,team,x,y,message,clearance=70,takerId=null) {
  const chosen=g.players[takerId],p=chosen?.team===team?chosen:nearest(g,team,x,y);p.x=clamp(x,25,W-25);p.y=clamp(y,25,H-25);
  for(const q of g.players){q.vx=q.vy=0;q.planTime=0;q.controlTime=0;q.challengeTime=0;q.buffer=null;q.motionTime=0;q.diveTime=0;}p.cool=0;g.pass=null;
  g.ball={x:p.x,y:p.y,z:0,vx:0,vy:0,vz:0,owner:p.id,lock:.5,last:team};g.selected[team]=p.id;
  g.phase='restart';g.pause=.8;g.message=message;
  // Opponents retreat the required distance; pushing them along the line to
  // the ball lines them up between the ball and their goal, like a wall.
  for(const q of g.players)if(q.team!==team&&dist(p,q)<clearance){const goalSide=q.team?1:-1,d=dist(p,q),[ux,uy]=d>1?unit(q.x-p.x,q.y-p.y):[goalSide,0];q.x=clamp(p.x+ux*clearance,15,W-15);q.y=clamp(p.y+uy*clearance,15,H-15);}
}
export function step(g,inputs=[{},{}],dt=1/30) {
  dt=Number.isFinite(dt)?clamp(dt,0,.05):0;if(g.phase==='ended'||dt===0)return;
  g.ball.z??=0;g.ball.vz??=0;
  if(g.phase==='penalty'){
    g.pause-=dt;const kicker=g.players[g.ball.owner];
    // A computer kicker picks a corner; a human who waits too long shoots anyway.
    if(kicker&&(g.bot[kicker.team]&&g.pause<=-.8||g.pause<=-12)){const t=elapsed(g),corner=noise(t,kicker.id)<.5?-1:1;g.selected[kicker.team]=kicker.id;action(g,kicker.team,'shoot',kicker.team?-1:1,corner*(.55+noise(kicker.id,t)*.45),.62+noise(t*2,kicker.id)*.2);}
    return;
  }
  if(g.phase!=='playing'){
    g.pause-=dt;if(g.pause<=0){emit(g,'whistle',{kind:g.phase==='restart'?'restart':'kickoff'});g.phase='playing';g.message='PLAY';}return;
  }
  g.clock=Math.max(0,g.clock-dt);if(g.clock<=0){g.phase='ended';emit(g,'whistle',{kind:'full'});for(const p of g.players)p.vx=p.vy=0;g.ball.vx=g.ball.vy=g.ball.vz=0;g.ball.z=0;g.message=g.score[0]===g.score[1]?'FULL TIME · DRAW':`FULL TIME · ${g.score[0]>g.score[1]?'CORAL':'SKY'} WINS`;return;}
  g.aiTick+=dt;const b=g.ball;b.lock=Math.max(0,b.lock-dt);
  if(g.pass){g.pass.time-=dt;if(g.pass.time<=0||b.owner!==null)g.pass=null;}
  g.press??=[-1,-1];g.pressHold??=[0,0];
  const owner=g.players[b.owner],possession=owner?.team??g.pass?.team;
  if(g.lastPossession!==possession){for(const p of g.players)p.planTime=Math.min(p.planTime||0,.12+p.id%5*.04);g.lastPossession=possession;}
  const contexts=[teamContext(g,0,inputs,dt),teamContext(g,1,inputs,dt)],movements=[];
  // Decide against the same snapshot before moving anyone. Each player rethinks
  // on a different cadence, while acceleration turns decisions into curved runs.
  for(const p of g.players){
    p.cool=Math.max(0,p.cool-dt);p.tackleCool=Math.max(0,(p.tackleCool||0)-dt);p.runTime=Math.max(0,(p.runTime||0)-dt);p.planTime=Math.max(0,(p.planTime||0)-dt);
    p.motionTime=Math.max(0,(p.motionTime||0)-dt);p.controlTime=Math.max(0,(p.controlTime||0)-dt);
    if(b.owner!==p.id){p.controlTime=0;p.buffer=null;}
    p.keeperHold=b.owner===p.id?(p.keeperHold||0)+dt:0;p.possessionTime=b.owner===p.id?(p.possessionTime||0)+dt:0;p.decisionTime=Math.max(0,(p.decisionTime||0)-dt);
    if(p.stamina<.04)p.exhausted=true;if(p.stamina>.35)p.exhausted=false;
    if(p.n===1&&b.owner!==p.id)keeperDive(g,p);
    if(p.diveTime>0){
      // A diving keeper commits laterally after a short reaction, then can't recover.
      p.diveTime=Math.max(0,p.diveTime-dt);p.diveDelay=Math.max(0,(p.diveDelay||0)-dt);
      const move=p.diveDelay>0?0:clamp((p.diveY??p.y)-p.y,-60*dt,60*dt);p.y=clamp(p.y+move,9,H-9);p.vx*=.8;p.vy=move/dt;continue;
    }
    const inp=inputs[p.team]||{},human=p.id===g.selected[p.team]&&!g.bot[p.team]&&(p.n!==1||b.owner===p.id);
    let dx=Number.isFinite(inp.x)?clamp(inp.x,-1,1):0,dy=Number.isFinite(inp.y)?clamp(inp.y,-1,1):0;
    if(Math.hypot(dx,dy)>1)[dx,dy]=unit(dx,dy);
    const assist=human&&Math.hypot(dx,dy)<.05&&g.pass?.to===p.id&&b.owner===null;
    if(human&&!assist){
      const sprint=!!inp.sprint&&!p.exhausted&&Math.hypot(dx,dy)>.05;
      p.stamina=clamp(p.stamina+(sprint?-.22:.14)*dt,0,1);
      const carrying=b.owner===p.id,pace=.88+(p.pace??.9)*.14,speed=(carrying?(sprint?PACE.dribbleSprint:PACE.dribble):(sprint?PACE.sprint:PACE.jog))*pace*(p.controlTime>0?.55:1)*(p.motion==='tackle'&&p.motionTime>0?.45:1);movements.push({p,vx:dx*speed,vy:dy*speed,human:true,carrying});continue;
    }
    if(assist){p.intent='receive';const velocity=steeringVelocity(g,p,receivingPoint(g,p),78);movements.push({p,...velocity,human:true});continue;}
    const context=contexts[p.team];
    if(p.planTime<=0||p.n===1||p.id===owner?.id||(possession!==p.team&&p.id===context.presser)||g.pass?.to===p.id)plan(g,p,context);
    const target={x:p.targetX,y:p.targetY},sprint=p.targetSpeed>65&&!p.exhausted&&dist(p,target)>45;
    p.stamina=clamp(p.stamina+(sprint?-.12:.13)*dt,0,1);
    const pace=(.88+(p.pace??.9)*.14)*(g.bot[p.team]?.95+.05*skill(g,p.team):1),speed=(p.exhausted?Math.min(52,p.targetSpeed):p.targetSpeed)*pace*(p.controlTime>0?.55:1);
    movements.push({p,...steeringVelocity(g,p,target,speed)});
  }
  for(const movement of movements){const {p,vx,vy,human,carrying}=movement;locomotion(p,vx,vy,dt,human,carrying);if(!human&&Math.hypot(p.vx,p.vy)<8)turn(p,b.x-p.x,b.y-p.y,dt,4);}
  // One committed presser challenges; the rest screen lanes or track runners.
  const carrier=g.players[b.owner];
  if(carrier&&b.lock<=0){
    const challengers=g.players.filter(p=>p.team!==carrier.team&&p.cool===0&&p.tackleCool===0&&
      (p.n===1||p.id===contexts[p.team].presser)&&
      (p.n===1||g.bot[p.team]||p.id!==g.selected[p.team])&&dist(p,b)<(p.n===1?21:19)&&
      (p.n===1||!fromBehind(p,carrier)||noise(elapsed(g)*5,p.id)<.12));
    challengers.sort((a,c)=>dist(a,carrier)-dist(c,carrier));
    const challenger=challengers[0];
    for(const p of g.players){p.challengeTime=p===challenger?(p.challengeTime||0)+dt:0;}
    if(challenger&&challenger.challengeTime>(challenger.n===1?.18:.38/skill(g,challenger.team)))challenge(g,challenger);
  }
  const current=g.players[b.owner];
  if(current?.buffer&&current.controlTime<=0&&current.cool===0){const queued=current.buffer;current.buffer=null;const previous=g.selected[current.team];g.selected[current.team]=current.id;action(g,current.team,queued.kind,queued.aimX,queued.aimY,queued.power);if(b.owner===current.id)g.selected[current.team]=previous;}
  if(current&&current.cool===0){
    const sign=current.team?-1:1,previous=g.selected[current.team];
    if(current.n===1&&g.bot[current.team]&&current.keeperHold>.72){g.selected[current.team]=current.id;if(!action(g,current.team,'pass',sign,0))g.selected[current.team]=previous;}
    else if(g.bot[current.team]&&current.n!==1&&current.decisionTime<=0){
      current.decisionTime=(.7+(current.n*7%31)/100)/skill(g,current.team);
      const distanceToGoal=Math.abs(current.x-(current.team?0:W)),pressure=g.players.some(q=>q.team!==current.team&&dist(current,q)<82),attackSign=current.team?-1:1;
      const offsideNow=new Set(offsideIds(g,current.team,current));
      const choices=g.players.filter(q=>q.team===current.team&&q.id!==current.id&&q.n!==1&&!offsideNow.has(q.id)).map(q=>({q,advance:attackSign*(q.x-current.x),space:passSpace(g,current,q),distance:dist(current,q)})).filter(option=>option.distance<430).sort((a,c)=>(c.advance+c.space*.8)-(a.advance+a.space*.8));
      const option=choices[0],runOption=choices.find(choice=>/line-breaking|overlap/.test(choice.q.intent||'')&&choice.space>12&&choice.advance>30),windowOpen=option&&option.space>8&&option.advance>35;
      g.selected[current.team]=current.id;
      const attackX=current.team?0:W,boxMate=g.players.some(q=>q.team===current.team&&q.n!==1&&q.id!==current.id&&!offsideNow.has(q.id)&&Math.abs(q.x-attackX)<200&&Math.abs(q.y-H/2)<150);
      const wide=Math.abs(current.y-H/2)>170&&distanceToGoal<330,ownThird=distanceToGoal>760;
      if(distanceToGoal<300&&Math.abs(current.y-H/2)<190&&current.possessionTime>.45){const aim=Math.sin(current.id+elapsed(g))*(1.15-skill(g,current.team)*.15);action(g,current.team,'shoot',attackX-current.x,aim,.66+skill(g,current.team)*.12);}
      else if(wide&&boxMate&&current.possessionTime>.6){const target=g.players.filter(q=>q.team===current.team&&q.n!==1&&q.id!==current.id&&!offsideNow.has(q.id)).sort((a,c)=>Math.abs(a.x-attackX)+Math.abs(a.y-H/2)-Math.abs(c.x-attackX)-Math.abs(c.y-H/2))[0];action(g,current.team,'lob',target.x-current.x,target.y-current.y);}
      else if(ownThird&&pressure&&!windowOpen&&current.possessionTime>.3)action(g,current.team,'lob',attackSign,0);
      else if((pressure&&current.possessionTime>.35)||(windowOpen&&current.possessionTime>1.35)){const target=runOption||option,through=target===runOption;action(g,current.team,through?'through':'pass',target.q.x-current.x,target.q.y-current.y);}
    }
  }
  // Resolve only physical overlaps; anticipation and personal space do most work.
  for(let i=0;i<g.players.length;i++)for(let j=i+1;j<g.players.length;j++){
    const a=g.players[i],c=g.players[j],d=dist(a,c);if(d<18){const angle=(i+j*7)*2.39996,[dx,dy]=d>.01?unit(c.x-a.x,c.y-a.y):[Math.cos(angle),Math.sin(angle)];const n=(18-d)*(1-Math.exp(-10*dt))*.5;a.x=clamp(a.x-dx*n,9,W-9);a.y=clamp(a.y-dy*n,9,H-9);c.x=clamp(c.x+dx*n,9,W-9);c.y=clamp(c.y+dy*n,9,H-9);}
  }
  if(b.owner!==null){const p=g.players[b.owner],speed=Math.hypot(p.vx,p.vy);p.touchPhase=(p.touchPhase||0)+speed*dt*.12;
    const pulse=.5+.5*Math.sin(p.touchPhase+p.id),touch=5+Math.min(1,speed/72)*(3+5*pulse),side=Math.sin(p.touchPhase*.5+p.id)*Math.min(1,speed/72)*1.2;
    const blend=1-Math.exp(-(p.controlTime>0?9:18)*dt),tx=p.x+p.fx*touch-p.fy*side,ty=p.y+p.fy*touch+p.fx*side;
    b.x+=(tx-b.x)*blend;b.y+=(ty-b.y)*blend;b.vx=p.vx;b.vy=p.vy;b.z=0;b.vz=0;b.control=p.controlTime;
  }
  else{
    const oldX=b.x,oldY=b.y,oldZ=b.z;b.x+=b.vx*dt;b.y+=b.vy*dt;
    if(b.z>0||b.vz>0){
      b.z+=b.vz*dt;b.vz-=GRAVITY*dt;
      // Bounce with energy loss; small hops settle into a rolling ball.
      if(b.z<=0){b.z=0;if(b.vz<-18){b.vz=-b.vz*.42;b.vx*=.8;b.vy*=.8;}else b.vz=0;}
    }
    const drag=Math.exp(-(b.z>0?AIR_DRAG:GROUND_DRAG)*dt);b.vx*=drag;b.vy*=drag;
    // Swept collision: fast shots cannot tunnel through a keeper or defender.
    // Players only reach a ball at a height they can play: feet/chest, head, or a keeper's hands.
    if(b.lock<=0){const candidates=[];const vx=b.x-oldX,vy=b.y-oldY,len=vx*vx+vy*vy;
      for(const p of g.players){const t=len?clamp(((p.x-oldX)*vx+(p.y-oldY)*vy)/len,0,1):0;const d=Math.hypot(p.x-(oldX+t*vx),p.y-(oldY+t*vy)),z=oldZ+(b.z-oldZ)*t;
        const hardShot=!!b.shot,radius=p.n===1?(hardShot?12+(p.diveTime>0?2:0):22):g.pass?.to===p.id?18:12;
        if(d<radius&&z<=(p.n===1?KEEPER_REACH:HEAD_REACH)&&!(p.cool>0&&p.team===b.last))candidates.push({p,t,z});}
      candidates.sort((a,c)=>a.t-c.t);if(candidates.length){const {p,t,z}=candidates[0],impactX=oldX+t*vx,impactY=oldY+t*vy,incoming=Math.hypot(b.vx,b.vy),hardShot=!!b.shot;
        if(hardShot&&!(p.n===1&&incoming<215&&p.diveTime<=0)){
          const [nx,ny]=unit(impactX-p.x,impactY-p.y),parry=p.n===1?.52:.38;
          b.owner=null;b.x=impactX+nx*3;b.y=impactY+ny*3;b.z=z;b.vz=Math.abs(b.vz)*.3+12;b.vx=b.vx*parry+nx*incoming*.34;b.vy=b.vy*parry+ny*incoming*.34;b.lock=.1;b.last=p.team;b.shot=false;b.offside=null;
          if(p.n===1){if(!p.diveTime){p.motion='block';p.motionTime=.34;}emit(g,'save');}else{p.motion='block';p.motionTime=.34;}
          g.message=p.n===1?'SAVE · LOOSE BALL':'SHOT BLOCKED';
        }else if(p.n!==1&&z>FOOT_REACH)header(g,p,impactX,impactY,z);
        else{if(hardShot)emit(g,'save');receive(g,p,impactX,impactY);}
      }
    }
  }
  if(b.x<0||b.x>W){
    const off=Math.abs(b.y-H/2),z=b.z||0,frame=off<GOAL_HALF+2.5&&z<CROSSBAR+2.5&&(off>GOAL_HALF-1.5||z>CROSSBAR-1);
    if(frame){
      // Off the woodwork: back into play, still live.
      const bar=z>CROSSBAR-1&&off<GOAL_HALF-1.5;b.x=b.x<0?2:W-2;b.vx=-b.vx*.5;b.vy=b.vy*.6+(bar?0:(b.y<H/2?-1:1)*35);b.vz=bar?-Math.abs(b.vz)*.4:b.vz;
      b.lock=.08;b.shot=false;b.offside=null;g.message=bar?'OFF THE BAR':'OFF THE POST';emit(g,'post');
    }else if(off<GOAL_HALF&&z<CROSSBAR){const scorer=b.x>W?0:1;g.score[scorer]++;g.phase='goal';g.pause=2;g.message=`GOAL · ${scorer===0?'CORAL':'SKY'}`;emit(g,'goal',{team:scorer,y:Math.round(b.y),z:Math.round(b.z||0)});emit(g,'whistle',{kind:'goal'});resetPositions(g,1-scorer);}
    else{const defending=b.x<0?0:1,miss=b.shot?(z>=CROSSBAR?'OVER THE BAR':'WIDE'):null;if(miss)emit(g,'miss');
      if(b.last===defending)restart(g,1-defending,b.x<0?18:W-18,b.y<H/2?18:H-18,'CORNER');else restart(g,defending,b.x<0?95:W-95,340,miss||'GOAL KICK');}
  }else if(b.y<0||b.y>H)restart(g,1-b.last,b.x,b.y<0?12:H-12,'THROW IN');
  if(g.aiTick>1.1)g.aiTick=0;
}
