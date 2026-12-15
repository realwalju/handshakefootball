import {W,H,createGame,step,action,findPassTarget,bestDefenderForSwitch,shotPreview} from './engine.js';
const $=id=>document.getElementById(id),canvas=$('pitch'),ctx=canvas.getContext('2d');
const COLORS=['#ff836b','#8acbea'];let game=createGame(),mode='lobby',team=0,session=null,stream=null,connected=false,onlineStatus='waiting',lastPacket=0,lastTime=0,accumulator=0,chargeStart=0,chargeAction='',noticeUntil=0,lastMessage='',inputBusy=false;
const keys=new Set(),touch={x:0,y:0,sprint:false,duel:false},controller={index:null,x:0,y:0,sprint:false,duel:false,buttons:[],chargeBtn:null,rsCool:0,rsLatched:false},renderPositions=new Map(),ballTrail=[];
let input={x:0,y:0,sprint:false,duel:false},lastGoalEvent=null,lastFoulAt=0;const ox=75,oy=60;canvas.width=2400;canvas.height=1600;ctx.scale(2,2);
let requestedView='2d',view3D=null,loading3D=null,cameraMode='follow';
let audio=null,hudSeq=null,momentUntil=0,haveSnapshot=false;
// Audio is optional on older browsers and hosts that only serve the original asset list.
if(globalThis.AudioContext||globalThis.webkitAudioContext)import('./audio.js').then(({createMatchAudio})=>{
  audio=createMatchAudio();
  const button=$('muteButton');
  function showMute(){button.ariaPressed=String(audio.muted);button.textContent=audio.muted?'Sound off':'Sound on';}
  function unlock(){try{audio.unlock();}catch{button.hidden=true;}}
  button.hidden=false;showMute();
  button.onclick=()=>{audio.setMuted(!audio.muted);showMute();unlock();};
  for(const event of ['pointerdown','pointerup','keydown'])document.addEventListener(event,unlock,true);
  if(navigator.userActivation?.hasBeenActive)unlock();
  if(haveSnapshot)audio.update(game,mode==='practice'||connected&&onlineStatus==='connected');
}).catch(()=>{});
function cpuOptions(duration,difficulty){
  return {duration:[180,300,480].includes(Number(duration))?Number(duration):180,difficulty:['easy','normal','hard'].includes(difficulty)?difficulty:'normal'};
}
let cpu=cpuOptions();
try{const saved=JSON.parse(localStorage.getItem('touchline-cpu'));cpu=cpuOptions(saved?.duration,saved?.difficulty);}catch{}
function matchClock(clock,duration=180){
  const seconds=Math.ceil(Math.max(0,Math.min(clock??duration,duration)));
  return `${String(Math.floor(seconds/60)).padStart(2,'0')}:${String(seconds%60).padStart(2,'0')}`;
}
const clubs=['CORAL FC','SKY UNITED'];
function messageMoment(message,kickTeam){
  if(/^GOAL(?:$|\s*[·!])/i.test(message)){
    const scorer=message.includes('CORAL')?0:message.includes('SKY')?1:1-kickTeam;
    return clubs[scorer]?'GOAL · '+clubs[scorer]:'GOAL';
  }
  if(/^HALF[ -]?TIME/.test(message))return 'HALF TIME';
  if(/^FULL[ -]?TIME/.test(message))return 'FULL TIME';
  if(/^RED CARD/.test(message))return message;
  if(/^YELLOW CARD/.test(message))return message;
  if(/^FOUL/.test(message))return 'FOUL · FREE KICK';
  if(/^PENALTY/.test(message))return 'PENALTY';
  if(/^CORNER/.test(message))return 'CORNER KICK';
  if(/^THROW/.test(message))return 'THROW-IN';
  return ['OFFSIDE','PENALTY','YELLOW CARD','RED CARD'].includes(message)?message:'';
}
const whistleMoments={offside:'OFFSIDE',foul:'FOUL · FREE KICK',penalty:'PENALTY',full:'FULL TIME'};
function presentMatch(live){
  haveSnapshot=true;audio?.update(game,live);
  let moment=game.message!==lastMessage?messageMoment(game.message,game.kickTeam):'';
  let cardKind='',cardColor='',sub='';
  const first=hudSeq===null;hudSeq??=-Infinity;
  for(const e of game.events||[]){
    if(!(e.seq>hudSeq))continue;hudSeq=e.seq;if(first)continue;
    if(e.type==='goal'){
      moment='GOAL · '+clubs[e.team];
      lastGoalEvent=e;
      if(e.scorerName)sub=(e.scorerNumber?`#${e.scorerNumber} `:'')+e.scorerName;
    }
    else if(e.type==='card'){
      cardColor=e.color||'yellow';
      cardKind=(e.color==='red'||e.color==='second-yellow')?'red':'yellow';
      moment=((e.color==='red'||e.color==='second-yellow')?'RED CARD':'YELLOW CARD')+(e.number?` · #${e.number}`:'');
      sub=[e.name,e.reason].filter(Boolean).join(' · ');
      lastFoulAt=performance.now();
    }
    else if(e.type==='foul'){lastFoulAt=performance.now();}
    else if(e.type==='whistle'&&whistleMoments[e.kind]&&(!moment||e.kind==='full'))moment=whistleMoments[e.kind];
  }
  lastMessage=game.message;
  if(moment){
    const banner=$('moment');banner.textContent=moment;
    const teamIdx=clubs.findIndex(club=>moment.endsWith(club));
    banner.dataset.team=String(teamIdx);
    const isRed=cardKind==='red'||moment.startsWith('RED CARD');
    const isYellow=cardKind==='yellow'||moment.startsWith('YELLOW CARD');
    banner.dataset.card=isRed?'red':isYellow?'true':'false';
    banner.hidden=true;void banner.offsetWidth;banner.hidden=false;momentUntil=performance.now()+2400;
    const overlay=$('momentOverlay');
    if(overlay){
      const showOverlay=moment.startsWith('GOAL')||isRed||isYellow;
      if(showOverlay){
        $('momentHeading').textContent=moment;
        $('momentSub').textContent=sub;
        overlay.dataset.team=teamIdx>=0?String(teamIdx):'';
        overlay.dataset.card=isRed?(cardColor==='second-yellow'?'second-yellow':'red'):isYellow?'yellow':'';
        const cardEl=$('momentCard');
        cardEl.hidden=!(isRed||isYellow);
        cardEl.dataset.color=cardColor||(isRed?'red':'yellow');
        overlay.hidden=true;void overlay.offsetWidth;overlay.hidden=false;
      }else overlay.hidden=true;
    }
  }
}
function resetPresentation(){
  audio?.reset();haveSnapshot=false;hudSeq=null;lastMessage='';momentUntil=noticeUntil=lastFoulAt=0;lastGoalEvent=null;ballTrail.length=0;
  $('moment').hidden=$('matchNotice').hidden=true;
  if($('momentOverlay'))$('momentOverlay').hidden=true;
  if($('setPieceHint'))$('setPieceHint').hidden=true;
}
function updateViewUI(){const active=!!view3D&&requestedView==='3d';canvas.hidden=active;$('pitch3d').hidden=!active;$('view2dButton').ariaPressed=String(!active);$('view3dButton').ariaPressed=String(active);$('cameraButton').hidden=!active;$('viewHint').textContent=active?'3D match · same controls':'Try a new angle. Same match, same controls.';}
function unavailable3D(){view3D?.dispose?.();view3D=null;requestedView='2d';$('view3dButton').disabled=true;updateViewUI();$('viewHint').textContent='3D could not start in this browser. You can keep playing in 2D.';}
async function chooseView(value){requestedView=value;if(value==='2d'){updateViewUI();return;}if(typeof WebGL2RenderingContext==='undefined'){unavailable3D();return;}if(!view3D){$('viewHint').textContent='Getting the 3D pitch ready…';try{loading3D??=import('./view-3d.js').then(module=>module.create3DView($('pitch3d'),unavailable3D));view3D=await loading3D;}catch{unavailable3D();return;}}updateViewUI();}
$('view2dButton').onclick=()=>chooseView('2d');$('view3dButton').onclick=()=>chooseView('3d');
$('cameraButton').onclick=()=>{
  cameraMode={follow:'sideline',sideline:'wide',wide:'follow'}[cameraMode];
  view3D?.setCameraMode(cameraMode);
  $('cameraButton').textContent='Camera: '+({follow:'broadcast',sideline:'sideline',wide:'full pitch'})[cameraMode];
};
function matchLayout(playing){document.querySelector('.app').classList.toggle('playing',playing);if(playing)window.scrollTo({top:0,behavior:'instant'});}
let transport='sse',networkError=null;
async function configureNetwork(){const r=await fetch('/api/config');const data=await r.json();if(!r.ok)throw new Error(data.error||'Connection failed');transport=data.transport==='poll'?'poll':'sse';networkError=null;}
const networkReady=location.protocol==='file:'?Promise.resolve():configureNetwork().catch(e=>{networkError=e;});
const deadzone=value=>{const magnitude=Math.abs(Number(value)||0);return magnitude<.16?0:Math.sign(value)*Math.min(1,(magnitude-.16)/.84);};
function readInput(){
  let x=(keys.has('d')||keys.has('arrowright')?1:0)-(keys.has('a')||keys.has('arrowleft')?1:0),y=(keys.has('s')||keys.has('arrowdown')?1:0)-(keys.has('w')||keys.has('arrowup')?1:0);
  if(controller.x||controller.y){x=controller.x;y=controller.y;}
  if(touch.x||touch.y){x=touch.x;y=touch.y;}
  return {x,y,sprint:keys.has('shift')||touch.sprint||controller.sprint,duel:keys.has('c')||touch.duel||controller.duel};
}
function hasPossession(){
  const activeId=game.selected[team];
  if(game.phase==='setpiece'&&game.setPiece?.team===team)return true;
  if(game.ball.owner===activeId||game.pass?.team===team)return true;
  if(game.ball.owner!==null&&game.players[game.ball.owner]?.team===team)return true;
  return false;
}
function setController(pad){
  if(!pad){if(controller.chargeBtn!==null){chargeStart=0;chargeAction='';}if(controller.index!==null)$('controllerStatus').textContent='Controller disconnected';controller.index=null;controller.x=controller.y=0;controller.sprint=false;controller.duel=false;controller.rsLatched=false;controller.rsCool=0;controller.buttons=[];controller.chargeBtn=null;return;}
  if(controller.index!==pad.index){controller.index=pad.index;controller.rsLatched=false;controller.rsCool=0;controller.buttons=[];$('controllerStatus').textContent=`Controller connected · ${pad.id||'Gamepad'}`;if(mode!=='lobby')notify('CONTROLLER CONNECTED');}
}
function pollController(now){
  if(typeof navigator.getGamepads!=='function')return;
  const pads=[...navigator.getGamepads()].filter(Boolean);let pad=pads.find(item=>item.index===controller.index);
  if(!pad)pad=pads.find(item=>item.mapping==='standard')||pads[0];setController(pad);if(!pad)return;
  const pressed=index=>!!pad.buttons?.[index]?.pressed,justPressed=index=>pressed(index)&&!controller.buttons[index];
  if($('help').open||$('cpuSetup').open){controller.x=controller.y=0;controller.sprint=false;controller.duel=false;controller.buttons=Array.from(pad.buttons||[],button=>!!button.pressed);return;}
  let x=deadzone(pad.axes?.[0]),y=deadzone(pad.axes?.[1]);
  if(pressed(14))x=-1;if(pressed(15))x=1;if(pressed(12))y=-1;if(pressed(13))y=1;
  const magnitude=Math.hypot(x,y);if(magnitude>1){x/=magnitude;y/=magnitude;}
  controller.x=x;controller.y=y;controller.sprint=pressed(7);controller.duel=pressed(6);input=readInput();

  // Right stick: directional smart switch off-ball, body feint on-ball (latched until neutral)
  const rx=deadzone(pad.axes?.[2]),ry=deadzone(pad.axes?.[3]),rMag=Math.hypot(rx,ry);
  if(rMag<.25)controller.rsLatched=false;
  if(rMag>.48&&!controller.rsLatched&&now>controller.rsCool&&mode!=='lobby'){
    controller.rsLatched=true;controller.rsCool=now+260;
    if(game.ball.owner===game.selected[team])sendAction('skill',.6,rx,ry);
    else sendAction('switch',.5,rx,ry);
  }

  // LB/L1: Smart ball-relative switch (never inherit left-stick movement)
  if(justPressed(4))sendAction('switch',.55,0,0);
  // B/Circle: Standing tackle off-ball (or lob/clear if holding)
  if(justPressed(1)){if(!hasPossession())sendAction('tackle');else sendAction('lob',.65);}

  // Standard EA FC / eFootball face buttons with charge support:
  // A/Cross (0): Pass | Y/Triangle (3): Through | RB/R1 (5): Lob/Cross | X/Square (2): Shoot on-ball / Slide Tackle off-ball
  const mapBtn={0:'pass',3:'through',5:'lob',2:hasPossession()?'shoot':'slide'};
  if(controller.chargeBtn===null&&!chargeStart&&mode!=='lobby'){
    for(const btn of [2,0,3,5]){
      if(justPressed(btn)){
        const act=mapBtn[btn];
        if(act==='slide'){sendAction('slide',.75);}
        else{controller.chargeBtn=btn;chargeAction=act;chargeStart=now;}
        break;
      }
    }
  }else if(controller.chargeBtn!==null&&!pressed(controller.chargeBtn)){
    const maxMs=chargeAction==='shoot'?820:650;
    const pwr=Math.min(1,Math.max(.18,.18+(now-chargeStart)/maxMs));
    sendAction(chargeAction,pwr);
    controller.chargeBtn=null;chargeStart=0;chargeAction='';
  }
  controller.buttons=Array.from(pad.buttons||[],button=>!!button.pressed);
}
function uiStatus(label,live=false){$('status').textContent=label;$('statusDot').classList.toggle('live',live);}
async function api(path,data={},auth=true){const u=new URL(path,location.href);if(auth&&session)u.searchParams.set('room',session.room);const ctrl=new AbortController(),timeout=setTimeout(()=>ctrl.abort(),8000);try{const r=await fetch(u,{method:'POST',signal:ctrl.signal,headers:{'Content-Type':'application/json',...(auth&&session?{Authorization:`Bearer ${session.token}`}:{})},body:JSON.stringify(data)});const v=await r.json();if(!r.ok)throw Object.assign(new Error(v.error||'Connection failed'),{status:r.status});return v;}finally{clearTimeout(timeout);}}
function notify(message){$('matchNotice').textContent=message;$('matchNotice').hidden=false;noticeUntil=performance.now()+2500;}
function sendAction(kind,power=.55,ax=input.x,ay=input.y){
  if(mode==='lobby')return;
  if(mode==='practice'){action(game,team,kind,ax,ay,power,input.duel);return;}
  if(!connected)return;
  api('/api/action',{kind,x:ax,y:ay,power,modifier:input.duel}).catch(e=>notify(e.message));
}
function clearInput(){keys.clear();touch.x=touch.y=0;touch.sprint=false;touch.duel=false;controller.x=controller.y=0;controller.sprint=false;controller.duel=false;controller.chargeBtn=null;input=readInput();chargeStart=0;chargeAction='';$('stick').style.transform='';if(mode==='online')api('/api/input',input).catch(()=>{});}
function enterPractice(){leave(false);mode='practice';matchLayout(true);team=0;game=createGame(cpu);game.bot=[false,true];presentMatch(true);renderPositions.clear();$('lobby').hidden=true;$('leaveButton').hidden=false;$('roomBanner').hidden=true;uiStatus('PLAY VS CPU',true);}
function connect(s){resetPresentation();session=s;mode='online';matchLayout(true);team=s.team;connected=false;onlineStatus='waiting';renderPositions.clear();try{sessionStorage.setItem('touchline-session',JSON.stringify(s));}catch{}$('lobby').hidden=true;$('leaveButton').hidden=false;$('roomBanner').hidden=false;$('roomCode').textContent=s.room;$('roomHint').textContent='Share the code with your opponent.';uiStatus('CONNECTING');
  if(transport==='poll'){syncRoom();return;}
  stream=new EventSource(`/api/events?room=${encodeURIComponent(s.room)}&token=${encodeURIComponent(s.token)}`);
  stream.onmessage=e=>applySnapshot(JSON.parse(e.data));
  stream.onerror=()=>{connected=false;uiStatus('RECONNECTING');notify('Connection lost. Reconnecting… Match paused.');};
}
function applySnapshot(data){if(haveSnapshot&&game.phase==='ended'&&data.game.phase!=='ended')resetPresentation();game=data.game;lastPacket=performance.now();connected=true;onlineStatus=data.status;presentMatch(data.status==='connected');uiStatus(data.status==='connected'?'LIVE MATCH':data.status==='waiting'?'WAITING FOR RIVAL':'MATCH PAUSED',data.status==='connected');$('roomHint').textContent=data.status==='waiting'?'Waiting for your opponent to join.':data.status==='paused'?'Opponent disconnected. The match is paused.':'You are '+(team===0?'Coral FC · attack right →':'Sky United · attack left ←');if(data.rematch?.[team])$('rematchButton').textContent='Waiting for rival…';}
async function syncRoom(){if(inputBusy||mode!=='online'||!session)return;inputBusy=true;const activeSession=session;try{const data=await api('/api/sync',input);if(session===activeSession&&mode==='online')applySnapshot(data);}catch(e){if(session!==activeSession)return;connected=false;uiStatus('RECONNECTING');if(e.status===404||e.status===403){leave();$('error').textContent=e.message;}}finally{inputBusy=false;}}
async function startRoom(join=false){$('error').textContent='';if(location.protocol==='file:'){notify('Play vs CPU is available offline. Run the included project for online rooms.');$('error').textContent='Online rooms require the included Node server.';return;}
  $('createButton').disabled=true;$('joinForm').querySelector('button').disabled=true;
  try{await networkReady;if(networkError)await configureNetwork();const s=await api(join?'/api/join':'/api/create',join?{room:$('roomInput').value}:{},false);connect(s);}catch(e){$('error').textContent=e.message;}finally{$('createButton').disabled=false;$('joinForm').querySelector('button').disabled=false;}
}
function leave(showLobby=true){if(stream){stream.close();stream=null;}if(session){api('/api/leave').catch(()=>{});session=null;}try{sessionStorage.removeItem('touchline-session');}catch{}mode='lobby';matchLayout(false);connected=false;clearInput();resetPresentation();accumulator=0;if(showLobby){game=createGame();renderPositions.clear();$('lobby').hidden=false;$('roomBanner').hidden=true;$('leaveButton').hidden=true;$('rematchButton').hidden=true;$('matchNotice').hidden=true;uiStatus('READY TO PLAY');}}
$('createButton').onclick=()=>startRoom();$('joinForm').onsubmit=e=>{e.preventDefault();startRoom(true);};$('leaveButton').onclick=()=>leave();
$('practiceButton').onclick=()=>{$('cpuDuration').value=String(cpu.duration);$('cpuDifficulty').value=cpu.difficulty;$('cpuSetup').showModal();};
$('closeSetup').onclick=()=>$('cpuSetup').close();
$('cpuForm').onsubmit=e=>{e.preventDefault();cpu=cpuOptions($('cpuDuration').value,$('cpuDifficulty').value);try{localStorage.setItem('touchline-cpu',JSON.stringify(cpu));}catch{}$('cpuSetup').close();enterPractice();};
$('rematchButton').onclick=()=>{if(mode==='practice')enterPractice();else api('/api/rematch').catch(e=>notify(e.message));};
$('copyButton').onclick=async()=>{const link=new URL(location.href);link.search='';link.searchParams.set('room',session.room);if(requestedView==='3d')link.searchParams.set('view','3d');try{await navigator.clipboard.writeText(link.href);$('copyButton').textContent='Invite copied ✓';setTimeout(()=>$('copyButton').textContent='Copy invite ↗',2000);}catch{notify(`Share room code: ${session.room}`);}};
$('matchHelp').onclick=$('helpButton').onclick=()=>{clearInput();$('help').showModal();};$('closeHelp').onclick=()=>$('help').close();
document.querySelector('.brand').onclick=e=>{e.preventDefault();if(mode==='lobby')window.scrollTo({top:0,behavior:'smooth'});else notify('Use Leave match to return to the lobby.');};
const chargeKeys={j:'pass',l:'through',i:'lob',k:'shoot'};
addEventListener('keydown',e=>{
  if(e.target.matches('input,select')||e.key===' '&&e.target.matches('button')||$('help').open||$('cpuSetup').open)return;
  const k=e.key.toLowerCase();
  if(['arrowup','arrowdown','arrowleft','arrowright',' ','shift'].includes(k))e.preventDefault();
  keys.add(k);input=readInput();if(e.repeat)return;
  if(k==='q')sendAction('switch',.55,0,0);
  else if(k==='e')sendAction('tackle');
  else if(k===' ')sendAction(hasPossession()?'skill':'slide',.75);
  else if(chargeKeys[k]&&mode!=='lobby'&&!chargeStart){chargeAction=chargeKeys[k];chargeStart=performance.now();}
});
addEventListener('keyup',e=>{
  const k=e.key.toLowerCase();keys.delete(k);input=readInput();
  if(chargeKeys[k]&&chargeStart&&chargeAction===chargeKeys[k]){
    const maxMs=chargeAction==='shoot'?820:650;
    const pwr=Math.min(1,Math.max(.18,.18+(performance.now()-chargeStart)/maxMs));
    sendAction(chargeAction,pwr);chargeStart=0;chargeAction='';
  }
});
addEventListener('blur',clearInput);document.addEventListener('visibilitychange',()=>{if(document.hidden)clearInput();});
const joystick=$('joystick');let pointer=null;
function joystickMove(e){if(e.pointerId!==pointer)return;const r=joystick.getBoundingClientRect(),dx=e.clientX-r.left-r.width/2,dy=e.clientY-r.top-r.height/2,d=Math.hypot(dx,dy),scale=Math.min(1,36/(d||1));touch.x=dx*scale/36;touch.y=dy*scale/36;$('stick').style.transform=`translate(${dx*scale}px,${dy*scale}px)`;input=readInput();}
joystick.onpointerdown=e=>{e.preventDefault();pointer=e.pointerId;joystick.setPointerCapture(pointer);joystickMove(e);};joystick.onpointermove=joystickMove;
function releaseJoystick(){pointer=null;touch.x=touch.y=0;$('stick').style.transform='';input=readInput();}joystick.onpointerup=releaseJoystick;joystick.onpointercancel=releaseJoystick;
for(const button of document.querySelectorAll('[data-action]')){
  button.onpointerdown=e=>{
    e.preventDefault();button.setPointerCapture(e.pointerId);input=readInput();
    const act=button.dataset.action;
    if(['shoot','pass','through','lob'].includes(act)){if(chargeStart)return;chargeAction=act;chargeStart=performance.now();}
    else sendAction(act==='skill'&&!hasPossession()?'slide':act,.55,act==='switch'?0:input.x,act==='switch'?0:input.y);
  };
  button.onpointerup=e=>{
    e.preventDefault();const act=button.dataset.action;
    if(chargeStart&&chargeAction===act){
      const maxMs=act==='shoot'?820:650;
      sendAction(act,Math.min(1,Math.max(.18,.18+(performance.now()-chargeStart)/maxMs)));
      chargeStart=0;chargeAction='';
    }
  };
  button.onpointercancel=()=>{if(chargeAction===button.dataset.action){chargeStart=0;chargeAction='';}};
}
$('duelTouch').onpointerdown=e=>{e.preventDefault();e.target.setPointerCapture(e.pointerId);touch.duel=true;};
for(const k of ['onpointerup','onpointercancel'])$('duelTouch')[k]=()=>touch.duel=false;
$('sprintTouch').onpointerdown=e=>{e.preventDefault();e.target.setPointerCapture(e.pointerId);touch.sprint=true;};for(const k of ['onpointerup','onpointercancel'])$('sprintTouch')[k]=()=>touch.sprint=false;
setInterval(()=>{input=readInput();if(mode==='online'&&transport==='poll'){syncRoom();return;}if(mode==='online'&&connected&&!inputBusy){inputBusy=true;api('/api/input',input).catch(()=>{connected=false;}).finally(()=>inputBusy=false);}},50);
function line(x1,y1,x2,y2,color='#c7dec682',width=1.7){ctx.strokeStyle=color;ctx.lineWidth=width;ctx.beginPath();ctx.moveTo(x1,y1);ctx.lineTo(x2,y2);ctx.stroke();}
function circle(x,y,r,fill,stroke,width=1.5){ctx.beginPath();ctx.arc(x,y,r,0,Math.PI*2);if(fill){ctx.fillStyle=fill;ctx.fill();}if(stroke){ctx.strokeStyle=stroke;ctx.lineWidth=width;ctx.stroke();}}
function pitch(){
  ctx.clearRect(0,0,1200,800);ctx.fillStyle='#1d3934';ctx.fillRect(0,0,1200,800);
  for(let i=0;i<20;i++){ctx.fillStyle=i%2?'#28463c':'#27443c';ctx.fillRect(ox+i*W/20,oy,W/20,H);}
  ctx.fillStyle='#325344';ctx.fillRect(ox-24,oy-24,W+48,16);ctx.fillRect(ox-24,oy+H+8,W+48,16);
  ctx.font='bold 8px Arial';ctx.textAlign='center';ctx.fillStyle='#9fb48a';for(let i=0;i<5;i++){ctx.fillText(i%2?'MAKE THE PLAY':'TOUCHLINE DUEL',ox+95+i*215,oy-13);ctx.fillText(i%2?'TOUCHLINE DUEL':'READ THE GAME',ox+95+i*215,oy+H+19);}
  ctx.save();ctx.translate(ox,oy);ctx.strokeStyle='#c7dec682';ctx.lineWidth=1.7;ctx.strokeRect(0,0,W,H);line(W/2,0,W/2,H);circle(W/2,H/2,91,null,'#c7dec682');circle(W/2,H/2,3,'#c7dec6');
  ctx.strokeRect(0,138,165,404);ctx.strokeRect(W-165,138,165,404);ctx.strokeRect(0,248,55,184);ctx.strokeRect(W-55,248,55,184);circle(110,340,2.4,'#c7dec6');circle(W-110,340,2.4,'#c7dec6');
  ctx.beginPath();ctx.arc(110,340,91,-.93,.93);ctx.stroke();ctx.beginPath();ctx.arc(W-110,340,91,Math.PI-.93,Math.PI+.93);ctx.stroke();
  for(const x of [0,W]){const gx=x===0?-24:W;ctx.fillStyle='#b5c3b516';ctx.fillRect(gx,303.4,24,73.2);ctx.strokeStyle='#dae3d6aa';ctx.strokeRect(gx,303.4,24,73.2);for(let y=308;y<376;y+=10)line(gx,y,gx+24,y,'#dce9dd22',.7);for(let z=6;z<24;z+=6)line(gx+z,303.4,gx+z,376.6,'#dce9dd22',.7);}
  ctx.restore();ctx.fillStyle='#a6bd9644';ctx.textAlign='left';ctx.font='8px Arial';ctx.fillText('CORAL FC   →',ox,oy+H+43);ctx.textAlign='right';ctx.fillText('←   SKY UNITED',ox+W,oy+H+43);
}
function draw(now){
  const active=game.players[game.selected[team]];
  if(mode!=='lobby'&&game.phase==='playing'){
    const b=game.ball,spd=Math.hypot(b.vx||0,b.vy||0);
    if(spd>160||Math.abs(b.spin||0)>.08||(b.z||0)>8){
      const prev=ballTrail[ballTrail.length-1];
      if(!prev||Math.hypot(b.x-prev.x,b.y-prev.y)>6)ballTrail.push({x:b.x,y:b.y,z:b.z||0,spin:b.spin||0,finesse:!!b.finesse,t:now});
      if(ballTrail.length>14)ballTrail.shift();
    }else if(ballTrail.length&&spd<35)ballTrail.length=0;
  }else if(game.phase==='setpiece'||mode==='lobby')ballTrail.length=0;
  while(ballTrail.length&&now-ballTrail[0].t>420)ballTrail.shift();
  if(view3D&&requestedView==='3d'){try{view3D.render(game,{team,mode,input,chargeStart,chargeAction,now});}catch{unavailable3D();}}
  if(!(view3D&&requestedView==='3d')){
    pitch();const fade=mode==='lobby'?.65:1;ctx.globalAlpha=fade;
    if(mode!=='lobby'&&active&&(game.ball.owner===active.id||(game.phase==='setpiece'&&game.setPiece?.team===team))){
      const d=Math.hypot(input.x,input.y)||1,dx=input.x||(!input.y?active.fx:0),dy=input.y||(!input.x?active.fy:0);
      const target=chargeAction==='shoot'?null:findPassTarget(game,active,chargeAction||'pass',dx,dy,chargeStart?Math.min(1,.18+(now-chargeStart)/650):.18);
      if(game.setPiece)circle(ox+game.setPiece.targetX,oy+game.setPiece.targetY,8,null,'#ffdf6a',2);
      ctx.setLineDash([5,6]);
      if(chargeAction==='shoot'&&!['throwin','corner'].includes(game.setPiece?.kind)){
        const preview=shotPreview(game,active,game.setPiece?.kind==='penalty'?(game.setPiece.aimY||input.y||0):input.y,chargeStart?Math.min(1,.18+(now-chargeStart)/820):.55,input.duel),pts=preview?.points;
        if(pts?.length>1){
          ctx.strokeStyle=preview.finesse?'#ffe066dd':'#d5f581aa';ctx.lineWidth=preview.finesse?2:1.5;
          ctx.beginPath();ctx.moveTo(ox+pts[0].x,oy+pts[0].y);
          for(let i=1;i<pts.length;i++)ctx.lineTo(ox+pts[i].x,oy+pts[i].y);
          ctx.stroke();
          const last=pts[pts.length-1];circle(ox+last.x,oy+last.y,3.2,preview.finesse?'#ffe066':'#d5f581');
        }
      }else if(target)line(ox+active.x,oy+active.y,ox+target.x,oy+target.y,'#d5f581aa',1.4);
      else line(ox+active.x,oy+active.y,ox+active.x+dx/d*65,oy+active.y+dy/d*65,'#d5f58188',1);
      ctx.setLineDash([]);
    }
    if(now-lastFoulAt<2000&&game.lastFoul){
      const fFade=1-(now-lastFoulAt)/2000;
      ctx.save();ctx.globalAlpha*=fFade;
      line(ox+game.lastFoul.x-10,oy+game.lastFoul.y+2,ox+game.lastFoul.x+10,oy+game.lastFoul.y-2,'#8b6d46aa',3);
      circle(ox+game.lastFoul.x,oy+game.lastFoul.y,18+10*(1-fFade),null,'#ffcf4888',1.6);
      ctx.restore();
    }
    if(game.phase==='goal'&&lastGoalEvent){
      const pulse=(now%700)/700,gx=ox+(lastGoalEvent.x??game.ball.x),gy=oy+(lastGoalEvent.y??game.ball.y);
      circle(gx,gy,12+pulse*26,null,lastGoalEvent.team===0?'#ff9e78aa':'#8acbeaaa',2*(1-pulse*.6));
    }
    if(ballTrail.length>1){
      for(let i=1;i<ballTrail.length;i++){
        const p0=ballTrail[i-1],p1=ballTrail[i],a=i/ballTrail.length;
        const col=p1.finesse?`rgba(255,224,102,${(a*.65).toFixed(2)})`:Math.abs(p1.spin)>.14?`rgba(165,245,190,${(a*.55).toFixed(2)})`:`rgba(250,249,232,${(a*.35).toFixed(2)})`;
        line(ox+p0.x,oy+p0.y-p0.z*.5,ox+p1.x,oy+p1.y-p1.z*.5,col,1.2+a*2);
      }
    }
    const nextDef=mode!=='lobby'&&game.phase==='playing'&&game.pass?.team!==team&&game.ball.owner!==active?.id?(bestDefenderForSwitch(game,team,game.selected[team])?.id??null):null;
  if(game.referee){
    const r=game.referee,x=ox+r.x,y=oy+r.y;
    circle(x,y+3,8,'#07191155');circle(x,y,7,'#23202b','#fff477',2);
    if(r.signalTime>0){
      const lift=r.card?Math.min(1,(1.65-r.signalTime)/.28):1;
      const hx=x+r.point*(7+6*lift),hy=y-(6+10*lift);
      line(x,y,hx,hy,'#fff',2);
      if(r.card){ctx.fillStyle=r.red?'#ff3434':'#ffda27';ctx.fillRect(hx-3,hy-8,6,9);}
    }
  }
    for(const p of [...game.players].sort((a,b)=>a.y-b.y)){
      if(p.sentOff)continue;
      let v=renderPositions.get(p.id);if(!v||Math.hypot(v.x-p.x,v.y-p.y)>120)v={x:p.x,y:p.y};const blend=mode==='online'?.55:1;v.x+=(p.x-v.x)*blend;v.y+=(p.y-v.y)*blend;renderPositions.set(p.id,v);
      const celebrating=p.celebrate||(game.phase==='goal'&&lastGoalEvent?.scorerId===p.id);
      const bounce=celebrating?Math.abs(Math.sin(now*.012+p.id))*6:0;
      const x=ox+v.x,y=oy+v.y-bounce,selected=mode!=='lobby'&&p.id===game.selected[team],opponent=mode==='online'&&p.id===game.selected[1-team];
      ctx.save();ctx.translate(x,y);circle(1,5+bounce,11,'#07191155');
      if(selected){circle(0,0,15,null,'#d5f581',2);ctx.fillStyle='#d5f581';ctx.beginPath();ctx.moveTo(-4,-24);ctx.lineTo(4,-24);ctx.lineTo(0,-18);ctx.fill();}
      else if(p.id===nextDef){circle(0,0,14,null,'#7be0ff88',1.4);}
      if(opponent)circle(0,0,14,null,'#ffffff66',1);
      circle(0,0,9,p.n===1?'#e4c76f':COLORS[p.team],'#112c30',1.5);line(p.fx*5,p.fy*5,p.fx*10,p.fy*10,'#172d34',2.8);
      if(p.yellows>0){ctx.fillStyle='#f2ce55';ctx.fillRect(7,-11,4,6);}
      if(p.motionTime>0&&p.motion==='header')circle(0,-4,13,null,'#f0e5a7',1.5);
      if(p.motionTime>0&&p.motion==='dive')circle(0,(p.diveDir||1)*9,11,null,'#d6ecca',1.5);
      if(p.motionTime>0&&p.motion==='slide')circle(0,0,14,null,'#ff836b',1.6);
      if(celebrating&&game.phase==='goal'&&lastGoalEvent?.scorerId===p.id)circle(0,0,13,null,'#ffe066',1.6);
      ctx.font='bold 8px Arial';ctx.textAlign='center';ctx.textBaseline='middle';ctx.fillStyle='#142b30';ctx.fillText(p.n,0,1);
      if(selected){ctx.fillStyle='#10251c';ctx.fillRect(-13,19,26,3);ctx.fillStyle='#d5f581';ctx.fillRect(-13,19,26*p.stamina,3);}ctx.restore();
    }
    const b=game.ball,z=Math.max(0,b.z||0),x=ox+b.x,y=oy+b.y-z*.5;circle(x+1.5,oy+b.y+2,3.7,'#001b1955');circle(x,y,3.2+Math.min(z*.025,1.7),'#faf9e8','#182d2c',.9);circle(x+.4,y-.3,1,'#405249');ctx.globalAlpha=1;
    if(chargeStart&&mode!=='lobby'&&active){const maxMs=chargeAction==='shoot'?820:650,power=Math.min(1,.18+(now-chargeStart)/maxMs);ctx.fillStyle='#10211d';ctx.fillRect(ox+active.x-25,oy+active.y-38,50,5);ctx.fillStyle=chargeAction==='shoot'?(input.duel?'#ffe066':power>.82?'#ff5a4f':power>.5?'#ffbb55':'#66f08a'):'#7be0ff';ctx.fillRect(ox+active.x-25,oy+active.y-38,50*power,5);}
  }
  drawRadar();
  $('scoreA').textContent=game.score[0];$('scoreB').textContent=game.score[1];$('clock').textContent=matchClock(game.clock,game.duration);
  if($('redA'))$('redA').textContent=game.stats?.reds?.[0]?'🟥'.repeat(game.stats.reds[0]):'';
  if($('redB'))$('redB').textContent=game.stats?.reds?.[1]?'🟥'.repeat(game.stats.reds[1]):'';
  if(mode!=='lobby'){
    $('playerLabel').innerHTML=`<i class="selected-icon"></i> ${team===0?'CORAL':'SKY'} · #${active.n} ${active.role}`;
    $('eventLabel').textContent=active.duel?(active.id===game.ball.owner?'SHIELD':'JOCKEY'):game.pass?.queue&&game.pass.team===team?'ONE TOUCH':active.controlTime>0?'FIRST TOUCH · NEXT ACTION CAN BE QUEUED':game.message;
    const spHint=$('setPieceHint');
    if(spHint){
      if(game.phase==='setpiece'&&game.setPiece&&game.setPiece.team===team){
        const t=game.setPiece.kind;
        spHint.textContent=t==='goalkick'?'GOAL KICK · J/A PASS · I/RB LONG':t==='throwin'?'THROW-IN · AIM WITH STICK/WASD · J/A SHORT · I/RB LONG':t==='corner'?'CORNER KICK · AIM INTO BOX · I/RB CROSS · J/A SHORT':t==='penalty'?'PENALTY · AIM CORNER · HOLD K / X TO SHOOT':'FREE KICK · AIM · K/X SHOOT · I/RB LOFT · J/A PASS';
        spHint.hidden=false;
      }else spHint.hidden=true;
    }
    let persistent='';if(mode==='online'&&!connected)persistent='RECONNECTING · MATCH PAUSED';else if(mode==='online'&&onlineStatus==='waiting')persistent=`ROOM ${session.room} · WAITING FOR YOUR RIVAL`;else if(mode==='online'&&onlineStatus==='paused')persistent='OPPONENT DISCONNECTED · MATCH PAUSED';else if(game.phase!=='playing'&&!messageMoment(game.message,game.kickTeam))persistent=game.message;
    if(now>momentUntil){$('moment').hidden=true;if($('momentOverlay'))$('momentOverlay').hidden=true;}
    if(persistent){if($('matchNotice').textContent!==persistent)$('matchNotice').textContent=persistent;$('matchNotice').hidden=false;}else if(now>noticeUntil)$('matchNotice').hidden=true;
    $('rematchButton').hidden=game.phase!=='ended';if(game.phase!=='ended')$('rematchButton').textContent='Play again ↗';
  }
}
function frame(now){const elapsed=Math.min((now-lastTime)/1000,.1);lastTime=now;pollController(now);input=readInput();if(mode==='practice'){accumulator+=elapsed;let n=0;while(accumulator>=1/60&&n++<6){step(game,[input,{}],1/60);accumulator-=1/60;}presentMatch(true);}else accumulator=0;if(mode==='online'&&connected&&now-lastPacket>3000){connected=false;uiStatus('RECONNECTING');}if(mode==='online'&&haveSnapshot&&!connected)audio?.update(game,false);draw(now);requestAnimationFrame(frame);}
const room=new URLSearchParams(location.search).get('room');if(room)$('roomInput').value=room.slice(0,6).toUpperCase();
try{const s=JSON.parse(sessionStorage.getItem('touchline-session'));if(s?.token&&s.room&&location.protocol!=='file:')networkReady.then(()=>{if(!networkError)connect(s);else $('error').textContent=networkError.message;});}catch{}
updateViewUI();if(new URLSearchParams(location.search).get('view')!=='2d'&&typeof WebGL2RenderingContext!=='undefined')chooseView('3d');
requestAnimationFrame(frame);

function drawRadar(){
  const radar=$('radar');radar.hidden=mode==='lobby'||game.phase==='goal'||!view3D||requestedView!=='3d';if(radar.hidden)return;
  const c=radar.getContext('2d'),sx=210/W,sy=136/H;
  c.clearRect(0,0,210,136);c.fillStyle='#10281fdf';c.fillRect(0,0,210,136);c.strokeStyle='#b7cbb280';c.lineWidth=1;c.strokeRect(1,1,208,134);c.beginPath();c.moveTo(105,0);c.lineTo(105,136);c.stroke();c.beginPath();c.arc(105,68,18,0,Math.PI*2);c.stroke();
  for(const p of game.players){if(p.sentOff)continue;c.beginPath();c.arc(p.x*sx,p.y*sy,p.id===game.selected[team]?3.7:2.3,0,Math.PI*2);c.fillStyle=p.id===game.selected[team]?'#d5f581':COLORS[p.team];c.fill();}
  c.beginPath();c.arc(game.ball.x*sx,game.ball.y*sy,2.3,0,Math.PI*2);c.fillStyle='#fff';c.fill();
}
