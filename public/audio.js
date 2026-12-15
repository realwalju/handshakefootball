import {W} from './engine.js';

// Each match gets its own sequence baseline, including matches joined in progress.
export function createMatchAudio(){
  let ctx,master,crowd,noiseBuffer,lastSeq=null,bedLevel=0,muted=false;
  try{muted=localStorage.getItem('touchline-muted')==='1';}catch{}

  function noise(frequency){
    const source=ctx.createBufferSource(),filter=ctx.createBiquadFilter();
    source.buffer=noiseBuffer;source.loop=true;filter.type='bandpass';filter.frequency.value=frequency;
    source.connect(filter);return {source,output:filter};
  }
  function unlock(){
    const Context=globalThis.AudioContext||globalThis.webkitAudioContext;
    if(!Context||muted)return;
    if(!ctx){
      ctx=new Context();master=ctx.createGain();master.gain.value=.6;master.connect(ctx.destination);
      noiseBuffer=ctx.createBuffer(1,ctx.sampleRate*2,ctx.sampleRate);
      const samples=noiseBuffer.getChannelData(0);
      for(let i=0;i<samples.length;i++)samples[i]=Math.random()*2-1;
      const bed=noise(640);crowd=ctx.createGain();crowd.gain.value=bedLevel;
      bed.output.connect(crowd);crowd.connect(master);bed.source.start();
    }
    if(ctx.state==='suspended'||ctx.state==='interrupted')ctx.resume().catch(()=>{});
  }
  function setBed(level){
    if(level===bedLevel)return;bedLevel=level;
    if(crowd)crowd.gain.setTargetAtTime(level,ctx.currentTime,.35);
  }
  function setMuted(value){
    muted=!!value;
    try{localStorage.setItem('touchline-muted',muted?'1':'0');}catch{}
    if(master)master.gain.setTargetAtTime(muted?0:.6,ctx.currentTime,.015);
  }
  function voice(source,output,time,length,volume,attack=.007){
    const amp=ctx.createGain();output.connect(amp);amp.connect(master);
    amp.gain.setValueAtTime(0,time);amp.gain.linearRampToValueAtTime(volume,time+attack);
    amp.gain.exponentialRampToValueAtTime(.0001,time+length);
    source.onended=()=>{source.disconnect();if(output!==source)output.disconnect();amp.disconnect();};
    source.start(time);source.stop(time+length);
  }
  function tone(time,hz,end,length,volume,type='sine',attack){
    const osc=ctx.createOscillator();osc.type=type;osc.frequency.setValueAtTime(hz,time);
    osc.frequency.exponentialRampToValueAtTime(end,time+length);voice(osc,osc,time,length,volume,attack);
  }
  function wash(time,hz,length,volume,attack){
    const {source,output}=noise(hz);voice(source,output,time,length,volume,attack);
  }
  function whistle(time,length){
    tone(time,2140,2060,length,.105);tone(time,2230,2160,length,.065);
  }
  function play(e,suppressWhistle=false){
    const t=ctx.currentTime;
    switch(e.type){
      case 'whistle':
        if(e.kind==='full'){whistle(t,.24);whistle(t+.34,.24);whistle(t+.69,.78);}
        else if(e.kind==='penalty'){whistle(t,.52);wash(t+.08,680,1.25,.52,.18);}
        else whistle(t,.28);
        break;
      case 'card':{
        const sentOff=e.color==='red'||e.color==='second-yellow';
        if(!suppressWhistle)whistle(t,sentOff?.58:.43);
        wash(t+.05,580,sentOff?1.4:.95,sentOff?.55:.36,.15);
        break;
      }
      case 'kick':{
        const power=Math.max(0,Math.min(1,e.power??.5));
        tone(t,106+48*power,43,.12+.08*power,.15+.31*power);
        wash(t,e.finesse?1380:900,e.finesse?.13:.085,(e.finesse?.1:.06)+.13*power);break;
      }
      case 'touch': tone(t,96,53,.085,.12);break;
      case 'header': tone(t,175,76,.115,.2,'triangle');break;
      case 'tackle': wash(t,e.slide?820:1050,e.slide?.32:.26,e.slide?.36:.32,.025);break;
      case 'goal': wash(t,2600,.18,.23);wash(t,840,2.3,.78,.35);break;
      case 'post':
        tone(t,680,420,.36,.24,'triangle',.004);
        tone(t,1020,760,.28,.14,'sine',.004);
        wash(t,550,.85,.38,.12);break;
      case 'save': case 'miss':
        wash(t,550,.87,.42,.13);tone(t,180,115,.64,.09,'triangle',.13);break;
    }
  }
  function update(game,live=true){
    const events=game.events||[],first=lastSeq===null;
    if(first)lastSeq=-Infinity;
    const fresh=[];
    for(const e of events){
      if(!(e.seq>lastSeq))continue;lastSeq=e.seq;
      fresh.push(e);
    }
    const hadWhistle=fresh.some(e=>e.type==='whistle');
    if(!first&&live&&!muted&&ctx?.state==='running')for(const e of fresh)play(e,hadWhistle&&e.type==='card');
    const x=game.ball?.x;
    const finalThird=x<W/3||x>2*W/3;
    setBed(!live||game.phase==='ended'?0:(finalThird ? .105 : .065));
  }
  function reset(){lastSeq=null;setBed(0);}
  return {unlock,update,reset,setMuted,get muted(){return muted;}};
}
