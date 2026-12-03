import test from 'node:test';
import assert from 'node:assert/strict';
import {createMatchAudio} from '../public/audio.js';

function replaceGlobal(t,key,value){
  const original=Object.getOwnPropertyDescriptor(globalThis,key);
  Object.defineProperty(globalThis,key,{value,configurable:true});
  t.after(()=>{if(original)Object.defineProperty(globalThis,key,original);else delete globalThis[key];});
}
function fixture(t){
  const starts=[],gains=[];
  const param=()=>({setValueAtTime(){},exponentialRampToValueAtTime(){},linearRampToValueAtTime(v){this.peak=v;},setTargetAtTime(v){this.target=v;}});
  const node=()=>({connect(){},disconnect(){}});
  const source=()=>({...node(),frequency:param(),start(time){starts.push(time);},stop(){}});
  class Context{
    state='running';currentTime=0;sampleRate=8000;
    createBuffer(){return {getChannelData:()=>new Float32Array(16)};}
    createGain(){const gain=param();gains.push(gain);return {...node(),gain};}
    createBiquadFilter(){return {...node(),frequency:param()};}
    createBufferSource(){return source();}
    createOscillator(){return source();}
  }
  const prefs=new Map();replaceGlobal(t,'AudioContext',Context);
  replaceGlobal(t,'localStorage',{getItem:k=>prefs.get(k),setItem:(k,v)=>prefs.set(k,v)});
  return {audio:createMatchAudio(),starts,gains};
}
test('audio is a no-op without Web Audio and tolerates missing events and blocked storage',t=>{
  replaceGlobal(t,'AudioContext',undefined);replaceGlobal(t,'webkitAudioContext',undefined);
  replaceGlobal(t,'localStorage',{getItem(){throw Error();},setItem(){throw Error();}});
  const audio=createMatchAudio();audio.unlock();audio.update({});audio.update({events:[{seq:1,type:'goal'}]});
  audio.setMuted(true);assert.equal(audio.muted,true);audio.reset();
});
test('first snapshot establishes the baseline, and overlapping or older events never replay',t=>{
  const {audio,starts}=fixture(t);assert.equal(starts.length,0);
  audio.unlock();assert.equal(starts.length,1); // Looping bed only.
  const touch=seq=>({seq,type:'touch'}),update=(...seqs)=>audio.update({events:seqs.map(touch)});
  update(16,17,18);assert.equal(starts.length,1);
  update(17,18,19);update(19);update(17);assert.equal(starts.length,2);
  update(25,26);assert.equal(starts.length,4);
  audio.reset();update(0);update(0,1);assert.equal(starts.length,5);
});
test('silent and pre-gesture snapshots also advance the cursor and mute persists',t=>{
  const {audio,starts}=fixture(t),game={events:[]};audio.update(game);
  for(const seq of [1,2]){game.events.push({seq,type:'goal'});audio.update(game);}
  assert.deepEqual(starts,[]);audio.unlock();audio.update(game);assert.equal(starts.length,1);
  audio.setMuted(true);assert.equal(createMatchAudio().muted,true);
  game.events.push({seq:3,type:'goal'});audio.update(game);audio.setMuted(false);audio.update(game);
  game.events.push({seq:4,type:'touch'});audio.update(game,false);audio.update(game);
  assert.equal(starts.length,1);
  game.events.push({seq:5,type:'touch'});audio.update(game);assert.equal(starts.length,2);
});
test('match cues schedule voices, kick strength changes gain, and the final whistle has three blasts',t=>{
  const {audio,starts,gains}=fixture(t);audio.unlock();audio.update({});
  let seq=0;
  function play(type,extra){const before=starts.length;audio.update({events:[{seq:++seq,type,...extra}]});return starts.slice(before);}
  for(const type of ['touch','header','tackle','goal','save','post','miss','card'])assert.ok(play(type).length,type);
  play('kick',{power:0});const soft=gains.at(-2).peak;play('kick',{power:1});assert.ok(gains.at(-2).peak>soft);
  for(const kind of ['kickoff','foul','offside','restart'])assert.equal(new Set(play('whistle',{kind})).size,1);
  assert.equal(new Set(play('whistle',{kind:'full'})).size,3);
});
test('crowd rises in either final third and fades on pause, full time and leaving',t=>{
  const {audio,gains}=fixture(t);audio.unlock();const bed=gains[1];
  const at=(x,live=true,phase='playing')=>audio.update({ball:{x},phase},live);
  at(525);const midfield=bed.target;assert.ok(midfield>0);
  at(200);const attack=bed.target;assert.ok(attack>midfield);
  at(525);at(900);assert.equal(bed.target,attack);
  at(900,false);assert.equal(bed.target,0);
  at(525);at(525,true,'ended');assert.equal(bed.target,0);
  at(900);audio.reset();assert.equal(bed.target,0);
});
