export const W = 1050, H = 680, DURATION = 180, CROSSBAR = 24.4, GOAL_HALF = 36.6;
// Ten simulation units equal one metre on the 105 x 68 metre pitch.
export const PACE = Object.freeze({jog:58,sprint:88,dribble:50,dribbleSprint:72,passMin:155,passMax:245,throughMin:195,throughMax:285,shotMin:220,shotMax:310});
const lerp=(a,b,t)=>a+(b-a)*t;
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
const dist = (a,b) => Math.hypot(a.x-b.x,a.y-b.y);
const unit = (x,y) => {const d=Math.hypot(x,y)||1;return [x/d,y/d];};
const GRAVITY=98,GROUND_DRAG=.48,FOOT_REACH=15,HEAD_REACH=25,KEEPER_REACH=27;
// Air resistance grows with the square of speed, as on a real ball: about 7 m/s^2 at 25 m/s.
const AIR_DRAG=.00115;
const airDistance=(speed,t)=>Math.log1p(AIR_DRAG*speed*t)/AIR_DRAG;
const airTime=(distance,speed)=>Math.expm1(AIR_DRAG*distance)/(AIR_DRAG*speed);
const airSpeed=(distance,t)=>Math.expm1(AIR_DRAG*distance)/(AIR_DRAG*t);
// What a foot can do. A kick never gets extra pace or height to reach its target: from too far out it drops short.
const SHOT_LOFT=.35,LOFT_MAX=290;
// Heading change per second at full spin, so a finesse shot bends a couple of metres over twenty.
const CURL=.32;
// Ground resistance combines a rolling force with speed-dependent drag.
// Use the same distance law for aiming, receiver prediction and ball travel.
const ROLL=10, OFFSET=ROLL/GROUND_DRAG;
const travel=(k,t)=>-Math.expm1(-k*t)/k;
const bend=(spin,t)=>spin*CURL*travel(.42,t);
function rollDistance(speed,t){
  t=Math.min(t,Math.log1p(speed/OFFSET)/GROUND_DRAG);
  return (speed+OFFSET)*travel(GROUND_DRAG,t)-OFFSET*t;
}
function rollSpeed(distance,t){
  return (distance+OFFSET*t)/travel(GROUND_DRAG,t)-OFFSET;
}
export function advanceBall(b,dt){
  // Split the tick exactly at turf contact. Use the midpoint heading for bend.
  while(dt>1e-8){
    if(b.z<=0&&b.vz<=0){
      const speed=Math.hypot(b.vx,b.vy),stopT=Math.log1p(speed/OFFSET)/GROUND_DRAG,t=Math.min(dt,stopT);
      if(t>1e-8){
        const spin=speed>28?(b.spin||0):0,arc=spin*CURL*travel(2.4,t);
        const c=Math.cos(arc/2),s=Math.sin(arc/2),scale=rollDistance(speed,t)/(speed||1);
        const rx=b.vx*c-b.vy*s,ry=b.vx*s+b.vy*c;
        b.x+=rx*scale;b.y+=ry*scale;
        const slow=Math.max(0,(speed+OFFSET)*Math.exp(-GROUND_DRAG*t)-OFFSET)/(speed||1);
        b.vx=(rx*c-ry*s)*slow;b.vy=(rx*s+ry*c)*slow;
        b.spin=speed*slow>28?spin*Math.exp(-2.4*t):0;
      }else{
        b.vx=b.vy=b.spin=0;
      }
      b.z=b.vz=0;return;
    }
    const land=(b.vz+Math.sqrt(b.vz*b.vz+2*GRAVITY*b.z))/GRAVITY;
    const t=Math.min(land,dt),arc=bend(b.spin||0,t),speed=Math.hypot(b.vx,b.vy);
    const c=Math.cos(arc/2),s=Math.sin(arc/2),vx=b.vx*c-b.vy*s,vy=b.vx*s+b.vy*c;
    const reach=airDistance(speed,t)/(speed||1),slow=1/(1+AIR_DRAG*speed*t);
    b.x+=vx*reach;b.y+=vy*reach;
    b.vx=(vx*c-vy*s)*slow;b.vy=(vx*s+vy*c)*slow;
    b.spin=(b.spin||0)*Math.exp(-.42*t);
    b.z=Math.max(0,b.z+b.vz*t-GRAVITY*t*t/2);b.vz-=GRAVITY*t;dt-=t;
    if(t===land){
      b.z=0;b.vz=b.vz<-18?-b.vz*.43:0;
      b.vx*=.83;b.vy*=.83;b.spin*=.35;
    }
  }
}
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
const SURNAMES = [
  ['MARLOW', 'DUARTE', 'KESSLER', 'ADEBAYO', 'VIDAL', 'HOLM', 'OKORO', 'FONTAINE', 'BRANDT', 'SILVA', 'RENNER'],
  ['ASHBY', 'MORENO', 'LINDQVIST', 'OSEI', 'CALVO', 'HARTMANN', 'DIALLO', 'PRICE', 'NAKAMURA', 'FERRO', 'QUINN']
];

export function createGame(options = {}) {
  const duration = clamp(Math.round(Number(options?.duration) || DURATION), 60, 900);
  const difficulty = SKILL[options?.difficulty] ? options.difficulty : 'normal';
  const g = {
    players: [],
    ball: { x: 525, y: 340, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, owner: null, lock: 0, last: 0, lastPlayer: -1, shot: false, finesse: false },
    selected: [9, 20],
    score: [0, 0],
    clock: duration,
    duration,
    difficulty,
    events: [],
    eventSeq: 0,
    phase: 'kickoff',
    pause: 1.1,
    message: 'KICKOFF',
    kickTeam: 0,
    bot: [false, false],
    aiTick: 0,
    pass: null,
    setPiece: null,
    press: [-1, -1],
    pressHold: [0, 0],
    switchLock: [0, 0],
    autoSwitchGrace: [0, 0],
    lastFoul: null,
    stats: { possTime: [0, 0], shots: [0, 0], onTarget: [0, 0], passes: [0, 0], tackles: [0, 0], fouls: [0, 0], yellows: [0, 0], reds: [0, 0] }
  };
  for (let t = 0; t < 2; t++) {
    formation.forEach(([x, y], n) => g.players.push({
      id: t * 11 + n, team: t, n: n + 1, role: roles[n], name: SURNAMES[t][n],
      x: t ? W - x : x, y, homeX: t ? W - x : x, homeY: y,
      vx: 0, vy: 0, fx: t ? -1 : 1, fy: 0,
      stamina: 1, exhausted: false,
      cool: 0, tackleCool: 0, skillCool: 0, controlTime: 0,
      motion: null, motionTime: 0, kickFoot: null, kickSpin: 0, diveTime: 0, diveDelay: 0, diveDir: 0, diveY: H / 2,
      planTime: 0, runTime: 0, runX: 0, runY: 0,
      keeperHold: 0, possessionTime: 0, decisionTime: 0, challengeTime: 0,
      touchPhase: 0, buffer: null,
      intent: 'shape',
      pace: traits[n][0], control: traits[n][1], awareness: traits[n][2],
      fouls: 0, yellows: 0, booked: false, sentOff: false
    }));
  }
  resetPositions(g, 0);
  return g;
}

function resetPositions(g, team) {
  for (const p of g.players) {
    p.x = p.homeX; p.y = p.homeY; p.vx = p.vy = 0;
    p.fx = p.team ? -1 : 1; p.fy = 0;
    p.cool = 0; p.tackleCool = 0; p.skillCool = 0; p.challengeTime = 0;
    p.controlTime = 0; p.buffer = null;
    p.duel=false;p.lunge=p.dispossessed=p.touchPhase=0;
    p.motion = null; p.motionTime = 0; p.kickFoot = null; p.kickSpin = 0; p.planTime = 0; p.runTime = 0;
    p.keeperHold = 0; p.possessionTime = 0; p.decisionTime = 0; p.diveTime = 0;
  }
  const k = g.players.find(p => p.team === team && !p.sentOff && p.n >= 10) || nearest(g, team, W / 2, H / 2) || g.players[team * 11 + 9];
  k.x = team ? 540 : 510; k.y = 340;
  const other = g.players.find(p=>p.team===team&&!p.sentOff&&p.n===11&&p!==k) || g.players.find(p => p.team === team && !p.sentOff && p.id !== k.id && p.n !== 1) || k;
  if (other !== k) { other.x = team ? 600 : 450; other.y = 400; }
  for (const p of g.players) {
    if (p.team !== team) p.x = p.team ? Math.max(p.x, 570) : Math.min(p.x, 480);
  }
  const oppSel = g.players.find(p => p.team === 1 - team && !p.sentOff && p.n >= 10) || nearest(g, 1 - team, W / 2, H / 2) || g.players[(1 - team) * 11 + 9];
  g.selected = [9, 20];
  g.selected[team] = k.id;
  g.selected[1 - team] = oppSel.id;
  g.ball = { x: k.x + (team ? -10 : 10), y: k.y, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, owner: k.id, lock: 0, last: team, lastPlayer: k.id, shot: false, finesse: false };
  g.referee={id:22,n:0,role:'REF',x:W/2-45,y:H/2-88,fx:0,fy:1,vx:0,vy:0,signalTime:0};
  g.kickTeam = team;
  g.pass = null; g.setPiece = null;
  g.press = [-1, -1]; g.pressHold = [0, 0];
  g.switchLock = [0, 0]; g.autoSwitchGrace = [0, 0];
}

function nearest(g, team, x, y, exclude = -1, keeper = false) {
  let best = null, bestD = Infinity;
  for (const p of g.players) {
    if (p.sentOff || p.team !== team || p.id === exclude || (!keeper && p.n === 1)) continue;
    const d = Math.hypot(p.x - x, p.y - y);
    if (d < bestD) { bestD = d; best = p; }
  }
  return best;
}

function switchScore(g, team, p, predX, predY, owner, ownGoalX) {
  const b = g.ball;
  const dBall = Math.hypot(p.x - predX, p.y - predY);
  const interceptTime = dBall / (58 + (p.pace ?? 0.9) * 16);
  const isGoalSide = team ? (p.x >= predX - 18) : (p.x <= predX + 18);
  const goalSideBonus = isGoalSide ? -46 : 52;
  const closing = ((predX - p.x) * p.vx + (predY - p.y) * p.vy) > 0 ? -14 : 0;
  const behindCarrier = owner && owner.team !== team && (team ? p.x < owner.x - 14 : p.x > owner.x + 14) ? 38 : 0;
  const passIntercept = g.pass && g.pass.team !== team && g.pass.lob ? Math.hypot(p.x - g.pass.x, p.y - g.pass.y) * 0.25 : 0;
  return dBall + interceptTime * 10 + goalSideBonus + closing + behindCarrier + passIntercept + Math.abs(p.x - ownGoalX) * 0.03 + (Math.hypot(b.x - p.x, b.y - p.y) < 30 ? -8 : 0);
}

export function bestDefenderForSwitch(g, team, excludeId = -1, dirX = 0, dirY = 0) {
  const b = g.ball, ownGoalX = team ? W : 0, cur = g.players[g.selected[team]], owner = g.players[b.owner];
  const hasDir = Number.isFinite(dirX) && Number.isFinite(dirY) && Math.hypot(dirX, dirY) > 0.35;
  const [ux, uy] = hasDir ? unit(dirX, dirY) : [0, 0];
  const lookAhead = g.pass?.lob ? 0.45 : 0.26;
  const predX = clamp(g.pass?.lob && g.pass.team !== team ? lerp(b.x, g.pass.x, 0.5) : b.x + (b.vx || 0) * lookAhead, 20, W - 20);
  const predY = clamp(g.pass?.lob && g.pass.team !== team ? lerp(b.y, g.pass.y, 0.5) : b.y + (b.vy || 0) * lookAhead, 20, H - 20);

  let best = null, bestScore = Infinity;
  for (const p of g.players) {
    if (p.sentOff || p.team !== team || p.n === 1 || p.id === excludeId) continue;
    if (hasDir && cur) {
      const vx = p.x - cur.x, vy = p.y - cur.y, dCur = Math.hypot(vx, vy);
      if (dCur < 12) continue;
      const dot = (vx * ux + vy * uy) / dCur;
      if (dot < 0.35) continue;
      const score = dCur * (1.45 - dot) + Math.hypot(p.x - predX, p.y - predY) * 0.18;
      if (score < bestScore) { bestScore = score; best = p; }
    } else {
      const score = switchScore(g, team, p, predX, predY, owner, ownGoalX);
      if (score < bestScore) { bestScore = score; best = p; }
    }
  }
  return best;
}

export function switchPlayer(g, team, dirX = 0, dirY = 0) {
  if (![0, 1].includes(team) || g.phase === 'ended') return;
  const owner = g.players[g.ball.owner];
  if (owner?.team === team) { g.selected[team] = owner.id; return; }
  const next = bestDefenderForSwitch(g, team, g.selected[team], dirX, dirY) || bestDefenderForSwitch(g, team, g.selected[team]);
  if (next) {
    g.selected[team] = next.id;
    (g.switchLock ??= [0, 0])[team] = 0.55;
  }
}

export function findPassTarget(g, p, kind, aimX, aimY, power = 0.35, flagged = new Set(g.ball.directRestart?[]:offsideIds(g,p.team,p))) {
  const team = p.team, sign = team ? -1 : 1, attackX = team ? 0 : W;
  let dx = aimX, dy = aimY;
  if (Math.hypot(dx, dy) < 0.12) { dx = p.fx; dy = p.fy; }
  [dx, dy] = unit(dx, dy);
  const desiredDist = kind === 'lob' ? 140 + power * 330 : kind === 'through' ? 110 + power * 260 : 42 + power * 215;
  const maxRange = kind === 'lob' ? 310 + power * 370 : kind === 'through' ? 240 + power * 240 : 185 + power * 285;
  const hardRange = kind === 'lob' ? 680 : 490;

  const candidates = [];
  for (const q of g.players) {
    if (q.sentOff || q.team !== team || q.id === p.id || q.n === 1) continue;
    const future = { x: q.x + q.vx * 0.22, y: q.y + q.vy * 0.22 };
    const d = dist(p, future);
    if (d < 18 || d > hardRange) continue;
    const dot = ((future.x - p.x) * dx + (future.y - p.y) * dy) / d;
    if (kind === 'lob' && d < 80) continue;
    const coneBonus = dot > 0.82 ? 240 : dot > 0.55 ? 120 : 0;
    const overBudget = Math.max(0, d - maxRange);
    const distFit = -Math.abs(d - desiredDist) * (power < 0.45 ? 1.1 : 0.7) - overBudget * 2.3;
    const forwardSpeed = sign * q.vx;
    const runBonus = /run|overlap/.test(q.intent || '') ? 65 : 0;
    const supportBonus = kind === 'pass' && /option|diagonal/.test(q.intent || '') ? 42 : 0;
    const boxBonus = kind === 'lob' && Math.abs(q.x - attackX) < 220 && Math.abs(q.y - H / 2) < 180 ? 115 : 0;
    const off = flagged.has(q.id), offPen = off ? 520 : 0;
    const rank = dot * 470 + coneBonus + distFit + passSpace(g, p, future) * 0.85 - laneRisk(g, p, future) +
                 (kind === 'through' ? Math.max(0, forwardSpeed) * 1.35 + runBonus : 0) + supportBonus + boxBonus - offPen;
    candidates.push({ q, d, dot, rank, off });
  }
  candidates.sort((a, b) => b.rank - a.rank);
  const inCone = c => c.dot > 0.35;
  const pool = candidates.some(c => inCone(c) && !c.off && c.d <= maxRange * 1.35) ? candidates.filter(c => !c.off) : candidates;
  return (pool.find(c => inCone(c) && c.d <= maxRange * 1.15) || pool.find(inCone) || pool[0])?.q || null;
}

function computeShotSpin(g, p, origin, goalY, power, modifier) {
  const team = p.team, sign = team ? -1 : 1;
  const flankDist = Math.abs(origin.y - H / 2);
  const flank = clamp((flankDist - 35) / 145, 0, 1);
  const aimY = clamp((goalY - H / 2) / 31, -1, 1);
  if (modifier) {
    if (flankDist > 25) {
      const inward = -sign * Math.sign(H / 2 - origin.y);
      const nearPull = aimY * (H / 2 - origin.y) < -0.45;
      return (nearPull ? -inward : inward) * (0.64 + power * 0.28);
    }
    const keeper = g.players[(1 - team) * 11];
    const side = Math.abs(aimY) > 0.12 ? Math.sign(aimY) : ((keeper?.y ?? H / 2) < H / 2 ? 1 : -1);
    return -sign * side * (0.62 + power * 0.26);
  }
  if (power >= 0.94) return 0;
  if (flankDist > 35) {
    const inward = -sign * Math.sign(H / 2 - origin.y);
    const nearPull = aimY * (H / 2 - origin.y) < -0.35;
    return (nearPull ? -inward : inward) * (0.24 + flank * 0.26) * (1 - 0.45 * power);
  }
  return sign * aimY * 0.34 * (1 - power);
}

function solveShotLaunch(origin, goalTarget, power, spin, height) {
  const chordDx = goalTarget.x - origin.x, chordDy = goalTarget.y - origin.y;
  const d = Math.max(10, Math.hypot(chordDx, chordDy));
  let speed = power, vz = 0, flight = 0, deflect = 0;
  for (let iter = 0; iter < 4; iter++) {
    flight = airTime(d, speed);
    const loft = Math.min(SHOT_LOFT, Math.atan2((height + GRAVITY * flight * flight / 2) / flight, speed));
    speed = power * Math.cos(loft); vz = power * Math.sin(loft);
    const sim = { x: 0, y: 0, z: 0.5, vx: speed, vy: 0, vz, spin };
    advanceBall(sim, flight);
    deflect = Math.atan2(sim.y, sim.x);
  }
  const landing = (vz + Math.sqrt(vz * vz + GRAVITY)) / GRAVITY, reaches = landing >= flight;
  flight = Math.min(flight, landing);
  const launchAngle = Math.atan2(chordDy, chordDx) - deflect;
  const dx = Math.cos(launchAngle), dy = Math.sin(launchAngle);
  const check = { x: origin.x, y: origin.y, z: 0.5, vx: dx * speed, vy: dy * speed, vz, spin };
  advanceBall(check, flight);
  return { dx, dy, speed, vz, flight, reaches, endY: check.y, endZ: check.z };
}

function computeShotParams(g, p, origin, aimY, power, modifier) {
  const team = p.team, goalX = team ? 0 : W;
  let effectiveAimY = clamp(aimY, -1, 1);
  if (modifier && Math.abs(effectiveAimY) < 0.12) {
    if (Math.abs(origin.y - H / 2) > 25) effectiveAimY = Math.sign(H / 2 - origin.y) * 0.78;
    else {
      const keeper = g.players[(1 - team) * 11];
      effectiveAimY = (keeper?.y ?? H / 2) < H / 2 ? 0.78 : -0.78;
    }
  }
  const goalY = H / 2 + effectiveAimY * 31;
  const struck = (PACE.shotMin + power * (PACE.shotMax - PACE.shotMin)) * (modifier ? 0.92 : 1);
  const spin = computeShotSpin(g, p, origin, goalY, power, modifier);
  const height = modifier
    ? clamp(3.5 + power * 13.5 + Math.max(0, power - 0.92) * 85 + (noise(elapsed(g), p.id) - 0.5) * 4 * (1.5 - skill(g, team)), 2, 32)
    : clamp(3 + power * 13 + Math.max(0, power - 0.85) * 110 + (noise(elapsed(g), p.id) - 0.5) * 6 * (1.6 - skill(g, team)), 1, 60);
  return { ...solveShotLaunch(origin, { x: goalX, y: goalY }, struck, spin, height), spin };
}

export function shotPreview(g, p, aimY = 0, power = 0.65, modifier = false) {
  if (!p) return null;
  power = clamp(Number(power) || 0.65, 0.2, 1);
  const b = g.ball;
  const origin = dist(b, p) <= 20 ? { x: b.x, y: b.y } : { x: p.x + p.fx * 6, y: p.y + p.fy * 6 };
  let sim, flight;
  if (g.phase === 'setpiece' && g.setPiece?.kind === 'penalty') {
    const team = p.team, sign = team ? -1 : 1, goalX = team ? 0 : W;
    const aimOffset = clamp(g.setPiece.aimY || aimY, -1, 1) * 32;
    const [dx, dy] = unit(goalX - origin.x, (H / 2 + aimOffset) - origin.y);
    const spd = lerp(245, 340, power), d = Math.hypot(goalX - origin.x, (H / 2 + aimOffset) - origin.y);
    flight = airTime(d, spd);
    const targetH = power < 0.3 ? 3 : power <= 0.9 ? 4 + ((power - 0.3) / 0.6) * 18 : 23 + (power - 0.9) * 95;
    const spin = modifier ? -sign * Math.sign(aimOffset || 1) * 0.45 : 0;
    sim = { x: origin.x, y: origin.y, z: 0.5, vx: dx * spd, vy: dy * spd, vz: (targetH + GRAVITY * flight * flight / 2) / flight, spin };
  } else {
    const params = computeShotParams(g, p, origin, aimY, power, modifier);
    flight = params.flight;
    sim = { x: origin.x, y: origin.y, z: 0.5, vx: params.dx * params.speed, vy: params.dy * params.speed, vz: params.vz, spin: params.spin };
  }
  const points = [{ x: sim.x, y: sim.y, z: sim.z }];
  const steps = 6, dt = flight / steps;
  for (let i = 0; i < steps; i++) {
    advanceBall(sim, dt);
    points.push({ x: sim.x, y: sim.y, z: sim.z });
  }
  return { origin, points, spin: sim.spin, finesse: !!modifier };
}

function chooseKickFoot(p, dx, dy, spin) {
  if (Math.abs(spin) > 0.16) return spin < 0 ? 'R' : 'L';
  const cross = p.fx * dy - p.fy * dx;
  if (Math.abs(cross) > 0.15) return cross < 0 ? 'R' : 'L';
  return (p.id % 2 === 0) ? 'R' : 'L';
}

export function action(g,team,kind,aimX=0,aimY=0,power=.55,modifier=false) {
  if(![0,1].includes(team)||![aimX,aimY,power].every(Number.isFinite))return false;
  power=clamp(power,.15,1);
  if(g.phase==='setpiece'){
    if(g.setPiece?.team!==team||!['pass','through','lob','shoot'].includes(kind))return false;
    return executeSetPiece(g,kind,aimX,aimY,power,modifier);
  }
  // A penalty is taken by the selected kicker once the referee allows it.
  const penalty=g.phase==='penalty'&&kind==='shoot'&&g.pause<=0&&g.penalty?.team===team;
  if(g.phase!=='playing'&&!penalty)return false;
  const p=g.players[g.selected[team]], b=g.ball;
  if(!p||p.sentOff)return false;
  if(kind==='switch'){switchPlayer(g,team,aimX,aimY);return true;}
  // A second tap just before a teammate receives the ball can play it first time.
  // Attach the request to this pass only, so an interception cancels it.
  if(b.owner===null&&g.pass?.team===team&&['pass','through','lob','shoot'].includes(kind)){
    const target=g.players[g.pass.to];
    if(!target||dist(target,b)>Math.hypot(b.vx,b.vy)*.27+14||b.z>FOOT_REACH)return false;
    g.pass.queue={kind,aimX,aimY,power,modifier,ttl:.32};return true;
  }
  if(p.cool>0)return false;
  if (kind === 'skill' && b.owner === p.id) {
    if (p.skillCool > 0 || p.stamina < .08) return false;
    p.skillCool = 0.95; p.motion = 'feint'; p.motionTime = 0.34;
    let dx = aimX, dy = aimY;
    if (Math.hypot(dx, dy) < 0.1) { dx = p.fx; dy = p.fy; }
    [dx, dy] = unit(dx, dy);
    p.fx = dx; p.fy = dy;
    p.vx = dx * PACE.dribbleSprint * 1.12; p.vy = dy * PACE.dribbleSprint * 1.12;
    p.stamina = Math.max(0, p.stamina - 0.08);
    emit(g, 'feint', { x: p.x, y: p.y });
    return true;
  }

  if(kind==='tackle'||kind==='slide') {
    if(p.tackleCool>0||g.players[b.owner]?.team===team)return false;
    challenge(g,p,false,kind==='slide',aimX,aimY);
    return true;
  }
  if(b.owner!==p.id)return false;
  if(!['pass','through','shoot','lob'].includes(kind))return false;
  // A tap during a first touch is retained and released when the feet are set.
  if(p.controlTime>0){p.buffer={kind,aimX,aimY,power,modifier};return true;}
  let dx=aimX,dy=aimY;if(Math.hypot(dx,dy)<.1){dx=p.fx;dy=p.fy;}
  [dx,dy]=unit(dx,dy);
  let speed=0,vz=0,kickPower=.35,spin=0;
  // Strike from the actual contact point, including on cutbacks and penalties.
  const origin=dist(b,p)<=20?b:{x:p.x+dx*6,y:p.y+dy*6};
  // Pass assistance prefers onside receivers; an offside one is only chosen deliberately.
  const flagged=new Set(kind==='shoot'||b.directRestart?[]:offsideIds(g,team,p));
  if(kind==='pass'||kind==='through'){
    const sign=team?-1:1;
    const target=findPassTarget(g,p,kind,dx,dy,power,flagged);if(!target)return false;
    const baseDistance=dist(p,target),nearbyDefenders=g.players.filter(q=>!q.sentOff&&q.team!==team).sort((a,c)=>dist(a,target)-dist(c,target)),space=nearbyDefenders[0]?clamp(dist(nearbyDefenders[0],target),0,120):120;
    const lead=kind==='through'?clamp(20+power*30+baseDistance*.16+space*.14,42,104):0;
    const arrival=(kind==='through'?clamp(.65+baseDistance/300,.8,1.72):clamp(.48+baseDistance/255,.66,1.58))*(1.14-power*.3);
    const leadTime=kind==='through'?Math.min(.35,arrival*.3):Math.min(.52,arrival*.48);
    let tx=target.x+target.vx*leadTime+sign*lead,ty=target.y+target.vy*leadTime;
    if(kind==='through'){
      // Cap the run at what a receiver can cover before a driven ball passes.
      const runway=clamp(baseDistance*.32+Math.max(0,sign*target.vx)*.4,30,115);
      const fraction=Math.min(1,runway/(dist(target,{x:tx,y:ty})||1));
      tx=target.x+(tx-target.x)*fraction;ty=target.y+(ty-target.y)*fraction;
    }
    // Fast, blind changes of direction lose a little precision without turning
    // ordinary passes into dice rolls.
    const bodyAlignment=clamp(p.fx*dx+p.fy*dy,-1,1),error=(1-bodyAlignment)*Math.hypot(p.vx,p.vy)*.035;
    ty+=Math.sin(p.id*2.17+elapsed(g)*.7)*error;
    tx=clamp(tx,15,W-15);ty=clamp(ty,15,H-15);
    [dx,dy]=unit(tx-origin.x,ty-origin.y);
    const kickDistance=dist(origin,{x:tx,y:ty}),required=rollSpeed(kickDistance,arrival);
    // Leave enough speed for a positive first touch even at long range.
    const floor=rollSpeed(kickDistance,clamp(kickDistance/145,.45,2.6));
    speed=kind==='through'?clamp(Math.max(required,floor),PACE.throughMin,PACE.throughMax)
      :clamp(Math.max(required,floor),Math.min(PACE.passMin,92+kickDistance*.55),PACE.passMax);
    g.pass={team,from:p.id,to:target.id,x:clamp(tx,15,W-15),y:clamp(ty,15,H-15),through:kind==='through',time:clamp(dist(p,target)/speed*2+1.2,2,5)};
    p.runTime=3.6;p.runX=clamp(p.x+(team?-100:100),40,W-40);p.runY=clamp(p.y+(p.y<H/2?-38:38),45,H-45);p.planTime=0;
    g.message=kind==='through'?'THROUGH BALL':'PASS';kickPower=.25+speed/900;
  }else if(kind==='lob'){
    // Lofted pass or cross: chooses longer, wider and box targets, then flies
    // over the defence. From a wide final-third position into the box it is a
    // cross that arrives at head height.
    const sign=team?-1:1,attackX=team?0:W;
    const target=findPassTarget(g,p,kind,dx,dy,power,flagged);if(!target)return false;
    const cross=Math.abs(p.y-H/2)>140&&Math.abs(p.x-attackX)<400&&Math.abs(target.x-attackX)<210&&Math.abs(target.y-H/2)<175;
    const T=clamp(.85+dist(p,target)/(cross?470:260)+(.55-power)*.16,1,3);
    let tx=target.x+target.vx*T*.6+(cross?sign*14:sign*Math.max(0,sign*target.vx)*.3),ty=target.y+target.vy*T*.6;
    const bodyAlignment=clamp(p.fx*dx+p.fy*dy,-1,1),error=(1-bodyAlignment)*Math.hypot(p.vx,p.vy)*.06+(1-(p.control??.86))*25;
    tx+=Math.cos(p.id*1.3+elapsed(g)*.9)*error*.5;ty+=Math.sin(p.id*2.17+elapsed(g)*.7)*error;
    tx=clamp(tx,20,W-20);ty=clamp(ty,20,H-20);[dx,dy]=unit(tx-origin.x,ty-origin.y);
    vz=((cross?17:4)+GRAVITY*T*T/2)/T;
    speed=Math.min(airSpeed(Math.hypot(tx-origin.x,ty-origin.y),T),Math.sqrt(LOFT_MAX**2-vz*vz));
    if(cross){
      spin=(p.y<H/2?1:-1)*sign*.24;
      const wind=-bend(spin,T)*.52;
      [dx,dy]=[dx*Math.cos(wind)-dy*Math.sin(wind),dx*Math.sin(wind)+dy*Math.cos(wind)];
    }
    g.pass={team,from:p.id,to:target.id,x:tx,y:ty,through:false,lob:true,cross,time:T+1.6};
    p.runTime=3.6;p.runX=clamp(p.x+sign*90,40,W-40);p.runY=clamp(p.y+(p.y<H/2?38:-38),45,H-45);p.planTime=0;
    g.message=cross?'CROSS':'LOFTED PASS';kickPower=.45;
  }else if(kind==='shoot'){
    g.pass=null;
    power=clamp(Number(power)||.65,.2,1);
    // Shooting is goal-relative: solve exact curved trajectory onto the aimed goal target.
    const params=computeShotParams(g,p,origin,aimY,power,modifier);
    dx=params.dx;dy=params.dy;speed=params.speed;spin=params.spin;vz=params.vz;
    g.message=modifier?'FINESSE SHOT':Math.abs(spin)>=.2?'CURLED SHOT':'SHOT';
    kickPower=.55+power*.45;
    if(g.stats){g.stats.shots[team]++;if(params.reaches&&Math.abs(params.endY-H/2)<GOAL_HALF&&params.endZ<CROSSBAR)g.stats.onTarget[team]++;}
    if(penalty)startPenaltyKick(g,team);
  }else return false;
  if(g.pass){
    if(!g.bot[team])g.selected[team]=g.pass.to;
    if(g.stats)g.stats.passes[team]++;
  }
  const foot=chooseKickFoot(p,dx,dy,spin);
  b.directRestart=false;
  b.owner=null;b.x=origin.x;b.y=origin.y;b.spin=spin;b.z=0;b.vx=dx*speed;b.vy=dy*speed;b.vz=vz;b.lock=.018;b.last=team;b.lastPlayer=p.id;b.control=0;b.shot=kind==='shoot';b.finesse=kind==='shoot'&&!!modifier;p.cool=.28;
  // Attackers beyond the second-last defender when the ball is played are offside if they play it.
  b.offside=kind==='shoot'?null:[...flagged];
  p.fx=dx;p.fy=dy;p.motion=kind==='lob'?'lob':'kick';p.motionTime=kind==='lob'?.38:.32;p.kickFoot=foot;p.kickSpin=spin;
  emit(g,'kick',{power:Math.round(kickPower*100)/100,x:origin.x,y:origin.y,shot:kind==='shoot',finesse:b.finesse,spin:Math.round(spin*100)/100,foot});
  return true;
}
function turn(p,x,y,dt,rate=7){
  if(Math.hypot(x,y)<.01)return;
  const current=Math.atan2(p.fy,p.fx),target=Math.atan2(y,x),difference=Math.atan2(Math.sin(target-current),Math.cos(target-current));
  const angle=current+clamp(difference,-rate*dt,rate*dt);p.fx=Math.cos(angle);p.fy=Math.sin(angle);
}
function locomotion(p,vx,vy,dt,human=false,carrying=false){
  if(p.motion==='slide'&&p.motionTime>0){
    p.vx*=Math.exp(-3.4*dt);p.vy*=Math.exp(-3.4*dt);
    p.x=clamp(p.x+p.vx*dt,9,W-9);p.y=clamp(p.y+p.vy*dt,9,H-9);return;
  }
  const dx=vx-p.vx,dy=vy-p.vy,d=Math.hypot(dx,dy),braking=vx*p.vx+vy*p.vy<0||Math.hypot(vx,vy)<Math.hypot(p.vx,p.vy);
  const current=Math.hypot(p.vx,p.vy),ratio=clamp(current/(carrying?PACE.dribbleSprint:PACE.sprint),0,1);
  const acceleration=p.duel?380:braking?(human?340:190):(human?(carrying?270-ratio*100:285-ratio*105):145-ratio*45),amount=Math.min(1,acceleration*dt/(d||1));
  p.vx+=dx*amount;p.vy+=dy*amount;
  if(Math.hypot(vx,vy)<.1&&Math.hypot(p.vx,p.vy)<2)p.vx=p.vy=0;
  const x=p.x+p.vx*dt,y=p.y+p.vy*dt;p.x=clamp(x,9,W-9);p.y=clamp(y,9,H-9);
  if(p.x!==x)p.vx=0;if(p.y!==y)p.vy=0;
  if(!p.duel&&Math.hypot(p.vx,p.vy)>5){const rate=human?(carrying?10-ratio*4:11-ratio*3):5-ratio*1.6;turn(p,p.vx,p.vy,dt,rate);}
}
// True when p is behind the carrier, i.e. a challenge would go through the player.
function fromBehind(p,owner){const [ox,oy]=unit(p.x-owner.x,p.y-owner.y);return owner.fx*ox+owner.fy*oy<-.55;}
function challenge(g,p,followThrough=false,slide=false,aimX=0,aimY=0){
  const b=g.ball,owner=g.players[b.owner];
  if(!followThrough){
    if(slide){
      const [dx,dy]=Math.hypot(aimX,aimY)>.15?unit(aimX,aimY):unit(b.x-p.x,b.y-p.y);
      p.fx=dx;p.fy=dy;p.vx=dx*92;p.vy=dy*92;p.stamina=Math.max(0,p.stamina-.12);
      p.tackleCool=1.15;p.cool=.42;p.motion='slide';p.motionTime=.52;p.challengeTime=0;
      emit(g,'tackle',{slide:true,x:p.x,y:p.y});
      emit(g,'turf',{x:p.x,y:p.y,count:10,dirX:dx,dirY:dy});
    }else{
      p.tackleCool=.85;p.cool=.16;p.motion='tackle';p.motionTime=.4;p.challengeTime=0;emit(g,'tackle',{x:p.x,y:p.y});
    }
    // Keep the foot live for the extension, then commit to the recovery.
    p.lunge=slide ? .28 : owner&&owner.team!==p.team ? .16 : 0;
  }
  if(owner?.team===p.team)return;
  const [dx,dy]=unit(b.x-p.x,b.y-p.y),reach=dist(p,b)<=(slide?25:19)&&dx*p.fx+dy*p.fy>=-.15;
  // Late reckless slide right after a pass/shot can still clip the kicker.
  const passer=!owner&&b.last!==p.team&&b.lastPlayer>=0?g.players[b.lastPlayer]:null;
  const recentVictim=slide&&passer&&(b.lock>0||(passer.cool||0)>.12)?passer:null;
  if(recentVictim&&!recentVictim.sentOff&&dist(p,recentVictim)<21){
    const [vdx,vdy]=unit(recentVictim.x-p.x,recentVictim.y-p.y);
    if(vdx*p.fx+vdy*p.fy>.15&&(!reach||fromBehind(p,recentVictim))){p.lunge=0;foul(g,p,recentVictim,true,fromBehind(p,recentVictim));return;}
  }
  if(b.lock>0||(!owner&&!slide)||b.z>5)return;
  // Going through the carrier (from behind, or into the body without reaching the ball) is a foul.
  if(owner&&dist(p,owner)<(slide?23:17)&&(fromBehind(p,owner)||!reach)){p.lunge=0;foul(g,p,owner,slide,fromBehind(p,owner));return;}
  // Reach the exposed ball, rather than stealing it through the carrier's body.
  if(!reach||(owner&&fromBehind(p,owner)))return;
  p.lunge=0;
  if(owner&&g.stats)g.stats.tackles[p.team]++;
  if(slide){
    Object.assign(b,{owner:null,vx:dx*105+p.vx*.3,vy:dy*105+p.vy*.3,vz:14,spin:0,lock:.09,last:p.team,lastPlayer:p.id,shot:false,finesse:false,offside:null});
    if(owner){owner.dispossessed=.25;owner.cool=.38;owner.buffer=null;owner.controlTime=0;}
    g.pass=null;g.message='SLIDE TACKLE';
    emit(g,'turf',{x:b.x,y:b.y,count:12,dirX:dx,dirY:dy});
    return;
  }
  // A poke leaves the ball to one side of the carrier's stride.
  const side=Math.sign(dx*(owner.y-b.y)-dy*(owner.x-b.x))||((p.id%2)*2-1);
  const poke=32+Math.min(16,Math.hypot(p.vx,p.vy)*.22);
  b.owner=null;b.vx=dx*poke+dy*side*24+p.vx*.18;b.vy=dy*poke-dx*side*24+p.vy*.18;b.lock=.07;b.last=p.team;b.lastPlayer=p.id;b.control=0;b.shot=false;b.finesse=false;b.offside=null;
  owner.dispossessed=.25;owner.cool=.35;owner.controlTime=0;owner.buffer=null;g.pass=null;g.message='BALL CHALLENGED';
}
function isLastManFoul(g, offender, victim) {
  const goalX = offender.team ? W : 0, vd = Math.abs(victim.x - goalX);
  if (vd > 420) return false;
  return !g.players.some(q => !q.sentOff && q.team === offender.team && q.n !== 1 && q.id !== offender.id && Math.abs(q.x - goalX) < vd - 12);
}

function foul(g, p, owner, isSlide = false, behind = false) {
  p.fouls = (p.fouls || 0) + 1;
  if (g.stats) g.stats.fouls[p.team]++;
  emit(g, 'whistle', { kind: 'foul' });
  signal(g,owner.team);
  if (g.referee) {
    g.referee.x = clamp(owner.x + (owner.x < W / 2 ? 42 : -42), 45, W - 45);
    g.referee.y = clamp(owner.y + (owner.y < H / 2 ? 36 : -36), 45, H - 45);
  }
  const lastMan = isLastManFoul(g, p, owner);
  const straightRed = isSlide && behind && (lastMan || Math.hypot(p.vx, p.vy) > 74);
  const yellowWorthy = !straightRed && ((behind&&Math.hypot(p.vx,p.vy)>40) || (isSlide && behind) || (isSlide && noise(elapsed(g), p.id) < 0.55) || p.fouls >= 2 || lastMan);
  let cardColor = 'none', reason = 'FOUL';

  if (straightRed) {
    p.sentOff = true; p.booked = true;
    if (g.stats) g.stats.reds[p.team]++;
    cardColor = 'red';
    reason = lastMan ? 'DENIAL OF GOALSCORING OPPORTUNITY' : 'SERIOUS FOUL PLAY';
    emit(g, 'card', { team: p.team, color: 'red', name: p.name, number: p.n, offenderId: p.id, victimId: owner.id, x: owner.x, y: owner.y, reason });
  } else if (yellowWorthy) {
    p.yellows = (p.yellows || 0) + 1; p.booked = true;
    if (g.stats) g.stats.yellows[p.team]++;
    if (p.yellows >= 2) {
      p.sentOff = true;
      if (g.stats) g.stats.reds[p.team]++;
      cardColor = 'second-yellow';
      reason = 'SECOND BOOKING · SENT OFF';
      emit(g, 'card', { team: p.team, color: 'second-yellow', name: p.name, number: p.n, offenderId: p.id, victimId: owner.id, x: owner.x, y: owner.y, reason });
    } else {
      cardColor = 'yellow';
      reason = isSlide ? 'RECKLESS SLIDE TACKLE' : 'PERSISTENT FOULING';
      emit(g, 'card', { team: p.team, color: 'yellow', name: p.name, number: p.n, offenderId: p.id, victimId: owner.id, x: owner.x, y: owner.y, reason });
    }
  } else {
    emit(g, 'foul', { team: p.team, name: p.name, number: p.n, offenderId: p.id, victimId: owner.id, x: owner.x, y: owner.y });
  }

  g.lastFoul = { seq: g.eventSeq, offenderId: p.id, victimId: owner.id, x: owner.x, y: owner.y, slide: isSlide, behind, card: cardColor, name: p.name, number: p.n, team: p.team, reason };
  g.referee.card=yellowWorthy||straightRed;
  g.referee.red=!!p.sentOff;
  if(p.sentOff && g.players.filter(q=>!q.sentOff&&q.team===p.team).length<7){
    g.phase='ended';g.message='MATCH ABANDONED';emit(g,'whistle',{kind:'full'});return;
  }
  if (p.sentOff && g.selected[p.team] === p.id) {
    const repl = bestDefenderForSwitch(g, p.team, p.id);
    if (repl) g.selected[p.team] = repl.id;
  }
  if (inBox(p.team, owner.x, owner.y)) {
    setupSetPiece(g, 'penalty', owner.team, owner.team ? 110 : W - 110, H / 2);
  } else {
    setupSetPiece(g, 'freekick', owner.team, clamp(owner.x, 38, W - 38), clamp(owner.y, 32, H - 32));
  }
}

function signal(g,team){
  if(!g.referee)moveReferee(g,0);
  Object.assign(g.referee,{signalTime:1.65,card:false,point:team?-1:1,vx:0,vy:0});
}
function moveReferee(g,dt){
  // A diagonal patrol, offset from the passing lane. Officials never enter the
  // roster or any of the player contact, selection or offside calculations.
  const r=g.referee??={id:22,n:0,role:'REF',x:480,y:252,fx:0,fy:1,vx:0,vy:0,signalTime:0};
  const b=g.ball;
  r.signalTime=Math.max(0,r.signalTime-dt);
  if(r.signalTime){
    r.fx=0;r.fy=1;
  }
  if(g.phase==='playing'&&!r.signalTime){
    const tx=clamp(b.x+(b.last?85:-85),150,W-150);
    const ty=clamp(246+(b.y-340)*.68+(tx-W/2)*.14,75,H-75);
    const v=steeringVelocity(g,r,{x:tx,y:ty},65);
    locomotion(r,v.vx,v.vy,dt);
  }else r.vx=r.vy=0;
  if(!r.signalTime&&Math.hypot(r.vx,r.vy)<20)turn(r,b.x-r.x,b.y-r.y,dt);
}
function offsideLine(g,team){
  // Progress (toward the attacking goal) of the second-last opponent, keeper included.
  const depth=g.players.filter(q=>!q.sentOff&&q.team!==team).map(q=>team?W-q.x:q.x).sort((a,c)=>c-a);
  return depth[1]??W;
}
function offsideIds(g,team,passer){
  const progress=q=>team?W-q.x:q.x,line=Math.max(offsideLine(g,team),progress(g.ball),W/2);
  return g.players.filter(q=>!q.sentOff&&q.team===team&&q.id!==passer.id&&progress(q)>line+3).map(q=>q.id);
}
function offside(g,p){
  signal(g,1-p.team);emit(g,'whistle',{kind:'offside'});
  setupSetPiece(g,'freekick',1-p.team,p.x,p.y);g.message='OFFSIDE';
}
function receive(g,p,x,y){
  const b=g.ball;
  if(b.offside?.includes(p.id)&&b.last===p.team){offside(g,p);return;}
  const incoming=Math.hypot(b.vx-p.vx,b.vy-p.vy),alignment=p.fx*(-b.vx)+p.fy*(-b.vy);
  const touchQuality=p.control??.86,chest=(b.z||0)>9?.09:0,badAngle=alignment<-.25?.04:0;
  p.controlTime=clamp((.07+incoming/2200+badAngle)*(1.16-touchQuality*.24)+chest,.07,.28);
  if(g.pass?.to===p.id&&g.pass.queue?.ttl>0){
    p.buffer=g.pass.queue;p.controlTime=.055;
  }
  p.lunge=0;p.motion='touch';p.motionTime=Math.max(.18,p.controlTime);p.vx*=.86;p.vy*=.86;p.challengeTime=0;p.touchPhase=0;
  b.owner=p.id;b.x=x;b.y=y;b.z=0;b.vz=0;b.spin=0;b.vx*=.28;b.vy*=.28;b.last=p.team;b.lastPlayer=p.id;b.lock=.07;b.control=p.controlTime;b.shot=false;b.finesse=false;b.offside=null;
  g.pass=null;g.selected[p.team]=p.id;emit(g,'touch',{x,y});
}
function header(g,p,x,y,z){
  const b=g.ball;
  if(b.offside?.includes(p.id)&&b.last===p.team){offside(g,p);return;}
  const goalX=p.team?0:W,sign=p.team?-1:1,chance=Math.abs(goalX-x)<220&&Math.abs(y-H/2)<170,t=elapsed(g);
  p.motion='header';p.motionTime=.45;p.challengeTime=0;
  b.owner=null;b.x=x;b.y=y;b.z=z;b.spin=0;b.lock=.12;b.last=p.team;b.lastPlayer=p.id;b.offside=null;b.control=0;b.finesse=false;g.pass=null;g.message='HEADER';emit(g,'header',{x,y});
  let dx,dy,speed,vz;
  if(chance){
    // Head it down toward the side of the goal the keeper is not covering.
    const keeper=g.players[(1-p.team)*11],aimY=H/2+(keeper.y<H/2?1:-1)*(14+noise(t,p.id)*16)+(noise(p.id,t)-.5)*30*(1.4-(p.awareness??.9));
    [dx,dy]=unit(goalX-x,aimY-y);speed=150+(p.awareness??.9)*55;
    const flight=airTime(Math.hypot(goalX-x,aimY-y),speed);vz=(4+noise(t*3,p.id)*10-z+GRAVITY*flight*flight/2)/Math.max(.15,flight);
    b.shot=true;
  }else{
    // Clear it away from goal, or nod it on toward the attack.
    [dx,dy]=unit(sign,(y-H/2)/H*1.4+(noise(t,p.id)-.5)*.8);speed=135;vz=42;b.shot=false;
  }
  b.vx=dx*speed;b.vy=dy*speed;b.vz=vz;p.fx=dx;p.fy=dy;
}
function finishAim(g,p){
  const goalX=p.team?0:W,keeper=g.players[(1-p.team)*11];
  let best=-Infinity,aim=0;
  for(const side of [-.9,-.48,.48,.9]){
    const target={x:goalX,y:H/2+31*side};
    let gap=35;
    for(const q of g.players)if(!q.sentOff&&q.team!==p.team&&q.n!==1)gap=Math.min(gap,laneDistance(q,g.ball,target));
    const score=Math.min(gap,22)*2+Math.abs(keeper.y-target.y)*.55+noise(p.id+side,elapsed(g))*7;
    if(score>best){best=score;aim=side;}
  }
  const pressure=clamp(1-dist(p,nearest(g,1-p.team,p.x,p.y))/65,0,1);
  const error=(1.66-skill(g,p.team))*(.63+pressure*.85);
  return clamp(aim+(noise(elapsed(g),p.id)-.5)*error,-1,1);
}
function keeperDive(g,p){
  // Commit to a dive when a shot is about to cross the line out of reach.
  const b=g.ball;if(!b.shot||b.owner!==null||p.diveTime>0)return;
  const goalX=p.team?W:0;if(p.team?b.vx<=0:b.vx>=0)return;
  const t=(goalX-b.x)/b.vx;if(t<=0||t>.455)return;
  const speed=Math.hypot(b.vx,b.vy),forecast={...b};advanceBall(forecast,airTime(speed*t,speed));
  const {y,z}=forecast,level=skill(g,p.team);
  if(z>CROSSBAR+4||Math.abs(y-H/2)>GOAL_HALF+12||Math.abs(y-p.y)<10)return;
  p.diveY=clamp(y+(noise(elapsed(g),p.id)-.5)*(1.3-level)*24,H/2-GOAL_HALF-6,H/2+GOAL_HALF+6);
  p.diveDir=Math.sign(p.diveY-p.y)||1;p.diveTime=.7;p.diveDelay=.18/level;p.motion='dive';p.motionTime=.8;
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
  for(const q of g.players)if(!q.sentOff&&q.team!==carrier.team){space=Math.min(space,dist(q,target));lane=Math.min(lane,laneDistance(q,carrier,target));}
  return space*.45-Math.max(0,32-lane)*4;
}
// Score where opponents will be when the ball passes them. A runner
// crossing the lane is more dangerous than one already moving away.
function laneRisk(g,p,target){
  const dx=target.x-p.x,dy=target.y-p.y,length=Math.hypot(dx,dy)||1;
  let risk=0;
  for(const q of g.players){
    if(q.sentOff)continue;
    if(q.team===p.team)continue;
    const along=((q.x-p.x)*dx+(q.y-p.y)*dy)/length;
    if(along<3||along>length+12)continue;
    const t=Math.min(.85,along/175);
    const gap=laneDistance({x:q.x+q.vx*t,y:q.y+q.vy*t},p,target);
    risk=Math.max(risk,clamp((17+t*29-gap)*5,0,130));
  }
  return risk;
}
function receivingPoint(g,p){
  const b=g.ball,pass=g.pass,speed=Math.hypot(b.vx,b.vy);
  if(pass?.lob&&((b.z||0)>FOOT_REACH||dist(p,b)>60))return pass;
  if(speed<1)return b;
  // Meet a rolling pass along its path. Don't run back towards a through
  // ball or follow a stale marker after the ball has passed it.
  const along=((p.x-b.x)*b.vx+(p.y-b.y)*b.vy)/speed;
  const distance=pass?.through?Math.max(along,dist(b,pass)*(along>0?1:0)):along;
  const reach=rollDistance(speed,.85);
  const ahead=pass?.through&&along>0?distance:clamp(distance-7,Math.min(5,reach),reach);
  return {x:clamp(b.x+b.vx*ahead/speed,12,W-12),y:clamp(b.y+b.vy*ahead/speed,12,H-12)};
}
function steeringVelocity(g,p,target,speed,avoid=true){
  const d=dist(p,target),desired=Math.min(speed,Math.sqrt(1100*Math.max(0,d-1)),speed*d/38);
  let [dx,dy]=unit(target.x-p.x,target.y-p.y),vx=dx*desired,vy=dy*desired;
  if(avoid)for(const q of g.players){
    if(q.sentOff)continue;
    if(q.id===p.id||q.id===g.ball.owner&&p.intent==='press')continue;
    const px=p.x+p.vx*.16-q.x-q.vx*.16,py=p.y+p.vy*.16-q.y-q.vy*.16,separation=Math.hypot(px,py);
    const radius=q.team===p.team?42:g.ball.owner===p.id?72:30;
    if(separation<radius&&separation>.01){const force=(1-separation/radius)*speed*.9;vx+=px/separation*force;vy+=py/separation*force;}
  }
  const magnitude=Math.hypot(vx,vy);if(magnitude>speed){vx*=speed/magnitude;vy*=speed/magnitude;}
  return {vx,vy};
}
function teamContext(g,team,inputs,dt){
  const sign=team?-1:1,b=g.ball,owner=g.players[b.owner],possession=owner?.team??g.pass?.team;
  const players=g.players.filter(p=>!p.sentOff&&p.team===team&&p.n!==1),selected=g.players[g.selected[team]],input=inputs[team]||{};
  const manual=!g.bot[team],engaged=manual&&dist(selected,b)<95&&Math.hypot(input.x||0,input.y||0)>.15;
  const candidates=players.filter(p=>!manual||p.id!==selected.id);
  const score=p=>dist(p,b)+(p.role==='CB'&&sign*(b.x-W/2)>-80?65:0);
  candidates.sort((a,c)=>score(a)-score(c));
  g.pressHold[team]=Math.max(0,(g.pressHold[team]||0)-dt);
  const previous=candidates.find(p=>p.id===g.press[team]);
  let presser=engaged?selected:candidates[0];
  if(!engaged&&previous&&g.pressHold[team]>0&&score(previous)<score(presser)+75)presser=previous;
  if(presser?.id!==g.press[team]){g.press[team]=presser?.id??-1;g.pressHold[team]=.65;}
  const coverPoint={x:b.x-sign*68,y:clamp(b.y+(H/2-b.y)*.25,45,H-45)};
  const cover=candidates.filter(p=>p.id!==presser?.id).sort((a,c)=>dist(a,coverPoint)-dist(c,coverPoint))[0];
  const progress=p=>team?W-p.x:p.x,ballU=progress(b),marks=new Map(),used=new Set(),support=new Map();let runner=-1;
  if(owner?.team===team){
    const available=players.filter(p=>p.id!==owner.id),ahead=available.filter(p=>progress(p)>progress(owner)+20);
    const runnerPool=(ahead.length?ahead:available).filter(p=>p.n>=6).sort((a,c)=>
      (dist(a,owner)-progress(a)*.08-(a.awareness??.9)*35-(a.n>=10?80:0)-(a.intent==='line-breaking run'?65:0))-
      (dist(c,owner)-progress(c)*.08-(c.awareness??.9)*35-(c.n>=10?80:0)-(c.intent==='line-breaking run'?65:0)));
    runner=runnerPool[0]?.id??-1;
    const pool=available.filter(p=>p.id!==runner).sort((a,c)=>(dist(a,owner)+(a.n<=4?28:0)-( /option|diagonal/.test(a.intent||'')?30:0))-(dist(c,owner)+(c.n<=4?28:0)-(/option|diagonal/.test(c.intent||'')?30:0)));
    const taken=new Set();
    const pickRole=(role,label)=>{const h=pool.find(p=>!taken.has(p.id)&&p.intent===label)||pool.find(p=>!taken.has(p.id));if(h){support.set(h.id,role);taken.add(h.id);}};
    pickRole('wall','wall pass option');
    pickRole('forward','forward diagonal');
    pickRole('recycle','recycle option');
  }
  if(possession!==team){
    const threats=g.players.filter(p=>!p.sentOff&&p.team!==team&&p.n!==1&&p.id!==owner?.id&&progress(p)<670).sort((a,c)=>progress(a)-progress(c));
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
    for(const q of g.players)if(!q.sentOff&&q.team===p.team&&q.id!==p.id)score-=Math.max(0,65-dist(q,target))*.8;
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
    // Narrow the shooting angle along the ball-to-goal bisector.
    const ownDistance=p.team?W-b.x:b.x,depth=clamp(24+ownDistance*.09,22,64);
    const angleWeight=clamp(.3+(1-clamp(ownDistance/320,0,1))*.22,.28,.5);
    target={x:p.team?W-depth:depth,y:clamp(340+(b.y-340)*angleWeight,309,371)};speed=72;
    const sweepFree=!owner||(possession!==p.team&&ownDistance<105&&!g.players.some(d=>!d.sentOff&&d.team===p.team&&d.n!==1&&(p.team?d.x>b.x:d.x<b.x)));
    if(ownDistance<148&&Math.abs(b.y-340)<145&&sweepFree)target={x:clamp(b.x+b.vx*.12,p.team?W-108:20,p.team?W-20:108),y:clamp(b.y+b.vy*.12,210,470)};
    intent='keeper';
  }else if(g.pass?.to===p.id&&b.owner===null){target=receivingPoint(g,p);speed=78;intent='receive';}
  else if(p.id===context.contest&&b.owner===null){target={x:g.pass.x,y:g.pass.y};speed=76;intent='contest';}
  else if(owner?.id===p.id){
    const dGoal=Math.abs((p.team?0:W)-p.x),cutInside=dGoal<290&&Math.abs(p.y-H/2)>115;
    const frontOpp=g.players.filter(q=>!q.sentOff&&q.team!==p.team&&(p.team?q.x<p.x:q.x>p.x)).sort((a,c)=>dist(p,a)-dist(p,c))[0];
    const openAhead=!frontOpp||dist(p,frontOpp)>95;
    target=point(W-45,cutInside?340+(p.y-340)*.32:340+(p.homeY-340)*.2);
    speed=openAhead?PACE.dribbleSprint*.88:PACE.dribble*1.04;
    const opponent=g.players.filter(q=>!q.sentOff&&q.team!==p.team).sort((a,c)=>dist(p,a)-dist(p,c))[0];
    if(opponent&&dist(p,opponent)<90)target.y=clamp(p.y+(p.y>=opponent.y?85:-85),80,H-80);
    intent='carry';
  }else if(possession!==p.team&&p.id===context.presser){
    const dOwn=owner?dist(p,owner):dist(p,b),goalSide=owner&&(p.team?p.x>=owner.x-6:p.x<=owner.x+6);
    if(owner&&goalSide&&dOwn>19&&dOwn<56){
      target={x:clamp(owner.x-sign*21,15,W-15),y:clamp(owner.y+clamp((H/2-owner.y)*.22,-14,14),15,H-15)};speed=62;
    }else{
      target={x:clamp(b.x+(owner?owner.vx:b.vx)*.18-sign*(owner?16:0),15,W-15),y:clamp(b.y+(owner?owner.vy:b.vy)*.18,15,H-15)};speed=68;
    }
    intent='press';
  }else if(possession!==p.team&&p.id===context.cover){
    target={x:clamp(b.x-sign*68,36,W-36),y:clamp(b.y+clamp((H/2-b.y)*.28,-38,38)+lane*26,45,H-45)};speed=55;intent='cover';
  }else if(possession===p.team){
    if(p.runTime>0){target={x:p.runX,y:p.runY};speed=73;intent='pass-and-move';}
    else if(owner&&p.id===context.runner&&ballU>220&&ballU<880){
      const channel=p.homeY<H/2?-1:1;
      target={x:owner.x+sign*clamp(145+Math.max(0,sign*owner.vx),145,205),y:clamp(owner.y+channel*(95+Math.abs(owner.y-H/2)*.15),55,H-55)};
      speed=78;intent='line-breaking run';
    }
    else if(owner&&context.support.has(p.id)){
      const role=context.support.get(p.id),side=p.homeY<owner.y?-1:1;
      if(role==='wall')target={x:owner.x-sign*18,y:owner.y+side*74};
      else if(role==='forward')target={x:owner.x+sign*90,y:owner.y+side*58};
      else target={x:owner.x-sign*115,y:owner.y-side*48};
      target=openPosition(g,p,[target,{x:target.x-sign*24,y:target.y+side*32},{x:target.x+sign*28,y:target.y-side*30}],owner);
      speed=role==='forward'?64:52;intent=role==='wall'?'wall pass option':role==='forward'?'forward diagonal':'recycle option';
    }
    else{
      let u,y=p.homeY;
      const flankCross=ballU>660&&Math.abs(b.y-H/2)>135;
      if(p.n<=5){
        u=clamp(ballU-285,95,650)+(p.role==='CB'?-12:20);y=340+(p.homeY-340)*.94+(b.y-340)*.12;
        if(p.role!=='CB'&&ballU>430&&lane*(b.y-340)>80){u=ballU-30+pulse*105;y=lane<0?55:H-55;intent='overlap';}
      }else if(p.n===6||p.n===9){
        u=clamp(ballU+35+pulse*95,300,W-65);y=lane<0?58:H-58;
        if(flankCross&&lane*(b.y-H/2)<0){u=W-88;y=H/2+lane*46;}
        else if(ballU>650&&lane*(b.y-340)>70){u=Math.min(W-45,ballU+110);y=340+lane*(105+40*pulse);}
        intent='wide run';
      }else if(p.n===7||p.n===8){
        const forward=p.n===8&&pulse>.4;u=clamp(ballU+(forward?45:-100),160,W-105);y=clamp(b.y+lane*(95+25*pulse),105,H-105);intent=forward?'support run':'show for pass';
      }else{
        const run=(Math.sin(time*.7+(p.n===10?0:Math.PI))+1)/2;
        if(flankCross){u=p.n===10?W-64:W-94;y=H/2+(p.n===10?-34:34);intent='channel run';}
        else{u=clamp(ballU+(run>.45?135+run*65:15),430,W-48);y=340+lane*(75+55*run)+(b.y-340)*.19;intent=run>.45?'channel run':'drop for pass';}
      }
      // Peel laterally out of a dribbling teammate's path.
      if(owner&&dist(p,owner)<64&&(p.x-owner.x)*owner.fx+(p.y-owner.y)*owner.fy>8){y+=lane*42;}
      const base=point(u,y),options=[base,point(u-32,y+lane*32),point(u+35,y-lane*35)];
      target=openPosition(g,p,options,owner);speed=intent==='channel run'||intent==='overlap'?75:45+(p.n*7%12);
    }
  }else{
    const back=clamp(ballU-125,80,580),depth=p.n<=5?0:p.n<=9?125:255;
    target=point(clamp(back+depth+(p.n%2?12:-12),45,W-65),340+(p.homeY-340)*.78+(b.y-340)*.25);
    const mark=marks.get(p.id);
    if(mark){
      const weight=context.progress(mark)<400?.76:.45;
      // Screen the passing lane between the ball and the runner while staying goal-side.
      const sx=lerp(mark.x-sign*26,b.x,.14),sy=lerp(mark.y,b.y,.14);
      target.x+=(sx-target.x)*weight;target.y+=(sy-target.y)*weight;intent='track runner';
    }
  }
  if(possession===p.team&&p.n!==1&&!['receive','carry','pass-and-move'].includes(intent)){
    // Hold the offside shoulder smoothly without colliding into an invisible wall.
    const u=p.team?W-target.x:target.x;if(u>context.onside)target={x:p.team?W-(context.onside-3):context.onside-3,y:clamp(target.y+lane*22,30,H-30)};
  }
  p.intent=intent;
  const responsiveness=intent==='receive'||intent==='press'||intent==='keeper'||intent==='contest'?.78:.48;
  p.targetX=clamp(Number.isFinite(p.targetX)?p.targetX+(target.x-p.targetX)*responsiveness:target.x,12,W-12);
  p.targetY=clamp(Number.isFinite(p.targetY)?p.targetY+(target.y-p.targetY)*responsiveness:target.y,15,H-15);p.targetSpeed=speed;
  p.planTime=.45+(p.id*13%37)/100;
}
function setupSetPiece(g, kind, team, x, y) {
  for (const q of g.players) {
    q.vx = q.vy = 0; q.planTime = 0; q.controlTime = 0; q.buffer = null; q.duel=false;q.lunge=q.dispossessed=q.possessionTime=q.challengeTime=q.runTime=0;
    q.motion = null; q.motionTime = 0; q.diveTime = 0; q.cool = 0;
  }
  g.pass = null;
  const sign = team ? -1 : 1, attackGoalX = team ? 0 : W;
  const activeMates = g.players.filter(q => !q.sentOff && q.team === team && q.n !== 1);
  const activeOpps = g.players.filter(q => !q.sentOff && q.team !== team && q.n !== 1);
  let taker = nearest(g, team, x, y) || activeMates[0];
  let aimX = sign, aimY = 0, targetX = x + sign * 80, targetY = H / 2;

  if (kind === 'throwin') {
    const top = y < H / 2, ty = top ? 9 : H - 9, tx = clamp(x, 42, W - 42);
    taker.x = tx; taker.y = ty;
    [aimX, aimY] = unit(sign * 0.35, top ? 0.94 : -0.94);
    taker.fx = aimX; taker.fy = aimY; taker.motion = 'throwin'; taker.motionTime = 99;
    const mates = activeMates.filter(q => q.id !== taker.id).sort((a, c) => dist(a, taker) - dist(c, taker));
    const spots = [[tx + sign * 58, top ? 78 : H - 78], [tx + sign * 135, top ? 62 : H - 62], [tx - sign * 52, top ? 88 : H - 88]];
    mates.slice(0, 3).forEach((m, i) => { m.x = clamp(spots[i][0], 26, W - 26); m.y = clamp(spots[i][1], 26, H - 26); [m.fx, m.fy] = unit(tx - m.x, ty - m.y); });
    for (const o of activeOpps) if (dist(o, taker) < 42) { const [ux, uy] = unit(o.x - tx, (o.y - ty) || (top ? 1 : -1)); o.x = clamp(tx + ux * 46, 20, W - 20); o.y = clamp(ty + uy * 46, 24, H - 24); }
    targetX = clamp(tx + aimX * 95, 25, W - 25); targetY = clamp(ty + aimY * 95, 25, H - 25);
    g.ball = { x: tx, y: ty, z: 18.5, vx: 0, vy: 0, vz: 0, spin: 0, owner: taker.id, lock: 0.2, last: team, shot: false, finesse: false };
    g.message = 'THROW IN';
  } else if (kind === 'corner') {
    const top = y < H / 2, cx = team ? 10 : W - 10, cy = top ? 10 : H - 10;
    taker = activeMates.find(q => q.n === 6 || q.n === 9) || taker;
    taker.x = cx - sign * 6; taker.y = cy + (top ? -3 : 3);
    [aimX, aimY] = unit((team ? 82 : W - 82) - cx, H / 2 - cy);
    taker.fx = aimX; taker.fy = aimY;
    const boxMates = activeMates.filter(q => q.id !== taker.id).sort((a, c) => c.n - a.n);
    const atkSpots = [[team ? 62 : W - 62, top ? H / 2 - 42 : H / 2 + 42], [team ? 82 : W - 82, H / 2], [team ? 96 : W - 96, top ? H / 2 + 48 : H / 2 - 48], [team ? 158 : W - 158, H / 2 + (top ? 18 : -18)], [team ? 46 : W - 46, top ? 92 : H - 92]];
    boxMates.slice(0, 5).forEach((m, i) => { m.x = atkSpots[i][0]; m.y = atkSpots[i][1]; [m.fx, m.fy] = unit(cx - m.x, cy - m.y); });
    const defKeeper = g.players[(1 - team) * 11];
    defKeeper.x = team ? 20 : W - 20; defKeeper.y = H / 2 + (top ? -14 : 14); defKeeper.fx = -sign; defKeeper.fy = 0;
    const defSpots = [[team ? 50 : W - 50, top ? H / 2 - 36 : H / 2 + 36], [team ? 72 : W - 72, H / 2 - 6], [team ? 86 : W - 86, top ? H / 2 + 40 : H / 2 - 40], [team ? 128 : W - 128, H / 2], [team ? 110 : W - 110, top ? 115 : H - 115]];
    activeOpps.slice(0, 5).forEach((d, i) => { d.x = defSpots[i][0]; d.y = defSpots[i][1]; [d.fx, d.fy] = unit(cx - d.x, cy - d.y); });
    targetX = team ? 84 : W - 84; targetY = H / 2;
    g.ball = { x: cx, y: cy, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, owner: taker.id, lock: 0.2, last: team, shot: false, finesse: false };
    g.message = 'CORNER KICK';
  } else if (kind === 'freekick') {
    const [gx, gy] = unit(attackGoalX - x, H / 2 - y);
    aimX = gx; aimY = gy;
    taker.x = clamp(x - gx * 14, 16, W - 16); taker.y = clamp(y - gy * 14, 16, H - 16); taker.fx = gx; taker.fy = gy;
    const wx = clamp(x + gx * 91.5, 25, W - 25), wy = clamp(y + gy * 91.5, 25, H - 25), px = -gy, py = gx;
    const wallCount = Math.abs(attackGoalX - x) < 380 ? 3 : 2;
    const wallDefs = activeOpps.slice().sort((a, c) => dist(a, { x: wx, y: wy }) - dist(c, { x: wx, y: wy }));
    for (let i = 0; i < Math.min(wallCount, wallDefs.length); i++) {
      const off = (i - (wallCount - 1) / 2) * 14;
      wallDefs[i].x = clamp(wx + px * off, 18, W - 18); wallDefs[i].y = clamp(wy + py * off, 18, H - 18);
      wallDefs[i].fx = -gx; wallDefs[i].fy = -gy;
    }
    for (const o of activeOpps) if (dist(o, { x, y }) < 86) { const [ux, uy] = unit(o.x - x, o.y - y); o.x = clamp(x + ux * 92, 18, W - 18); o.y = clamp(y + uy * 92, 18, H - 18); }
    targetX = clamp(x + gx * 160, 25, W - 25); targetY = clamp(y + gy * 160, 25, H - 25);
    g.ball = { x, y, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, owner: taker.id, lock: 0.2, last: team, shot: false, finesse: false };
    g.message = 'FOUL · FREE KICK';
  } else if (kind === 'penalty') {
    const spotX = team ? 110 : W - 110, spotY = H / 2, defKeeper = g.players[(1 - team) * 11];
    taker = activeMates.find(q => q.n === 10 || q.n === 11) || taker;
    taker.x = spotX - sign * 24; taker.y = spotY; taker.fx = sign; taker.fy = 0;
    defKeeper.x = attackGoalX - sign * 8; defKeeper.y = spotY; defKeeper.fx = -sign; defKeeper.fy = 0;
    g.players.filter(q => !q.sentOff && q.id !== taker.id && q.id !== defKeeper.id && !(q.n === 1 && q.team === team)).forEach((q, i) => {
      q.x = clamp(attackGoalX - sign * (192 + (i % 2) * 18), 40, W - 40); q.y = 148 + (i % 10) * 42; q.fx = sign; q.fy = 0;
    });
    aimX = sign; aimY = 0; targetX = attackGoalX; targetY = H / 2;
    g.ball = { x: spotX, y: spotY, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, owner: taker.id, lock: 0.2, last: team, shot: false, finesse: false };
    g.message = 'PENALTY'; emit(g, 'whistle', { kind: 'penalty' });
  } else {
    const keeper = g.players[team * 11];
    const gk = keeper.sentOff ? taker : keeper; taker = gk;
    gk.x = team ? W - 52 : 52; gk.y = H / 2; gk.fx = sign; gk.fy = 0;
    for (const o of activeOpps) if (team ? o.x > W - 185 : o.x < 185) o.x = team ? W - 195 : 195;
    aimX = sign; aimY = 0; targetX = gk.x + sign * 220; targetY = H / 2;
    g.ball = { x: gk.x + sign * 8, y: gk.y, z: 0, vx: 0, vy: 0, vz: 0, spin: 0, owner: gk.id, lock: 0.2, last: team, shot: false, finesse: false };
    g.message = 'GOAL KICK';
  }

  g.selected[team] = taker.id;
  g.ball.directRestart=['corner','throwin','goalkick'].includes(kind);
  g.phase = 'setpiece';
  g.setPiece = { kind, team, x: g.ball.x, y: g.ball.y, takerId: taker.id, aimX, aimY, targetX, targetY, timer: 0, readyIn: 0.4 };
}

function executeSetPiece(g, kind, aimX, aimY, power, modifier) {
  const sp = g.setPiece;
  if (!sp || sp.readyIn > 0) return false;
  const p = g.players[sp.takerId], b = g.ball, team = sp.team, sign = team ? -1 : 1, attackGoalX = team ? 0 : W;
  power = clamp(power, 0.2, 1.0);

  if (sp.kind === 'throwin') {
    const [dx, dy] = unit(sp.aimX, sp.aimY);
    const target = findPassTarget(g, p, 'pass', dx, dy, power);
    const tx = target ? target.x : sp.targetX, ty = target ? target.y : sp.targetY;
    const [tdx, tdy] = unit(tx - p.x, ty - p.y), d = Math.hypot(tx - p.x, ty - p.y);
    const T = clamp(0.45 + d / 260, 0.48, 1.15);
    const spd = clamp(airSpeed(d-8,T), 40, 225);
    const vz = ((kind === 'lob' ? -4 : -15) + GRAVITY * T * T / 2) / T;
    b.offside=[];b.directRestart=false;
    b.owner = null; b.x = p.x + tdx * 8; b.y = p.y + tdy * 8; b.z = 17.5;
    b.vx = tdx * spd; b.vy = tdy * spd; b.vz = vz; b.spin = 0; b.lock = 0.08; b.last = team; b.lastPlayer = p.id; b.shot = false; b.finesse = false;
    p.fx = tdx; p.fy = tdy; p.motion = 'throwRelease'; p.motionTime = 0.34; p.cool = 0.3;
    if (target) { g.pass = { team, from: p.id, to: target.id, x: tx, y: ty, through: false, lob: true, time: T + 1.2 }; if (!g.bot[team]) g.selected[team] = target.id; }
    emit(g, 'touch', { x: p.x, y: p.y }); g.message = 'THROW IN PLAYED';
  } else if (sp.kind === 'corner') {
    b.offside=[];b.directRestart=false;
    const top = sp.y < H / 2;
    if (kind === 'pass') {
      const shortMate = nearest(g, team, sp.x, sp.y, p.id);
      const tx = shortMate ? shortMate.x : sp.targetX, ty = shortMate ? shortMate.y : sp.targetY;
      const [dx, dy] = unit(tx - b.x, ty - b.y);
      b.owner = null; b.vx = dx * 185; b.vy = dy * 185; b.vz = 0; b.spin = 0; b.lock = 0.08; b.last = team; b.lastPlayer = p.id; b.shot = false; b.finesse = false;
      if (shortMate) { g.pass = { team, from: p.id, to: shortMate.id, x: tx, y: ty, through: false, lob: false, time: 2.0 }; if (!g.bot[team]) g.selected[team] = shortMate.id; }
      g.message = 'SHORT CORNER';
    } else {
      const tx = sp.targetX, ty = sp.targetY, [dx, dy] = unit(tx - b.x, ty - b.y), d = Math.hypot(tx - b.x, ty - b.y);
      const T = clamp(0.85 + d / 340 - power * 0.25, 0.72, 1.8);
      const spd = airSpeed(d, T), vz = (16 + GRAVITY * T * T / 2) / T;
      b.owner = null; b.x += dx * 6; b.y += dy * 6; b.z = 1;
      b.vx = dx * spd; b.vy = dy * spd; b.vz = vz; b.spin = (top ? 1 : -1) * sign * (.24 + power * .1);
      const wind=-bend(b.spin,T)*.52;
      [b.vx,b.vy]=[b.vx*Math.cos(wind)-b.vy*Math.sin(wind),b.vx*Math.sin(wind)+b.vy*Math.cos(wind)]; b.lock = 0.08; b.last = team; b.lastPlayer = p.id; b.shot = false; b.finesse = false;
      const recv = nearest(g, team, tx, ty, p.id);
      if (recv) { g.pass = { team, from: p.id, to: recv.id, x: tx, y: ty, through: false, lob: true, cross: true, time: T + 1.4 }; if (!g.bot[team]) g.selected[team] = recv.id; }
      g.message = 'CORNER WHIPPED IN!';
    }
    p.motion = 'lob'; p.motionTime = 0.38; p.cool = 0.3;
    emit(g, 'kick', { power: 0.72, x: b.x, y: b.y, shot: false });
  } else if (sp.kind === 'penalty') {
    const aimOffset = clamp(sp.aimY || aimY, -1, 1) * 32;
    const [dx, dy] = unit(attackGoalX - b.x, (H / 2 + aimOffset) - b.y);
    const spd = lerp(245, 340, power), d = Math.hypot(attackGoalX - b.x, (H / 2 + aimOffset) - b.y), flight = airTime(d, spd);
    const targetH = power < 0.3 ? 3 : power <= 0.9 ? 4 + ((power - 0.3) / 0.6) * 18 : 23 + (power - 0.9) * 95;
    b.owner = null; b.z = 0.5; b.vx = dx * spd; b.vy = dy * spd; b.vz = (targetH + GRAVITY * flight * flight / 2) / flight;
    b.spin = modifier ? -sign * Math.sign(aimOffset || 1) * 0.45 : 0; b.lock = 0.06; b.last = team; b.lastPlayer = p.id; b.shot = true; b.finesse = !!modifier;
    p.x = b.x - sign * 8; p.fx = dx; p.fy = dy; p.motion = 'kick'; p.motionTime = 0.36; p.cool = 0.35; p.kickFoot = chooseKickFoot(p, dx, dy, b.spin);
    if (g.stats) { g.stats.shots[team]++; if (Math.abs(aimOffset) <= GOAL_HALF && targetH < CROSSBAR) g.stats.onTarget[team]++; }
    const keeper = g.players[(1 - team) * 11], guess = noise(elapsed(g) * 1.7, g.score[0] * 3 + g.score[1]);
    keeper.diveDir = guess < 0.42 ? -1 : guess < 0.84 ? 1 : 0; keeper.diveY = H / 2 + keeper.diveDir * 30;
    keeper.diveTime = keeper.diveDir ? 0.65 : 0.25; keeper.diveDelay = 0.1;
    if (keeper.diveDir) { keeper.motion = 'dive'; keeper.motionTime = 0.78; }
    emit(g, 'kick', { power: 0.9, x: b.x, y: b.y, shot: true, finesse: b.finesse, spin: b.spin, foot: p.kickFoot }); g.message = 'PENALTY STRUCK!';
  } else {
    g.phase = 'playing'; g.setPiece = null;
    p.x = clamp(b.x - sp.aimX * 6,9,W-9); p.y = clamp(b.y - sp.aimY * 6,9,H-9);
    return action(g, team, kind, sp.aimX, kind==='shoot'?aimY:sp.aimY, power, modifier);
  }

  if(g.pass&&g.stats)g.stats.passes[team]++;
  g.phase = 'playing'; g.setPiece = null;
  return true;
}

function stepSetPiece(g, inputs, dt) {
  const sp = g.setPiece;
  if (!sp) { g.phase = 'playing'; return; }
  sp.timer += dt; sp.readyIn = Math.max(0, sp.readyIn - dt);
  const p = g.players[sp.takerId], b = g.ball, inp = inputs[sp.team] || {};

  if (!g.bot[sp.team]) {
    const ix = Number.isFinite(inp.x) ? clamp(inp.x, -1, 1) : 0;
    const iy = Number.isFinite(inp.y) ? clamp(inp.y, -1, 1) : 0;
    if (sp.kind === 'throwin') {
      const top = sp.y < H / 2;
      if (Math.hypot(ix, iy) > 0.12) [sp.aimX, sp.aimY] = unit(ix, top ? Math.max(0.28, iy) : Math.min(-0.28, iy));
      p.fx = sp.aimX; p.fy = sp.aimY;
      sp.targetX = clamp(sp.x + sp.aimX * 105, 25, W - 25); sp.targetY = clamp(sp.y + sp.aimY * 105, 25, H - 25);
      b.x = p.x; b.y = p.y; b.z = 18.5;
    } else if (sp.kind === 'corner') {
      sp.targetX = clamp(sp.targetX + ix * 140 * dt, sp.team ? 22 : W - 210, sp.team ? 210 : W - 22);
      sp.targetY = clamp(sp.targetY + iy * 165 * dt, H / 2 - 140, H / 2 + 140);
      [sp.aimX, sp.aimY] = unit(sp.targetX - sp.x, sp.targetY - sp.y); p.fx = sp.aimX; p.fy = sp.aimY;
    } else if (sp.kind === 'penalty') {
      const steer = Math.abs(iy) > 0.1 ? iy : ix;
      sp.aimY = clamp(sp.aimY + steer * 1.9 * dt, -1, 1);
      sp.targetX = sp.team ? 0 : W; sp.targetY = H / 2 + sp.aimY * 32;
    } else {
      if (Math.hypot(ix, iy) > 0.12) [sp.aimX, sp.aimY] = unit(ix, iy);
      p.fx = sp.aimX; p.fy = sp.aimY;
      sp.targetX = clamp(sp.x + sp.aimX * 150, 20, W - 20); sp.targetY = clamp(sp.y + sp.aimY * 150, 20, H - 20);
    }
    if (sp.timer > 10) executeSetPiece(g, sp.kind === 'penalty' ? 'shoot' : sp.kind === 'corner' ? 'lob' : 'pass', sp.aimX, sp.aimY, 0.55, false);
  } else {
    if (sp.kind === 'throwin') { b.x = p.x; b.y = p.y; b.z = 18.5; }
    if (sp.timer > 1.0) {
      const t = elapsed(g);
      if (sp.kind === 'penalty') {
        sp.aimY = (noise(t, p.id) < 0.5 ? -1 : 1) * (0.45 + noise(p.id, t) * 0.45);
        executeSetPiece(g, 'shoot', sp.team ? -1 : 1, sp.aimY, 0.62 + noise(t * 2, p.id) * 0.2, false);
      } else if (sp.kind === 'corner') {
        sp.targetX = (sp.team ? 72 : W - 72) + (noise(t, p.id) - 0.5) * 40;
        sp.targetY = H / 2 + (noise(p.id, t) - 0.5) * 90;
        executeSetPiece(g, 'lob', sp.aimX, sp.aimY, 0.65, false);
      } else if (sp.kind === 'freekick' && Math.abs((sp.team ? 0 : W) - sp.x) < 340) {
        executeSetPiece(g, 'shoot', sp.team ? -1 : 1, (noise(t, p.id) - 0.5) * 1.4, 0.68, true);
      } else {
        executeSetPiece(g, sp.kind === 'goalkick' ? 'lob' : 'pass', sp.aimX, sp.aimY, 0.55, false);
      }
    }
  }
}

function dribble(b,p,dt){
  // Carry momentum between strides. A sprint pushes the ball farther out,
  // while close control damps the incoming velocity and shortens the touch.
  const speed=Math.hypot(p.vx,p.vy),run=Math.min(1,speed/PACE.dribbleSprint);
  p.touchPhase=(p.touchPhase||0)+speed*dt*.235;
  if(b.directRestart&&(speed>10||p.possessionTime>.8))b.directRestart=false;
  const phase=p.touchPhase,reach=p.duel?4.7:5.2+run*run*(5.4+3.6*Math.sin(phase));
  const side=run*Math.sin(phase*.5)*1.65;
  const tx=p.x+p.fx*reach-p.fy*side,ty=p.y+p.fy*reach+p.fx*side;
  const rate=p.controlTime>0?19:p.duel?32:26-run*6;
  // Exact critically damped response in the moving frame of the carrier.
  const decay=Math.exp(-rate*dt);
  for(const axis of ['x','y']){
    const v=axis==='x'?'vx':'vy',target=axis==='x'?tx:ty;
    const offset=b[axis]-target+p[v]*dt,relative=b[v]-p[v],c=relative+rate*offset;
    b[axis]=target+(offset+c*dt)*decay;
    b[v]=p[v]+(relative-rate*c*dt)*decay;
  }
  b.z=b.vz=b.spin=0;b.control=p.controlTime;
}
export function step(g,inputs=[{},{}],dt=1/30) {
  dt=Number.isFinite(dt)?clamp(dt,0,.05):0;if(dt===0)return;
  if(g.phase==='ended'){if(g.referee?.signalTime>0)g.referee.signalTime=Math.max(0,g.referee.signalTime-dt);return;}
  g.ball.z??=0;g.ball.vz??=0;moveReferee(g,dt);
  if(g.phase==='setpiece'){stepSetPiece(g,inputs,dt);return;}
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
  if(g.pass){if(g.pass.queue)g.pass.queue.ttl-=dt;g.pass.time-=dt;if(g.pass.time<=0||b.owner!==null)g.pass=null;}
  g.press??=[-1,-1];g.pressHold??=[0,0];g.switchLock??=[0,0];
  const owner=g.players[b.owner],possession=owner?.team??g.pass?.team;
  if (owner && g.stats) g.stats.possTime[owner.team] += dt;

  // Smart auto-switching across loose balls, opponent passes, and beaten defenders.
  for (let t = 0; t < 2; t++) {
    g.switchLock[t] = Math.max(0, (g.switchLock[t] || 0) - dt);
    if (g.bot[t] || g.switchLock[t] > 0) continue;
    const sel = g.players[g.selected[t]];
    if (!sel) continue;
    if (!owner && !g.pass) {
      const best = bestDefenderForSwitch(g, t, -1);
      const predX = clamp(b.x + (b.vx || 0) * 0.25, 20, W - 20), predY = clamp(b.y + (b.vy || 0) * 0.25, 20, H - 20);
      if (best && best.id !== sel.id && dist(sel, b) > 36 &&
          switchScore(g, t, best, predX, predY, null, t ? W : 0) + 40 < switchScore(g, t, sel, predX, predY, null, t ? W : 0)) {
        g.selected[t] = best.id; g.switchLock[t] = 0.22;
      }
    } else if (!owner && g.pass && g.pass.team !== t) {
      const best = bestDefenderForSwitch(g, t, -1);
      const ix = g.pass.lob ? lerp(b.x, g.pass.x, 0.5) : clamp(b.x + (b.vx || 0) * 0.3, 20, W - 20);
      const iy = g.pass.lob ? lerp(b.y, g.pass.y, 0.5) : clamp(b.y + (b.vy || 0) * 0.3, 20, H - 20);
      if (best && best.id !== sel.id && (Math.hypot(best.x - ix, best.y - iy) + 46 < Math.hypot(sel.x - ix, sel.y - iy) || (g.pass.lob && Math.hypot(sel.x - ix, sel.y - iy) > 95))) {
        g.selected[t] = best.id; g.switchLock[t] = 0.28;
      }
    } else if (owner && owner.team !== t) {
      const behind = t ? sel.x < owner.x - 18 : sel.x > owner.x + 18;
      if (dist(sel, b) > 78 && (behind || dist(sel, b) > 175)) {
        const best = bestDefenderForSwitch(g, t, -1);
        const bestGoalSide = best && (t ? best.x >= owner.x - 16 : best.x <= owner.x + 16);
        if (best && best.id !== sel.id && bestGoalSide && dist(best, b) + 65 < dist(sel, b)) {
          g.selected[t] = best.id; g.switchLock[t] = 0.42;
        }
      }
    }
  }

  if(g.lastPossession!==possession){for(const p of g.players)p.planTime=Math.min(p.planTime||0,.12+p.id%5*.04);g.lastPossession=possession;}
  // Sweep the relative motion of each player and the ball over the same tick.
  const start=b.owner===null?g.players.map(p=>({x:p.x,y:p.y})):null;
  const contexts=[teamContext(g,0,inputs,dt),teamContext(g,1,inputs,dt)],movements=[];
  // Decide against the same snapshot before moving anyone. Each player rethinks
  // on a different cadence, while acceleration turns decisions into curved runs.
  for(const p of g.players){
    if(p.sentOff)continue;
    p.skillCool=Math.max(0,(p.skillCool||0)-dt);
    p.dispossessed=Math.max(0,(p.dispossessed||0)-dt);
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
    const assist=human&&Math.hypot(dx,dy)<.07&&g.pass?.to===p.id&&b.owner===null;
    p.duel=human&&!assist&&!!(inp.duel||inp.modifier);
    if(p.duel){
      // Face the ball while jockeying, or keep the nearest marker on your back.
      if(b.owner===p.id){
        const marker=nearest(g,1-p.team,p.x,p.y,-1,true);
        if(dist(p,marker)<52)turn(p,p.x-marker.x,p.y-marker.y,dt,8);
        else turn(p,dx,dy,dt,9);
      }else turn(p,b.x-p.x,b.y-p.y,dt,9);
    }
    if(human&&!assist){
      const sprint=!p.duel&&!!inp.sprint&&!p.exhausted&&Math.hypot(dx,dy)>.05;
      p.stamina=clamp(p.stamina+(sprint?-.22:.14)*dt,0,1);
      const carrying=b.owner===p.id,pace=.88+(p.pace??.9)*.14,controlSlow=p.controlTime>0?(p.controlTime>.16?.65:.8):1;
      let vx=dx,vy=dy;
      if(!carrying&&g.pass?.to===p.id&&b.owner===null&&dist(p,b)<130){
        const rp=receivingPoint(g,p),[rx,ry]=unit(rp.x-p.x,rp.y-p.y);
        if(vx*rx+vy*ry>.1){vx=lerp(vx,rx,.28);vy=lerp(vy,ry,.28);[vx,vy]=unit(vx,vy);}
      }
      const speed=(p.duel?(carrying?29:39):carrying?(sprint?PACE.dribbleSprint:PACE.dribble):(sprint?PACE.sprint:PACE.jog))*pace*controlSlow*(p.motion==='tackle'&&p.motionTime>0?.45:1);
      movements.push({p,vx:vx*speed,vy:vy*speed,human:true,carrying});continue;
    }
    if(assist){p.intent='receive';const velocity=steeringVelocity(g,p,receivingPoint(g,p),78);movements.push({p,...velocity,human:true});continue;}
    const context=contexts[p.team];
    if(p.planTime<=0||p.n===1||p.id===owner?.id||(possession!==p.team&&p.id===context.presser)||g.pass?.to===p.id)plan(g,p,context);
    const containing=p.intent==='press'&&owner&&dist(p,owner)>19&&dist(p,owner)<56&&(p.team?p.x>=owner.x-6:p.x<=owner.x+6);
    if(containing){p.duel=true;turn(p,b.x-p.x,b.y-p.y,dt,10);}
    const target={x:p.targetX,y:p.targetY},sprint=p.targetSpeed>65&&!p.exhausted&&dist(p,target)>45;
    p.stamina=clamp(p.stamina+(sprint?-.12:.13)*dt,0,1);
    const pace=(.88+(p.pace??.9)*.14)*(g.bot[p.team]?.95+.05*skill(g,p.team):1),speed=(p.exhausted?Math.min(52,p.targetSpeed):p.targetSpeed)*pace*(p.controlTime>0?.78:1);
    movements.push({p,...steeringVelocity(g,p,target,speed,p.intent!=='receive')});
  }
  for(const movement of movements){const {p,vx,vy,human,carrying}=movement;locomotion(p,vx,vy,dt,human,carrying);if(!human&&Math.hypot(p.vx,p.vy)<8)turn(p,b.x-p.x,b.y-p.y,dt,4);}
  for(const p of g.players)if(p.lunge>0){
    p.lunge=Math.max(0,p.lunge-dt);
    challenge(g,p,true,p.motion==='slide');
    if(g.phase!=='playing')return;
  }
  // One committed presser challenges; the rest screen lanes or track runners.
  const carrier=g.players[b.owner];
  if(carrier&&b.lock<=0){
    const challengers=g.players.filter(p=>!p.sentOff&&p.team!==carrier.team&&p.cool===0&&p.tackleCool===0&&
      (p.n===1||p.id===contexts[p.team].presser)&&
      (p.n===1||g.bot[p.team]||p.id!==g.selected[p.team])&&dist(p,b)<(p.n===1?21:24.5)&&
      (p.n===1||!fromBehind(p,carrier)||noise(elapsed(g)*5,p.id)<.12));
    challengers.sort((a,c)=>dist(a,carrier)-dist(c,carrier));
    const challenger=challengers[0];
    for(const p of g.players){p.challengeTime=p===challenger?(p.challengeTime||0)+dt:0;}
    if(challenger){
      const dB=dist(challenger,b);
      if(dB<(challenger.n===1?21:19)&&challenger.challengeTime>(challenger.n===1?.18:.36/skill(g,challenger.team)))challenge(g,challenger);
      else if(challenger.n!==1&&dB>=18.5&&dB<=24.5&&skill(g,challenger.team)>=.95&&noise(elapsed(g)*4.1,challenger.id)<(fromBehind(challenger,carrier)?.035:.09))challenge(g,challenger,false,true);
    }
  }
  if(g.phase!=='playing')return;
  const current=g.players[b.owner];
  if(current?.buffer&&current.controlTime<=0&&current.cool===0){const queued=current.buffer;current.buffer=null;const previous=g.selected[current.team];g.selected[current.team]=current.id;action(g,current.team,queued.kind,queued.aimX,queued.aimY,queued.power,queued.modifier);if(b.owner===current.id)g.selected[current.team]=previous;}
  if(current&&current.cool===0){
    const sign=current.team?-1:1,previous=g.selected[current.team];
    if(current.n===1&&g.bot[current.team]&&current.keeperHold>.72){g.selected[current.team]=current.id;if(!action(g,current.team,'pass',sign,0,.45))g.selected[current.team]=previous;}
    else if(g.bot[current.team]&&current.n!==1&&current.decisionTime<=0){
      current.decisionTime=(.56+(current.n*7%29)/100)/skill(g,current.team);
      const distanceToGoal=Math.abs(current.x-(current.team?0:W)),attackSign=current.team?-1:1;
      const pressure=g.players.some(q=>!q.sentOff&&q.team!==current.team&&(dist(current,q)<56||(dist(current,q)<84&&attackSign*(q.x-current.x)>-10)));
      const offsideNow=new Set(offsideIds(g,current.team,current));
      const choices=g.players.filter(q=>!q.sentOff&&q.team===current.team&&q.id!==current.id&&q.n!==1&&!offsideNow.has(q.id))
        .map(q=>{const d=dist(current,q),adv=attackSign*(q.x-current.x),sp=passSpace(g,current,q)-laneRisk(g,current,q);
          const rangeFit=-Math.abs(d-175)*.38-Math.max(0,d-295)*.65,switchBonus=Math.abs(q.y-current.y)>170&&sp>30?45:0;
          return {q,advance:adv,space:sp,distance:d,score:clamp(adv,-60,210)*.72+sp*.9+rangeFit+switchBonus};})
        .filter(option=>option.distance<410).sort((a,c)=>c.score-a.score);
      const option=choices[0],runOption=choices.find(choice=>/line-breaking|overlap/.test(choice.q.intent||'')&&choice.space>12&&choice.advance>30),windowOpen=option&&option.space>8&&option.advance>25;
      g.selected[current.team]=current.id;
      const attackX=current.team?0:W,keeper=g.players[(1-current.team)*11];
      const boxMate=g.players.some(q=>!q.sentOff&&q.team===current.team&&q.n!==1&&q.id!==current.id&&!offsideNow.has(q.id)&&Math.abs(q.x-attackX)<200&&Math.abs(q.y-H/2)<150);
      const wide=Math.abs(current.y-H/2)>170&&distanceToGoal<340,ownThird=distanceToGoal>760;
      const shotTarget={x:attackX,y:H/2},shotBlocked=g.players.some(q=>!q.sentOff&&q.team!==current.team&&q.n!==1&&dist(current,q)<44&&laneDistance(q,current,shotTarget)<12);
      if(distanceToGoal<335&&Math.abs(current.y-H/2)<205&&current.possessionTime>.32&&!(shotBlocked&&option&&option.space>16)){
        const angled=Math.abs(current.y-H/2)>70&&distanceToGoal>115;
        const keeperSameSide=Math.sign(keeper.y-H/2)===Math.sign(current.y-H/2)&&Math.abs(current.y-H/2)>35;
        const useFinesse=(angled||keeperSameSide)&&skill(g,current.team)>=1&&noise(elapsed(g)*1.9,current.id)<.72;
        const aim=useFinesse?Math.sign(H/2-current.y)*.82:finishAim(g,current);
        action(g,current.team,'shoot',attackX-current.x,aim,(useFinesse?.62:.66)+skill(g,current.team)*.1,useFinesse);
      }else if(wide&&boxMate&&current.possessionTime>.55){
        const target=g.players.filter(q=>!q.sentOff&&q.team===current.team&&q.n!==1&&q.id!==current.id&&!offsideNow.has(q.id)).sort((a,c)=>Math.abs(a.x-attackX)+Math.abs(a.y-H/2)-Math.abs(c.x-attackX)-Math.abs(c.y-H/2))[0];
        if(target)action(g,current.team,'lob',target.x-current.x,target.y-current.y,.55);
      }else if(ownThird&&pressure&&!windowOpen&&current.possessionTime>.3){
        action(g,current.team,'lob',attackSign,0,.65);
      }else if(pressure&&!windowOpen&&current.skillCool<=0&&skill(g,current.team)>=1&&noise(elapsed(g)*1.3,current.id)<.28){
        action(g,current.team,'skill',attackSign,current.y<H/2?.7:-.7);
      }else if((pressure&&current.possessionTime>.32)||(windowOpen&&current.possessionTime>1.2)){
        const target=runOption||option;
        if(target){const through=target===runOption,pwr=clamp(target.distance/340,.22,.82);action(g,current.team,through?'through':'pass',target.q.x-current.x,target.q.y-current.y,pwr);}
      }
      if(b.owner===current.id)g.selected[current.team]=previous;
    }
  }
  // Resolve only physical overlaps; anticipation and personal space do most work.
  for(let i=0;i<g.players.length;i++)for(let j=i+1;j<g.players.length;j++){
    const a=g.players[i],c=g.players[j];if(a.sentOff||c.sentOff)continue;const d=dist(a,c);if(d<18){const angle=(i+j*7)*2.39996,[dx,dy]=d>.01?unit(c.x-a.x,c.y-a.y):[Math.cos(angle),Math.sin(angle)];const n=(18-d)*(1-Math.exp(-12*dt)),weight=a.duel?.34:c.duel?.66:.5;
      a.x=clamp(a.x-dx*n*weight,9,W-9);a.y=clamp(a.y-dy*n*weight,9,H-9);
      c.x=clamp(c.x+dx*n*(1-weight),9,W-9);c.y=clamp(c.y+dy*n*(1-weight),9,H-9);
      // Cancel closing velocity along the contact normal, retaining lateral runs.
      const closing=Math.max(0,(a.vx-c.vx)*dx+(a.vy-c.vy)*dy);
      a.vx-=dx*closing*weight;a.vy-=dy*closing*weight;
      c.vx+=dx*closing*(1-weight);c.vy+=dy*closing*(1-weight);
    }
  }
  if(b.owner!==null)dribble(b,g.players[b.owner],dt);
  else{
    const oldX=b.x,oldY=b.y,oldZ=b.z;
    advanceBall(b,dt);
    // Sample the first boundary crossed, before checking saves and woodwork.
    let fraction=1;
    if(b.x<0||b.x>W)fraction=Math.min(fraction,(b.x<0?-oldX:W-oldX)/(b.x-oldX));
    if(b.y<0||b.y>H)fraction=Math.min(fraction,(b.y<0?-oldY:H-oldY)/(b.y-oldY));
    if(fraction<1){
      const t=clamp(fraction+1e-8,0,1);
      b.x=oldX+(b.x-oldX)*t;b.y=oldY+(b.y-oldY)*t;b.z=oldZ+(b.z-oldZ)*t;
    }
    // Swept collision: fast shots cannot tunnel through a keeper or defender.
    // Players only reach a ball at a height they can play: feet/chest, head, or a keeper's hands.
    if(b.lock<=0){
      const candidates=[],vx=b.x-oldX,vy=b.y-oldY;
      for(const p of g.players){
        if(p.sentOff)continue;
        const prev=start?.[p.id]??p;
        const rx=oldX-prev.x,ry=oldY-prev.y;
        const ux=vx-(p.x-prev.x)*fraction,uy=vy-(p.y-prev.y)*fraction;
        const t=clamp(-(rx*ux+ry*uy)/(ux*ux+uy*uy||1),0,1);
        const d=Math.hypot(rx+ux*t,ry+uy*t),z=oldZ+(b.z-oldZ)*t;
        const keeper=p.n===1&&inBox(p.team,p.x,p.y);
        const radius=keeper?(b.shot?12+(p.diveTime>0&&p.diveDelay<=0?3:0):22):g.pass?.to===p.id?18:12;
        if(p.dispossessed>0||p.cool>0&&p.team===b.last||p.diveTime>0&&!b.shot)continue;
        // The man a lofted pass is meant for lets it drop to his chest instead of heading it on.
        const waits=g.pass?.to===p.id&&g.pass.lob&&!g.pass.cross&&b.vz<0;
        if(d<radius&&z<=(keeper?KEEPER_REACH:waits?FOOT_REACH:HEAD_REACH))candidates.push({p,t,z,d,keeper});
      }
      candidates.sort((a,c)=>a.t-c.t||a.d-c.d);
      if(candidates.length){
        const {p,t,z,keeper}=candidates[0],impactX=oldX+t*vx,impactY=oldY+t*vy;
        const incoming=Math.hypot(b.vx,b.vy),hardShot=!!b.shot;
        if(hardShot&&!(keeper&&incoming<215&&p.diveTime<=0)){
          // A block takes energy out and sends the shot back out of goal.
          const [fx,fy]=unit(b.vx,b.vy),side=clamp(((impactY-p.y)*fx-(impactX-p.x)*fy)/12,-1,1);
          const push=incoming*(keeper?.44:.32),angle=side*1.24;
          b.owner=null;b.x=impactX;b.y=impactY;b.z=z;b.vz=Math.abs(b.vz)*.24+10;
          b.vx=push*(-fx*Math.cos(angle)-fy*Math.sin(angle));b.vy=push*(-fy*Math.cos(angle)+fx*Math.sin(angle));
          b.spin=0;b.lock=.13;b.last=p.team;b.lastPlayer=p.id;b.shot=false;b.finesse=false;b.offside=null;
          if(keeper){p.cool=.38;if(!p.diveTime){p.motion='block';p.motionTime=.34;}emit(g,'save',{x:impactX,y:impactY});}else{p.motion='block';p.motionTime=.34;}
          g.message=keeper?'SAVE · LOOSE BALL':'SHOT BLOCKED';
        }else if(!keeper&&z>FOOT_REACH)header(g,p,impactX,impactY,z);
        else{if(hardShot)emit(g,'save',{x:impactX,y:impactY});receive(g,p,impactX,impactY);}
      }
    }
  }
  if(b.x<0||b.x>W){
    const off=Math.abs(b.y-H/2),z=b.z||0,frame=off<GOAL_HALF+2.5&&z<CROSSBAR+2.5&&(off>GOAL_HALF-1.5||z>CROSSBAR-1);
    if(frame){
      // Off the woodwork: back into play, still live.
      b.owner=null;g.pass=null;b.spin=0;b.finesse=false;
      const bar=z>CROSSBAR-1&&off<GOAL_HALF-1.5;b.x=b.x<0?2:W-2;b.vx=-b.vx*.5;b.vy=b.vy*.6+(bar?0:(b.y<H/2?-1:1)*35);b.vz=bar?-Math.abs(b.vz)*.4:b.vz;
      b.lock=.08;b.shot=false;b.offside=null;g.message=bar?'OFF THE BAR':'OFF THE POST';emit(g,'post',{x:b.x,y:b.y});
    }else if(off<GOAL_HALF&&z<CROSSBAR){
      const scorer=b.x>W?0:1;
      const lastTouched=b.lastPlayer>=0?g.players[b.lastPlayer]:null;
      const ownGoal=lastTouched&&lastTouched.team!==scorer;
      const sp=ownGoal?null:lastTouched;
      g.score[scorer]++;g.phase='goal';g.pause=2;g.message=`GOAL · ${scorer===0?'CORAL':'SKY'}`;
      emit(g,'goal',{team:scorer,x:Math.round(b.x),y:Math.round(b.y),z:Math.round(b.z||0),ownGoal:!!ownGoal,scorerId:sp?.id??-1,scorerName:ownGoal?`${lastTouched.name} (OG)`:(sp?.name||''),scorerNumber:ownGoal?0:(sp?.n||0),vx:Math.round(b.vx),vy:Math.round(b.vy)});
      emit(g,'whistle',{kind:'goal'});
      resetPositions(g,1-scorer);
    }else{const defending=b.x<0?0:1,miss=b.shot?(z>=CROSSBAR?'OVER THE BAR':'WIDE'):null;if(miss)emit(g,'miss');
      if(b.last===defending)setupSetPiece(g,'corner',1-defending,b.x,b.y);
      else{setupSetPiece(g,'goalkick',defending,b.x,b.y);if(miss)g.message=miss;}}
  }else if(b.y<0||b.y>H)setupSetPiece(g,'throwin',1-b.last,b.x,b.y);
  if(g.aiTick>1.1)g.aiTick=0;
}
