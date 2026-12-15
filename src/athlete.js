// Realistic procedural footballer: one smooth skinned mesh per player on a
// 17-bone skeleton, sculpted from lofted cross-sections with athletic
// proportions, and a per-player texture atlas (kit, name and number, face,
// hair, socks, boots) so every player is a single draw call. Everything is
// generated in code; no downloaded models or images.
import * as THREE from 'three';
import {W,H} from '../public/engine.js';

const SCALE=.1,MODEL_SCALE=1.04;
export const TEAM_KITS=[
  {shirt:'#ef6d55',shade:'#c9503d',trim:'#17233f',shorts:'#17233f',socks:'#ef6d55',band:'#17233f',number:'#ffffff',outline:'#17233f',pattern:'sash'},
  {shirt:'#8ccbec',shade:'#64aed6',trim:'#f4f7fa',shorts:'#f4f7fa',socks:'#8ccbec',band:'#13324c',number:'#13324c',outline:'#f4f7fa',pattern:'pinstripe'}
];
export const KEEPER_KITS=[
  {shirt:'#e3c04f',shade:'#bf9b2f',trim:'#1d1d1d',shorts:'#1d1d1d',socks:'#e3c04f',band:'#1d1d1d',number:'#1d1d1d',outline:'#e3c04f',pattern:'plain',gloves:'#f2f2f2'},
  {shirt:'#79cf5a',shade:'#58a83e',trim:'#14231a',shorts:'#14231a',socks:'#79cf5a',band:'#14231a',number:'#14231a',outline:'#79cf5a',pattern:'plain',gloves:'#ff7a2f'}
];
const OFFICIAL={shirt:'#ffde31',shade:'#dcac20',trim:'#191b23',shorts:'#171923',socks:'#171923',band:'#ffe837',pattern:'official'};
const SKIN_TONES=['#f0c7a6','#e1ad86','#c88c63','#a96c46','#8b5536','#613c25','#d9a27a'];
const HAIR_COLORS=['#1b1512','#2e211a','#4a3324','#6b4a2f','#a8794a','#d9b77a','#3a2a22'];
const HAIR_STYLES=['crop','top','buzz','curly','crop','long','bald','top'];
const BOOT_COLORS=['#161616','#f3f3f3','#ff6b2c','#2d6bff','#d4ff3c','#e23a5b','#161616','#f3f3f3'];
const SURNAMES=[
  ['MARLOW','DUARTE','KESSLER','ADEBAYO','VIDAL','HOLM','OKORO','FONTAINE','BRANDT','SILVA','RENNER'],
  ['ASHBY','MORENO','LINDQVIST','OSEI','CALVO','HARTMANN','DIALLO','PRICE','NAKAMURA','FERRO','QUINN']
];
const hash=(n,s=0)=>{const v=Math.sin(n*127.1+s*311.7)*43758.5453;return v-Math.floor(v);};
const pick=(list,n,s)=>list[Math.floor(hash(n,s)*list.length)%list.length];
export function playerLook(player){
  const id=player.id??0,team=player.team??0,keeper=player.n===1;
  return {
    kit:player.role==='REF'?OFFICIAL:keeper?KEEPER_KITS[team]:TEAM_KITS[team],keeper,number:player.n??id%11+1,
    name:SURNAMES[Math.abs(team)%2][(player.n??1)-1]??'PLAYER',
    skin:pick(SKIN_TONES,id,1),hair:pick(HAIR_COLORS,id,2),style:pick(HAIR_STYLES,id,3),boots:pick(BOOT_COLORS,id,4),
    build:.97+hash(id,5)*.07
  };
}

// ---------- skeleton (metres, bind pose with identity rotations) ----------
// Bone rotations keep the sign conventions the game's animation code uses:
// negative x swings a leg/arm forward, positive x bends a knee.
const BONES=[
  ['rig',-1,[0,0,0]],['hips',0,[0,.95,0]],['spine',1,[0,.12,0]],['chest',2,[0,.22,0]],['neck',3,[0,.21,0]],['head',4,[0,.09,0]],
  ['upperArmL',3,[.2,.18,0]],['forearmL',6,[0,-.29,0]],['handL',7,[0,-.26,0]],
  ['upperArmR',3,[-.2,.18,0]],['forearmR',9,[0,-.29,0]],['handR',10,[0,-.26,0]],
  ['thighL',1,[.095,-.03,0]],['shinL',12,[0,-.43,0]],['footL',13,[0,-.41,0]],
  ['thighR',1,[-.095,-.03,0]],['shinR',15,[0,-.43,0]],['footR',16,[0,-.41,0]]
];
const B=Object.fromEntries(BONES.map(([name],i)=>[name,i]));
const BIND=(()=>{const out=[];BONES.forEach(([,parent,p],i)=>{const base=parent<0?[0,0,0]:out[parent];out[i]=[base[0]+p[0],base[1]+p[1],base[2]+p[2]];});return out;})();
const HIP_Y=BONES[B.hips][2][1];

// ---------- texture atlas layout (512 x 512 canvas pixels: x, y, w, h) ----------
const ATLAS=512;
const REGION={
  shirt:[0,0,512,224],sleeve:[0,224,256,64],shorts:[256,224,256,64],socks:[0,288,256,64],
  boots:[256,288,128,64],gloves:[384,288,128,64],skin:[0,352,128,64],face:[128,352,256,128],hair:[384,352,128,128]
};
const ROUGHNESS={shirt:.72,sleeve:.72,shorts:.66,socks:.86,boots:.34,gloves:.62,skin:.52,face:.52,hair:.78};

// ---------- geometry ----------
// A loft is a tube through elliptical cross-sections. Each section carries
// skin weights, so joints bend smoothly instead of showing separate parts.
// u runs around the tube (0 = +x side, .25 = back/bottom, .75 = front/top) so
// texture text reads correctly from outside; v runs along it.
function loft(sections,{seg=16,axis='y',region='skin',capStart=null,capEnd=null,uRange=[0,1],phase=0}={}){
  const pos=[],uv=[],si=[],sw=[],idx=[],n=sections.length,[rx0,ry0,rw,rh]=REGION[region];
  // Inset v slightly so mipmaps never sample a neighbouring atlas region.
  // UVs stay 4 px inside their region; paint spills only 2 px, so no part ever samples a neighbour.
  const iu=4/rw,iv=4/rh,mapUV=(u,v)=>[(rx0+(iu+(uRange[0]+u*(uRange[1]-uRange[0]))*(1-2*iu))*rw)/ATLAS,1-(ry0+(1-(iv+v*(1-2*iv)))*rh)/ATLAS];
  let total=0;const lengths=[0];
  for(let i=1;i<n;i++){const a=sections[i-1].c,b=sections[i].c;total+=Math.hypot(b[0]-a[0],b[1]-a[1],b[2]-a[2])||.001;lengths.push(total);}
  const weights=w=>{const list=[...w].sort((a,b)=>b[1]-a[1]).slice(0,4),sum=list.reduce((s,x)=>s+x[1],0)||1;while(list.length<4)list.push([0,0]);return list.map(([b,x])=>[b,x/sum]);};
  const push=(p,u,v,w)=>{pos.push(...p);uv.push(...mapUV(u,v));const ww=weights(w);si.push(...ww.map(x=>x[0]));sw.push(...ww.map(x=>x[1]));};
  sections.forEach((s,i)=>{
    const v=total?lengths[i]/total:0;
    for(let j=0;j<=seg;j++){
      const u=j/seg,t=-(u+phase)*Math.PI*2,ca=Math.cos(t),sa=Math.sin(t),bump=s.bump?s.bump(u,v):0;
      const rx=s.rx*(1+bump),rz=(s.rz??s.rx)*(1+bump),tilt=(s.tilt||0)*sa; // tilt>0 raises the front
      push(axis==='y'?[s.c[0]+ca*rx,s.c[1]+tilt,s.c[2]+sa*rz]:[s.c[0]+ca*rx,s.c[1]+sa*rz,s.c[2]+tilt],u,v,s.w);
    }
  });
  const row=seg+1;
  for(let i=0;i<n-1;i++)for(let j=0;j<seg;j++){const a=i*row+j,b=a+1,c=a+row,d=c+1;idx.push(a,b,c,b,d,c);}
  const cap=(i,offset,first)=>{
    const s=sections[i],center=pos.length/3,c=[s.c[0]+(offset[0]||0),s.c[1]+(offset[1]||0),s.c[2]+(offset[2]||0)];
    push(c,.62,first?0:1,s.w);
    for(let j=0;j<seg;j++){const a=i*row+j,b=a+1;if(first)idx.push(center,b,a);else idx.push(center,a,b);}
  };
  if(capStart)cap(0,capStart,true);if(capEnd)cap(n-1,capEnd,false);
  const geometry=new THREE.BufferGeometry();
  geometry.setAttribute('position',new THREE.Float32BufferAttribute(pos,3));
  geometry.setAttribute('uv',new THREE.Float32BufferAttribute(uv,2));
  geometry.setAttribute('skinIndex',new THREE.Uint16BufferAttribute(si,4));
  geometry.setAttribute('skinWeight',new THREE.Float32BufferAttribute(sw,4));
  geometry.setIndex(idx);
  orientOutward(geometry,sections,axis);geometry.computeVertexNormals();weldSeam(geometry,n,row);
  return geometry;
}
// Flip triangle winding if the first face points into the tube.
function orientOutward(geometry,sections,axis){
  const p=geometry.attributes.position,index=geometry.index.array,[a,b,c]=[index[0],index[1],index[2]];
  const va=new THREE.Vector3().fromBufferAttribute(p,a),vb=new THREE.Vector3().fromBufferAttribute(p,b),vc=new THREE.Vector3().fromBufferAttribute(p,c);
  const normal=vb.clone().sub(va).cross(vc.clone().sub(va)),center=new THREE.Vector3(...sections[0].c),radial=va.clone().sub(center);
  if(axis==='y')radial.y=0;else radial.z=0;
  if(normal.dot(radial)<0){for(let i=0;i<index.length;i+=3){const t=index[i+1];index[i+1]=index[i+2];index[i+2]=t;}}
}
// The u=0 and u=1 columns share positions; average their normals so no seam line shows.
function weldSeam(geometry,n,row){
  const normal=geometry.attributes.normal;
  for(let i=0;i<n;i++){const a=i*row,b=a+row-1;for(let k=0;k<3;k++){const m=(normal.array[a*3+k]+normal.array[b*3+k])/2;normal.array[a*3+k]=normal.array[b*3+k]=m;}}
}
function ellipsoid(center,radii,bone,region,seg=10){
  const rings=[];for(let i=0;i<=6;i++){const t=-Math.PI/2+i/6*Math.PI;rings.push({c:[center[0],center[1]+Math.sin(t)*radii[1],center[2]],rx:Math.max(.002,Math.cos(t)*radii[0]),rz:Math.max(.002,Math.cos(t)*radii[2]),w:[[bone,1]]});}
  return loft(rings,{seg,region});
}
function merge(parts){
  let vertices=0;for(const g of parts)vertices+=g.attributes.position.count;
  const out={position:new Float32Array(vertices*3),normal:new Float32Array(vertices*3),uv:new Float32Array(vertices*2),skinIndex:new Uint16Array(vertices*4),skinWeight:new Float32Array(vertices*4)},index=[];
  let offset=0;
  for(const g of parts){
    for(const [name,size] of [['position',3],['normal',3],['uv',2],['skinIndex',4],['skinWeight',4]])out[name].set(g.attributes[name].array,offset*size);
    for(const i of g.index.array)index.push(i+offset);offset+=g.attributes.position.count;g.dispose();
  }
  const geometry=new THREE.BufferGeometry();
  geometry.setAttribute('position',new THREE.BufferAttribute(out.position,3));geometry.setAttribute('normal',new THREE.BufferAttribute(out.normal,3));
  geometry.setAttribute('uv',new THREE.BufferAttribute(out.uv,2));geometry.setAttribute('skinIndex',new THREE.BufferAttribute(out.skinIndex,4));
  geometry.setAttribute('skinWeight',new THREE.BufferAttribute(out.skinWeight,4));geometry.setIndex(index);
  return geometry;
}
const blend=(a,b,t)=>[[a,1-t],[b,t]];
const lerp=(a,b,t)=>a+(b-a)*t;

function buildBody(look){
  const parts=[],k=look.build,keeper=look.keeper;
  // Torso and shirt: V-shaped athletic chest, narrower waist, slight flare at the hem.
  const torso=[[.83,.182,.13,B.hips,B.hips,0],[.88,.176,.125,B.hips,B.hips,0],[.95,.164,.117,B.hips,B.spine,.2],[1.07,.15,.106,B.hips,B.spine,.7],[1.19,.162,.114,B.spine,B.chest,.45],
    [1.31,.178*k,.126,B.spine,B.chest,.9],[1.41,.194*k,.118,B.chest,B.chest,0],[1.465,.18*k,.1,B.chest,B.chest,0],[1.5,.13,.084,B.chest,B.neck,.15],[1.535,.07,.064,B.chest,B.neck,.5]];
  parts.push(loft(torso.map(([y,rx,rz,a,b,t])=>({c:[0,y,y>1.2&&y<1.45?.008:0],rx,rz,w:blend(a,b,t)})),{seg:28,region:'shirt'}));
  // Neck and head (face texture, jaw, cheekbones, rounded skull).
  parts.push(loft([[1.47,.056,.058,B.chest,B.neck,.3],[1.53,.055,.057,B.neck,B.neck,0],[1.585,.057,.06,B.neck,B.head,.6]].map(([y,rx,rz,a,b,t])=>({c:[0,y,-.004],rx,rz,w:blend(a,b,t)})),{seg:14,region:'skin'}));
  const head=[[1.56,.035,.042,.028],[1.575,.055,.066,.022],[1.6,.068,.083,.014],[1.635,.075,.092,.01],[1.675,.08,.099,.008],[1.715,.082,.101,.004],[1.75,.078,.096,0],[1.785,.066,.083,-.004],[1.81,.046,.06,-.006],[1.825,.022,.03,-.006]];
  parts.push(loft(head.map(([y,rx,rz,z])=>({c:[0,y,z],rx,rz,w:[[B.head,1]]})),{seg:24,region:'face',capStart:[0,-.004,.004],capEnd:[0,.006,-.004]}));
  for(const side of [-1,1])parts.push(ellipsoid([side*.08,1.69,-.004],[.012,.026,.018],B.head,'skin',8));
  parts.push(loft([[.088,1.676,.009,.007],[.1,1.655,.013,.01],[.108,1.642,.012,.011],[.104,1.632,.009,.006]].map(([z,y,rx,ry])=>({c:[0,y,z],rx,rz:ry,w:[[B.head,1]]})),{seg:8,axis:'z',region:'skin',capEnd:[0,-.002,.004]}));
  // Hair: a shell over the skull, lower at the back than at the hairline.
  if(look.style!=='bald'){
    const lift={crop:.007,top:.007,buzz:.0035,curly:.012,long:.008}[look.style]||.007;
    const top=look.style==='top'?.022:look.style==='curly'?.012:0,low=look.style==='long'?1.62:1.665;
    const rows=[[low,.081,.097,.045],[1.705,.084,.103,.03],[1.745,.081,.099,.012],[1.78,.07,.087,0],[1.805+top*.6,.052+top*.4,.066+top*.4,0],[1.83+top,.026+top*.2,.034+top*.2,0]];
    const curly=look.style==='curly',parted=look.style==='top'||look.style==='long';
    const bump=(u,v)=>curly?.075*Math.sin(u*14*Math.PI)*Math.sin(v*14):parted?.045*Math.cos((u-.68)*Math.PI*2)*v:0;
    parts.push(loft(rows.map(([y,rx,rz,tilt])=>({c:[look.style==='top'?.013*(y-low)/.2:0,y,-.006],rx:rx+lift,rz:rz+lift,tilt,bump,w:[[B.head,1]]})),{seg:32,region:'hair',capEnd:[0,.004+top*.3,-.004]}));
  }
  // Shorts: waist and two loose legs.
  parts.push(loft([[.97,.14,.1],[.92,.15,.106],[.87,.152,.108],[.84,.13,.1]].map(([y,rx,rz])=>({c:[0,y,0],rx,rz,w:[[B.hips,1]]})),{seg:24,region:'shorts',capEnd:[0,-.018,0]}));
  for(const [side,thigh,shin,foot,upper,fore,hand] of [[1,B.thighL,B.shinL,B.footL,B.upperArmL,B.forearmL,B.handL],[-1,B.thighR,B.shinR,B.footR,B.upperArmR,B.forearmR,B.handR]]){
    const x=side*.095;
    parts.push(loft([[.89,.082,.086,.6],[.85,.097,.101,.72],[.8,.098,.101,.92],[.7,.092,.094,1]].map(([y,rx,rz,t])=>({c:[x+side*.004,y,0],rx,rz,w:blend(B.hips,thigh,t)})),{seg:16,region:'shorts',phase:side>0?0:.5}));
    // Leg: thigh muscle, knee, then the sock-covered shin with a calf.
    parts.push(loft([[.9,.085*k,.088,B.hips,thigh,.75],[.8,.08*k,.084,B.hips,thigh,.92],[.74,.077*k,.081,thigh,thigh,0],[.66,.066*k,.07,thigh,thigh,0],[.56,.054,.058,thigh,shin,.25],[.5,.05,.054,thigh,shin,.5],[.45,.05,.054,thigh,shin,.85]].map(([y,rx,rz,a,b,t])=>({c:[x,y,y<.6?.006:0],rx,rz,w:blend(a,b,t)})),{seg:16,region:'skin'}));
    parts.push(loft([[.475,.054,.058,thigh,shin,.8],[.464,.057,.06,thigh,shin,.88],[.446,.055,.06,thigh,shin,.95],[.4,.056,.066,shin,shin,0],[.31,.049,.057,shin,shin,0],[.2,.038,.043,shin,shin,0],[.12,.034,.039,shin,foot,.3],[.075,.037,.046,shin,foot,.7]].map(([y,rx,rz,a,b,t])=>({c:[x,y,y>.25&&y<.45?-.01:0],rx,rz,w:blend(a,b,t)})),{seg:16,region:'socks'}));
    // Boot, lofted heel to toe.
    parts.push(loft([[-.06,.075,.034,.04,shin,foot,.7],[-.045,.06,.043,.05,foot,foot,0],[.02,.052,.049,.045,foot,foot,0],[.09,.04,.052,.034,foot,foot,0],[.15,.028,.047,.026,foot,foot,0],[.19,.022,.034,.018,foot,foot,0]].map(([z,y,rx,ry,a,b,t])=>({c:[x,y,z],rx,rz:ry,w:blend(a,b,t)})),{seg:14,axis:'z',region:'boots',capStart:[0,0,-.012],capEnd:[0,-.004,.014]}));
    for(const z of [-.031,.065,.138])for(const width of [-.026,.026]){
      parts.push(ellipsoid([x+width,.012,z],[.012,.01,.014],foot,'boots',6));
    }
    // Arm: deltoid, biceps, forearm, then a hand (bigger gloved hands for keepers).
    const ax=side*.2,sleeveEnd=keeper?.96:1.27;
    parts.push(loft([[1.478,.04,.04,B.chest,upper,.5],[1.44,.06,.062,B.chest,upper,.8],[1.38,.058,.06,upper,upper,0],[1.28,.05,.052,upper,upper,0],[1.2,.043,.045,upper,fore,.5],[1.1,.046,.048,fore,fore,0],[1.0,.034,.037,fore,fore,0],[.945,.027,.031,fore,hand,.4]].map(([y,rx,rz,a,b,t])=>({c:[ax-side*(y>1.43?.03:0),y,0],rx,rz,w:blend(a,b,t)})),{seg:14,region:'skin',capStart:[-side*.01,.008,0]}));
    const sleeve=[[1.482,.045,.045,B.chest,upper,.45],[1.44,.066,.068,B.chest,upper,.8],[1.38,.064,.066,upper,upper,0],[1.27,.058,.06,upper,upper,0]];
    if(keeper)sleeve.push([1.2,.048,.05,upper,fore,.5],[1.1,.05,.052,fore,fore,0],[.97,.04,.043,fore,fore,0]);
    parts.push(loft(sleeve.filter(s=>s[0]>=sleeveEnd).map(([y,rx,rz,a,b,t])=>({c:[ax-side*(y>1.43?.03:0),y,0],rx,rz,w:blend(a,b,t)})),{seg:16,region:'sleeve',capStart:[-side*.014,.008,0]}));
    const g=keeper?1.35:1;
    parts.push(loft([[.95,.022*g,.03*g],[.91,.017*g,.042*g],[.87,.015*g,.04*g],[.835,.012*g,.03*g]].map(([y,rx,rz])=>({c:[ax,y,.004],rx,rz,w:[[hand,1]]})),{seg:12,region:keeper?'gloves':'skin',capEnd:[0,-.012,0]}));
  }
  return merge(parts);
}

// ---------- textures ----------
// First canvas type whose 2D context actually works (allocation can fail on some browsers).
const canvasFactory=()=>{
  const makers=[];
  if(typeof OffscreenCanvas!=='undefined')makers.push((w,h)=>new OffscreenCanvas(w,h));
  if(typeof document!=='undefined'&&document.createElement)makers.push((w,h)=>Object.assign(document.createElement('canvas'),{width:w,height:h}));
  for(const make of makers){try{if(make(4,4).getContext('2d'))return make;}catch{}}
  return null;
};
function fillRegion(ctx,name,style,pad=2){const [x,y,w,h]=REGION[name];ctx.fillStyle=style;ctx.fillRect(x-pad,y-pad,w+pad*2,h+pad*2);}
function shade(hex,amount){const c=new THREE.Color(hex);c.offsetHSL(0,0,amount);return '#'+c.getHexString();}
function paintAtlas(look,make){
  const canvas=make(ATLAS,ATLAS),ctx=canvas.getContext('2d'),kit=look.kit;
  ctx.fillStyle=look.skin;ctx.fillRect(0,0,ATLAS,ATLAS);
  // Shirt (u around the body: front at .25, back at .75; v hem -> collar).
  const [sx,sy,sw,sh]=REGION.shirt;
  const body=ctx.createLinearGradient(0,sy,0,sy+sh);body.addColorStop(0,shade(kit.shirt,.05));body.addColorStop(1,shade(kit.shirt,-.04));
  ctx.fillStyle=body;ctx.fillRect(sx-2,sy-2,sw+4,sh+4);
  ctx.save();ctx.beginPath();ctx.rect(sx,sy,sw,sh);ctx.clip();
  if(kit.pattern==='pinstripe'){ctx.fillStyle=shade(kit.shirt,-.07);for(let x=sx;x<sx+sw;x+=18)ctx.fillRect(x,sy,4,sh);}
  else if(kit.pattern==='sash'){ctx.fillStyle=kit.shade;ctx.beginPath();ctx.moveTo(sx+sw*.62,sy+sh);ctx.lineTo(sx+sw*.7,sy+sh);ctx.lineTo(sx+sw*.88,sy);ctx.lineTo(sx+sw*.8,sy);ctx.fill();}
  ctx.fillStyle=kit.shade;ctx.fillRect(sx+sw*.47,sy,sw*.06,sh);ctx.fillRect(sx,sy,sw*.03,sh);ctx.fillRect(sx+sw*.97,sy,sw*.03,sh); // side panels
  ctx.fillStyle=kit.trim;ctx.fillRect(sx,sy,sw,10);ctx.fillRect(sx,sy+sh-6,sw,6); // collar and hem
  ctx.fillStyle=kit.trim;ctx.beginPath();ctx.moveTo(sx+sw*.72,sy+10);ctx.lineTo(sx+sw*.75,sy+30);ctx.lineTo(sx+sw*.78,sy+10);ctx.fill(); // v-neck
  ctx.strokeStyle='rgba(255,255,255,.19)';ctx.lineWidth=1.5;ctx.setLineDash([3,3]);ctx.beginPath();
  for(const u of [.04,.465,.535,.96]){ctx.moveTo(sx+sw*u,sy+11);ctx.lineTo(sx+sw*u,sy+sh-7);}
  ctx.moveTo(sx,sy+sh-8);ctx.lineTo(sx+sw,sy+sh-8);ctx.stroke();ctx.setLineDash([]);
  if(kit===OFFICIAL){
    ctx.fillStyle=kit.trim;
    for(const u of [.67,.83])ctx.fillRect(sx+sw*u-11,sy+58,22,4);
  }else{
  // Original crest: a small shield with the team initial.
  const cx=sx+sw*.69,cy=sy+62;ctx.fillStyle=kit.trim;ctx.beginPath();ctx.moveTo(cx-9,cy-11);ctx.lineTo(cx+9,cy-11);ctx.lineTo(cx+9,cy+2);ctx.lineTo(cx,cy+12);ctx.lineTo(cx-9,cy+2);ctx.fill();
  ctx.fillStyle=kit.shirt;ctx.font='bold 13px Arial, sans-serif';ctx.textAlign='center';ctx.textBaseline='middle';ctx.fillText(look.kit===TEAM_KITS[1]||look.kit===KEEPER_KITS[1]?'S':'C',cx,cy);
  const number=String(look.number),font=size=>`900 ${size}px Impact, "Arial Black", "Segoe UI", sans-serif`;
  const write=(text,x,y,size,stretch=1)=>{ctx.save();ctx.translate(x,y);ctx.scale(stretch,1);ctx.font=font(size);ctx.textAlign='center';ctx.textBaseline='middle';ctx.lineJoin='round';ctx.lineWidth=size*.12;ctx.strokeStyle=kit.outline;ctx.strokeText(text,0,0);ctx.fillStyle=kit.number;ctx.fillText(text,0,0);ctx.restore();};
  write(number,sx+sw*.81,sy+66,30);                              // front number
  write(look.name,sx+sw*.25,sy+40,22,.82);                       // name across the shoulders
  write(number,sx+sw*.25,sy+118,96,.9);                          // big back number
  }
  ctx.restore();
  // Sleeves with cuff trim, shorts with a side stripe and number, socks with bands.
  fillRegion(ctx,'sleeve',kit.shirt);{const [x,y,w,h]=REGION.sleeve;ctx.fillStyle=kit.trim;ctx.fillRect(x-2,y-2,w+4,10);if(kit.pattern==='pinstripe'){ctx.fillStyle=shade(kit.shirt,-.07);for(let i=x;i<x+w;i+=18)ctx.fillRect(i,y+7,4,h-7);}}
  fillRegion(ctx,'shorts',kit.shorts);{const [x,y,w,h]=REGION.shorts;ctx.fillStyle=kit.shorts===kit.trim?kit.shirt:kit.trim;ctx.fillRect(x,y,9,h);ctx.fillRect(x+w-9,y,9,h);ctx.fillStyle=shade(kit.shorts,-.08);ctx.fillRect(x-2,y-2,w+4,7);}
  fillRegion(ctx,'socks',kit.socks);{
    const [x,y,w,h]=REGION.socks;
    ctx.fillStyle='rgba(0,0,0,.1)';for(let i=x+3;i<x+w;i+=5)ctx.fillRect(i,y,1,h);
    ctx.fillStyle=kit.band;ctx.fillRect(x-2,y+h-6,w+4,9);ctx.fillRect(x-2,y+h-17,w+4,5);
    ctx.fillStyle=shade(kit.socks,-.12);ctx.fillRect(x-2,y-2,w+4,9);
  }
  fillRegion(ctx,'boots',look.boots);{
    const [x,y,w,h]=REGION.boots,trim=shade(look.boots,look.boots==='#f3f3f3'?-.35:.24);
    ctx.fillStyle='#252930';ctx.fillRect(x+w*.15,y-2,w*.2,h+4);
    ctx.fillStyle=trim;ctx.fillRect(x+w*.045,y+10,4,h-16);ctx.fillRect(x+w*.43,y+10,4,h-16);
    ctx.strokeStyle=trim;ctx.lineWidth=2;
    for(let i=0;i<5;i++){
      ctx.beginPath();ctx.moveTo(x+w*.67,y+21+i*5);ctx.lineTo(x+w*.83,y+24+i*5);ctx.stroke();
    }
  }
  fillRegion(ctx,'gloves',kit.gloves||look.skin);{const [x,y,w,h]=REGION.gloves;ctx.fillStyle='#202020';ctx.fillRect(x-2,y-2,w+4,12);}
  fillRegion(ctx,'skin',look.skin);
  // Face: skin with soft shading, brows, eyes, nose and mouth around u=.25.
  const [fx,fy,fw,fh]=REGION.face;fillRegion(ctx,'face',look.skin);
  const jaw=ctx.createLinearGradient(0,fy+fh,0,fy+fh*.6);jaw.addColorStop(0,shade(look.skin,-.1));jaw.addColorStop(1,'rgba(0,0,0,0)');ctx.fillStyle=jaw;ctx.fillRect(fx,fy+fh*.6,fw,fh*.4);
  const at=(u,v)=>[fx+u*fw,fy+(1-v)*fh],eye=.064,front=.75;
  for(const s of [-1,1]){
    const [ex,ey]=at(front+s*eye,.5);ctx.fillStyle='#f4efe8';ctx.beginPath();ctx.ellipse(ex,ey,4.4,2.1,0,0,Math.PI*2);ctx.fill();
    ctx.fillStyle='#2b1d14';ctx.beginPath();ctx.arc(ex,ey,1.8,0,Math.PI*2);ctx.fill();
    const [bx,by]=at(front+s*eye,.585);ctx.strokeStyle=shade(look.hair,-.05);ctx.lineWidth=2.6;ctx.beginPath();ctx.moveTo(bx-6,by+1);ctx.quadraticCurveTo(bx,by-2,bx+6,by+s*.5);ctx.stroke();
  }
  {const [nx,ny]=at(front,.38);ctx.fillStyle=shade(look.skin,-.12);ctx.beginPath();ctx.ellipse(nx,ny,4,2.4,0,0,Math.PI*2);ctx.fill();
   const [mx,my]=at(front,.24);ctx.strokeStyle=shade(look.skin,-.22);ctx.lineWidth=2.2;ctx.beginPath();ctx.moveTo(mx-7,my);ctx.quadraticCurveTo(mx,my+1.6,mx+7,my);ctx.stroke();}
  fillRegion(ctx,'hair',look.hair);{
    const [x,y,w,h]=REGION.hair,highlight=shade(look.hair,.08),shadow=shade(look.hair,-.06);
    const length=look.style==='buzz'?3:look.style==='long'?22:12;
    ctx.save();ctx.beginPath();ctx.rect(x,y,w,h);ctx.clip();
    for(let i=0;i<440;i++){
      ctx.strokeStyle=hash(i,look.number)>.5?highlight:shadow;ctx.lineWidth=1;
      const px=x+hash(i,1)*w,py=y+hash(i,2)*h,endY=py+length*(.45+hash(i,3));
      ctx.beginPath();ctx.moveTo(px,py);
      ctx.quadraticCurveTo(px+(look.style==='curly'?7:2),lerp(py,endY,.5),px+length*.24,endY);ctx.stroke();
    }
    ctx.restore();
  }
  return canvas;
}
// Shared maps with the same layout for every player: roughness per material and a knit normal map on fabric.
let sharedMaps=null;
function getSharedMaps(make){
  if(sharedMaps)return sharedMaps;
  const rough=make(ATLAS,ATLAS),r=rough.getContext('2d');
  for(const [name,value] of Object.entries(ROUGHNESS)){const g=Math.round(value*255);fillRegion(r,name,`rgb(${g},${g},${g})`);}
  const normal=make(ATLAS,ATLAS),n=normal.getContext('2d');n.fillStyle='rgb(128,128,255)';n.fillRect(0,0,ATLAS,ATLAS);
  const image=n.getImageData(0,0,ATLAS,ATLAS),data=image.data;
  const fabric=new Set(['shirt','sleeve','shorts','socks']);
  for(const [name,[x0,y0,w,h]] of Object.entries(REGION)){
    if(!fabric.has(name)&&name!=='hair')continue;
    for(let y=y0;y<y0+h;y++)for(let x=x0;x<x0+w;x++){
      // Knit: alternating diagonal loops; hair: vertical strands.
      const dx=name==='hair'?Math.sin(x*2.1)*.35:Math.sin((x+((y>>1)&1)*1.5)*1.9)*.28,dy=name==='hair'?0:Math.sin(y*2.3)*.22,i=(y*ATLAS+x)*4;
      data[i]=128+dx*127;data[i+1]=128+dy*127;data[i+2]=235;
    }
  }
  n.putImageData(image,0,0);
  const texture=(c,srgb)=>{const t=new THREE.CanvasTexture(c);t.colorSpace=srgb?THREE.SRGBColorSpace:THREE.NoColorSpace;t.anisotropy=4;return t;};
  sharedMaps={roughness:texture(rough,false),normal:texture(normal,false),texture};
  return sharedMaps;
}
function contactShadowTexture(){
  const size=32,data=new Uint8Array(size*size*4);
  for(let y=0;y<size;y++)for(let x=0;x<size;x++){const d=Math.min(1,Math.hypot((x+.5)/size*2-1,(y+.5)/size*2-1)),i=(y*size+x)*4;data[i]=6;data[i+1]=18;data[i+2]=16;data[i+3]=Math.round(Math.pow(1-d,2.2)*255);}
  const t=new THREE.DataTexture(data,size,size,THREE.RGBAFormat);t.needsUpdate=true;return t;
}
let shadowTexture=null;

export function createPlayerModel(player){
  const look=playerLook(player),make=canvasFactory();
  const root=new THREE.Group();root.name=`player-${player.id}`;root.scale.setScalar(MODEL_SCALE);
  const bones=BONES.map(([name])=>Object.assign(new THREE.Bone(),{name}));
  BONES.forEach(([,parent,p],i)=>{bones[i].position.set(...p);if(parent>=0)bones[parent].add(bones[i]);});
  const geometry=buildBody(look);
  const material=new THREE.MeshStandardMaterial({color:0xffffff,roughness:.68,metalness:0});
  try{
    if(!make)throw new Error('no 2D canvas');
    const maps=getSharedMaps(make),atlas=maps.texture(paintAtlas(look,make),true);
    Object.assign(material,{map:atlas,roughnessMap:maps.roughness,normalMap:maps.normal,normalScale:new THREE.Vector2(.55,.55)});
  }catch{material.color.set(look.kit.shirt);}
  const mesh=new THREE.SkinnedMesh(geometry,material);mesh.name='athlete';mesh.castShadow=true;mesh.receiveShadow=true;
  mesh.boundingSphere=new THREE.Sphere(new THREE.Vector3(0,1,0),2.6); // covers headers and full-length dives, so culling stays safe
  mesh.add(bones[0]);root.add(mesh);root.updateMatrixWorld(true);mesh.bind(new THREE.Skeleton(bones));
  shadowTexture??=contactShadowTexture();
  const shadow=new THREE.Mesh(new THREE.PlaneGeometry(1.5,1.5),new THREE.MeshBasicMaterial({map:shadowTexture,transparent:true,opacity:.55,depthWrite:false}));
  shadow.rotation.x=-Math.PI/2;shadow.position.y=.03;shadow.renderOrder=1;root.add(shadow);
  const named=Object.fromEntries(bones.map(b=>[b.name,b]));
  const limbs=[-1,1].map(side=>{const s=side>0?'L':'R';return {side,arm:named['upperArm'+s],elbow:named['forearm'+s],hand:named['hand'+s],leg:named['thigh'+s],knee:named['shin'+s],foot:named['foot'+s]};});
  root.userData={mesh,bones:named,rig:named.rig,body:named.spine,head:named.head,shadow,limbs,look,initialized:false,jerseyNumber:player.n,
    gaitPhase:player.id*2.39996,moveBlend:0,lastSpeed:0,lastMotion:null,motionDuration:0,keeperReady:1};
  if(player.role==='REF'){
    const card=new THREE.Mesh(new THREE.BoxGeometry(.105,.155,.014),new THREE.MeshBasicMaterial({color:0xffdd00,toneMapped:false}));
    card.position.y=-.16;card.visible=false;named.handL.add(card);root.userData.card=card;
  }
  return root;
}

// ---------- animation ----------
const MOTION_DURATIONS={kick:.32,lob:.38,tackle:.4,slide:.52,feint:.34,throwin:.5,throwRelease:.34,block:.34,header:.42,dive:.5,touch:.38};
const _axis=new THREE.Vector3();
const clamp=THREE.MathUtils.clamp;
const ease=t=>t<=0?0:t>=1?1:t*t*(3-2*t);
// Kicking leg: back-swing, strike, follow-through (negative = forward).
function kickCurve(p,back,through){
  if(p<.3)return lerp(0,back,ease(p/.3));
  if(p<.55)return lerp(back,-through,ease((p-.3)/.25));
  return lerp(-through,0,ease((p-.55)/.45));
}
export function updatePlayerModel(model,player,now,dt=1/60,interpolate=false,prediction=0){
  model.visible=!player.sentOff;
  if(!model.visible)return;
  const u=model.userData,b=u.bones;
  const x=(THREE.MathUtils.clamp(player.x+player.vx*prediction,9,W-9)-W/2)*SCALE,z=(THREE.MathUtils.clamp(player.y+player.vy*prediction,9,H-9)-H/2)*SCALE;
  const follow=interpolate?1-Math.exp(-22*dt):1;
  const fresh=!u.initialized||Math.hypot(model.position.x-x,model.position.z-z)>12;
  if(fresh){model.position.set(x,0,z);u.initialized=true;model.rotation.y=Math.atan2(player.fx,player.fy);}
  else{model.position.x+=(x-model.position.x)*follow;model.position.z+=(z-model.position.z)*follow;}
  const signaling=player.role==='REF'&&player.signalTime>0;
  const direction=signaling&&player.point?Math.PI/2*player.point:Math.atan2(player.fx,player.fy),delta=direction-model.rotation.y;
  const turn=Math.atan2(Math.sin(delta),Math.cos(delta));model.rotation.y+=turn*(1-Math.exp(-14*dt));
  const mt=player.motion==='throwin'?.25:player.motionTime||0,motionType=player.motion;
  const motionEnded=mt<=0&&u.lastMotion!==null;
  const speed=Math.hypot(player.vx,player.vy),targetStride=Math.min(speed/72,1.22);
  if(motionEnded&&!speed)u.moveBlend=0;
  u.moveBlend+=(targetStride-u.moveBlend)*(1-Math.exp(-10*dt));
  // Shorter steps at walking speed, longer steps when sprinting.
  const cycle=15+Math.min(1,speed/85)*(21+player.id%4);
  u.gaitPhase+=speed/cycle*Math.PI*2*dt;
  const phase=u.gaitPhase,stride=u.moveBlend,sprint=Math.max(0,stride-.75)/.47;
  const acceleration=(speed-u.lastSpeed)/Math.max(dt,1/240);u.lastSpeed=speed;
  for(const bone of u.mesh.skeleton.bones)bone.rotation.set(0,0,0);
  u.rig.position.set(0,0,0);u.rig.quaternion.identity();b.hips.position.set(0,HIP_Y,0);
  u.shadow.position.set(0,.03,0);u.shadow.scale.set(1,1,1);
  const still=1-Math.min(1,stride),idle=now*.001+player.id;
  // Pelvis bob, drop and twist; the chest counter-rotates.
  b.hips.position.y=HIP_Y+(Math.abs(Math.cos(phase))*.035-.025)*stride;
  b.hips.rotation.y=Math.sin(phase)*.13*stride;b.hips.rotation.z=Math.cos(phase)*.035*stride+Math.sin(idle*.6)*.025*still;
  const lean=.07*stride+.07*sprint+THREE.MathUtils.clamp(acceleration/900,-.07,.1);
  b.spine.rotation.x=lean;b.spine.rotation.y=-Math.sin(phase)*.1*stride+THREE.MathUtils.clamp(turn,-.5,.5)*.25*stride;b.spine.rotation.z=-b.hips.rotation.z*.6;
  b.chest.rotation.y=-Math.sin(phase)*.07*stride;b.chest.rotation.x=Math.sin(idle*1.9)*.012*still;
  b.neck.rotation.x=-lean*.55;b.head.rotation.x=-lean*.3;b.head.rotation.y=Math.sin(idle*.37)*.18*still;
  const brace=player.duel?1:0;
  u.brace=lerp(u.brace||0,brace,1-Math.exp(-14*dt));
  const lateral=(player.vx*Math.cos(model.rotation.y)-player.vy*Math.sin(model.rotation.y))/72;
  b.hips.position.y-=.09*u.brace;
  b.spine.rotation.z-=THREE.MathUtils.clamp(turn*.26+lateral*.16,-.32,.32)*stride;
  b.spine.rotation.x+=.13*u.brace;
  b.head.rotation.y+=THREE.MathUtils.clamp(turn*.55,-.6,.6);
  const card=signaling&&player.card;
  const reach=card?clamp((1.65-player.signalTime)/.33,0,1):0;
  if(u.card){
    u.card.material.color.setHex(player.red?0xff2828:0xffdd00);
    u.card.visible=!!card&&reach>=.27;
  }
  const kickSide=player.kickFoot==='R'?-1:1;
  const curl=clamp((player.kickSpin||0)*1.65,-1,1);
  const windUp=player.charge||0;
  if(windUp){
    b.hips.rotation.y-=kickSide*.4*windUp;b.chest.rotation.y+=kickSide*.25*windUp;
    b.spine.rotation.x-=.17*windUp;
  }
  if(mt>0){
    const base=MOTION_DURATIONS[motionType]||.38;
    if(motionType!==u.lastMotion||mt>u.motionDuration)u.motionDuration=Math.max(base,mt);
    u.lastMotion=motionType;
  }else{u.lastMotion=null;u.motionDuration=0;}
  const progress=mt>0?1-Math.min(1,mt/u.motionDuration):0,motion=mt>0?Math.sin(Math.min(1,mt/u.motionDuration)*Math.PI):0;
  const progressIn=ease(progress/.24),release=ease((1-progress)/.35);
  const slide=motionType==='slide'&&mt>0?progressIn*release:0;
  const strike=motionType==='kick'||motionType==='lob';
  const whip=ease((progress-.29)/.29)*release;
  const celebrate=mt<=0&&player.celebrate;
  const celebrationTime=player.celebrationTime??1;
  const celebration=celebrate?ease(celebrationTime/.22):0;
  const celebrationStyle=player.isScorer?player.id%3:-1;
  const kneeSlide=celebrationStyle===0?celebration*ease((celebrationTime-.28)/.3):0;
  const leap=celebrationStyle===2?celebration*Math.max(0,Math.sin(Math.PI*clamp((celebrationTime-.15)/.66,0,1))):0;
  const stumble=mt<=0&&!celebrate?clamp(((player.stun||0)-.25)/.3,0,1):0;
  const wobble=stumble*Math.sin((player.stun||0)*13+player.id);
  u.keeperReady=mt>0||celebrate||stumble?0:lerp(u.keeperReady,1,1-Math.exp(-11*dt));
  const keeperReady=player.n===1&&mt<=0&&!celebrate?still*u.keeperReady:0;
  if(keeperReady){b.hips.position.y-=.12*keeperReady;b.spine.rotation.x+=.32*keeperReady;b.neck.rotation.x-=.25*keeperReady;}
  if(motion>0&&motionType==='header'){
    u.rig.position.y+=(.4/MODEL_SCALE)*motion;u.shadow.scale.setScalar(1-.25*motion);b.spine.rotation.x+=.45*motion;b.neck.rotation.x+=progress>.5?.35*motion:-.3*motion;
  }else if(motion>0&&strike){
    b.hips.position.y-=.035*motion;
    b.hips.rotation.y+=kickSide*(-.21*progressIn*release+.58*whip);
    b.chest.rotation.y-=kickSide*.27*whip+curl*.21*whip;
    b.spine.rotation.x-=(motionType==='lob'?.22:.11)*motion;
    b.spine.rotation.z+=(kickSide*.17+curl*.25)*motion;
  }else if(motion>0&&motionType==='tackle'){
    b.hips.position.y-=.16*motion;b.spine.rotation.x+=.22*motion;
  }else if(slide>0){
    b.hips.position.y=lerp(b.hips.position.y,.4,slide);
    b.hips.rotation.set(-1.15*slide,b.hips.rotation.y*(1-slide),lerp(b.hips.rotation.z,.08,slide));
    u.shadow.scale.set(1+.25*slide,1+.55*slide,1);
    b.spine.rotation.x=lerp(b.spine.rotation.x,.37,slide);b.spine.rotation.z=lerp(b.spine.rotation.z,.1,slide);
    b.chest.rotation.x=.17*slide;b.chest.rotation.z=.18*slide;
    b.neck.rotation.x=lerp(b.neck.rotation.x,.55,slide);b.head.rotation.y*=1-slide;
  }else if(motion>0&&motionType==='feint'){
    const drop=Math.sin(progress*Math.PI*2);
    b.hips.position.y-=.1*motion;b.spine.rotation.z+=drop*.36;b.hips.rotation.y+=drop*.3;
  }else if(motion>0&&motionType==='throwin'){
    b.spine.rotation.x-=.22;b.neck.rotation.x+=.12;
  }else if(motion>0&&motionType==='throwRelease'){
    b.spine.rotation.x+=.38*motion;b.neck.rotation.x-=.2*motion;
  }else if(motion>0&&motionType==='dive'){
    const diveDir=player.diveDir<0?-1:1,cos=Math.cos(model.rotation.y),sin=Math.sin(model.rotation.y),dx=-diveDir*sin,dz=diveDir*cos;
    u.rig.quaternion.setFromAxisAngle(_axis.set(dz,0,-dx),1.32*motion);
    u.rig.position.y=.34*motion;u.shadow.position.set(dx*.75*motion,.03,dz*.75*motion);u.shadow.scale.setScalar(1+.2*motion);
  }else if(celebrate){
    b.spine.rotation.x-=.12*celebration;b.neck.rotation.x-=.14*celebration;
    b.hips.position.y=lerp(b.hips.position.y,.49,kneeSlide);
    b.hips.rotation.x=-.34*kneeSlide;
    b.spine.rotation.x+=.27*kneeSlide;
    b.head.rotation.y*=1-celebration;
    u.rig.position.y=.34*leap;
    u.shadow.scale.setScalar(1-.17*leap+.18*kneeSlide);
  }else if(stumble){
    b.hips.position.y-=.075*stumble;b.hips.rotation.z+=.15*wobble;
    b.spine.rotation.x+=.19*stumble;b.spine.rotation.z-=.23*wobble;
  }
  if(motionEnded&&!celebrate&&!stumble)b.hips.position.y=HIP_Y;
  for(const {arm,leg,side,knee,elbow,foot,hand} of u.limbs){
    const offset=side>0?0:Math.PI,swing=Math.sin(phase+offset);
    // Running: thigh swing, high knee on the recovery, toe-off, arms opposite the legs.
    leg.rotation.x=swing*(.6+.22*sprint)*stride;
    knee.rotation.x=(Math.max(0,-swing)*(.78+.45*sprint)+Math.max(0,Math.cos(phase+offset))*.2)*stride;
    foot.rotation.x=-leg.rotation.x*.2-knee.rotation.x*.24+Math.max(0,swing)*.25*stride;
    leg.rotation.z=side*.02*still;
    arm.rotation.x=-swing*(.48+.2*sprint)*stride;arm.rotation.z=side*(.1+.03*stride);arm.rotation.y=-side*.08*stride;
    elbow.rotation.x=-.18-(.55+.5*sprint)*stride*(.6+.4*Math.max(0,swing));hand.rotation.x=-.1;
    // Pull the planted foot backwards relative to the pelvis, then lift the
    // heel for recovery. Solve hip and knee angles using the bind bone lengths.
    if(stride>.0001){
      const forward=(player.vx*Math.sin(model.rotation.y)+player.vy*Math.cos(model.rotation.y))/(speed||1);
      const support=Math.cos(phase+offset),lift=Math.max(0,-support);
      // Convert the cycle from pitch units to metres. At mid-stance
      // the ankle moves back at roughly the body's forward speed.
      const step=Math.min(1,stride),reach=-Math.tanh(1.55*swing)*cycle*.0102*forward;
      const drop=.84-.065*step-.085*u.brace-lift*lift*(.2+.16*sprint)*step;
      const kneeAngle=Math.acos(THREE.MathUtils.clamp((drop*drop+reach*reach-.43**2-.41**2)/(2*.43*.41),-1,1));
      const thigh=-Math.atan2(reach,drop)-Math.atan2(.41*Math.sin(kneeAngle),.43+.41*Math.cos(kneeAngle));
      const blend=Math.min(1,stride*3);
      leg.rotation.x=lerp(leg.rotation.x,thigh,blend);
      knee.rotation.x=lerp(knee.rotation.x,kneeAngle,blend);
      foot.rotation.x=-(leg.rotation.x+knee.rotation.x)+lift*.55*step;
      leg.rotation.z+=lateral*swing*.42;
    }
    if(u.brace){
      arm.rotation.z+=side*.58*u.brace;elbow.rotation.x-=.38*u.brace;
      leg.rotation.z+=side*.16*u.brace;
      const crouch=still*u.brace;
      leg.rotation.x-=.37*crouch;knee.rotation.x+=.78*crouch;foot.rotation.x-=.41*crouch;
    }
    if(windUp){
      arm.rotation.z+=side*.7*windUp;
      if(side===kickSide){
        leg.rotation.x=lerp(leg.rotation.x,.38,windUp);
        knee.rotation.x=lerp(knee.rotation.x,1.18,windUp);
        foot.rotation.x=.24*windUp;
      }
    }
    if(keeperReady){leg.rotation.x-=.38*keeperReady;knee.rotation.x+=.62*keeperReady;foot.rotation.x-=.24*keeperReady;leg.rotation.z+=side*.12*keeperReady;arm.rotation.x-=.55*keeperReady;elbow.rotation.x-=.5*keeperReady;arm.rotation.z+=side*.25*keeperReady;}
    if(motion>0){
      if(motionType==='block'){
        arm.rotation.z+=side*.7*motion;arm.rotation.x-=.35*motion;knee.rotation.x+=.22*motion;
      }else if(motionType==='header'){
        arm.rotation.z+=side*.85*motion;arm.rotation.x-=.22*motion;elbow.rotation.x=-.45*motion;
        leg.rotation.x-=.24*motion;knee.rotation.x+=.58*motion;
      }else if(motionType==='dive'){
        arm.rotation.z=side*.14*(1-motion);arm.rotation.x-=2.85*motion;elbow.rotation.x*=1-motion;
        leg.rotation.x=(side>0?.18:-.12)*motion;knee.rotation.x=(side>0?.22:.08)*motion;
      }else if(strike){
        const weight=ease(motion*2.8);
        if(side===kickSide){
          leg.rotation.x=lerp(leg.rotation.x,kickCurve(progress,.56,motionType==='lob'?1.55:1.18),weight);
          leg.rotation.y-=kickSide*(.22+Math.abs(curl)*.54)*whip;
          leg.rotation.z-=kickSide*Math.abs(curl)*.35*whip;
          const kneeFlex=1.2*ease(progress/.3)*(1-ease((progress-.3)/.23));
          knee.rotation.x=lerp(knee.rotation.x,.1+kneeFlex+.38*ease((progress-.55)/.22)*release,weight);
          foot.rotation.x=lerp(foot.rotation.x,lerp(.32,-.12,whip)+.11*Math.abs(curl)*whip,weight);
        }else{
          const bend=.23+.39*motion;
          leg.rotation.x=lerp(leg.rotation.x,-bend*.53,weight);
          leg.rotation.z=lerp(leg.rotation.z,side*.14,weight);
          knee.rotation.x=lerp(knee.rotation.x,bend,weight);
          foot.rotation.x=lerp(foot.rotation.x,-bend*.47,weight);
        }
        arm.rotation.z+=side*(side!==kickSide?.65:.38)*motion;arm.rotation.x+=(side!==kickSide?-.48:.34)*motion;
      }else if(motionType==='tackle'){
        if(side===1){leg.rotation.x=-1.05*motion+leg.rotation.x*(1-motion);knee.rotation.x=.12*motion;foot.rotation.x=.3*motion;}
        else{knee.rotation.x+=.75*motion;leg.rotation.x+=.35*motion;}
        arm.rotation.z+=side*.45*motion;
      }else if(motionType==='slide'){
        const lead=side===1;
        leg.rotation.x=lerp(leg.rotation.x,lead?-.1:.03,slide);
        leg.rotation.z=lerp(leg.rotation.z,side*(lead?.045:.24),slide);
        knee.rotation.x=lerp(knee.rotation.x,lead?.08:2.36,slide);
        foot.rotation.x=lerp(foot.rotation.x,lead?1.17:-.97,slide);
        arm.rotation.z=lerp(arm.rotation.z,side*(lead?1.15:.32),slide);
        arm.rotation.x=lerp(arm.rotation.x,lead?-.23:.73,slide);
        elbow.rotation.x=lerp(elbow.rotation.x,lead?-.32:-.11,slide);
        hand.rotation.x=lerp(hand.rotation.x,lead?-.1:.1,slide);
      }else if(motionType==='throwin'){
        arm.rotation.x=-2.75;arm.rotation.z=side*.18;elbow.rotation.x=-.72;
        leg.rotation.x=side>0?-.16:.16;knee.rotation.x=.14;
      }else if(motionType==='throwRelease'){
        arm.rotation.x=lerp(-2.75,-.95,ease(progress));arm.rotation.z=side*.15;elbow.rotation.x=lerp(-.72,-.12,ease(progress));
      }else if(motionType==='feint'){
        arm.rotation.z+=side*.5*motion;knee.rotation.x+=.32*motion;
      }else if(side===1){
        leg.rotation.x-=motion*(motionType==='touch'?.42:.52);knee.rotation.x+=motion*.28;foot.rotation.x-=motion*.18;
      }
    }else if(celebrate){
      const air=celebrationStyle===1,pump=celebrationStyle===2&&side===(player.id%2?-1:1);
      const cheer=Math.sin(now*.012+player.id+side);
      arm.rotation.z=lerp(arm.rotation.z,side*(air?1.51:pump?.66:.42+.24*kneeSlide),celebration);
      arm.rotation.x=lerp(arm.rotation.x,air?-.12:pump?-1.92-.36*cheer:celebrationStyle===2?-.95:-2.44+.19*cheer,celebration);
      elbow.rotation.x=lerp(elbow.rotation.x,air?-.08:pump?-1.21+.23*cheer:-.46,celebration);
      leg.rotation.x=lerp(leg.rotation.x,.34+side*.13,kneeSlide)-leap*(side===1?.55:.13);
      knee.rotation.x=lerp(knee.rotation.x,1.57-side*.07,kneeSlide)+leap*(side===1?.6:1.03);
      foot.rotation.x=lerp(foot.rotation.x,.22,kneeSlide);
    }else if(stumble){
      arm.rotation.z+=side*.52*stumble;arm.rotation.x+=side*.64*wobble;
      leg.rotation.x-=.12*stumble+side*.24*wobble;knee.rotation.x+=.36*stumble;
    }
    if(signaling&&side===1){
      if(card){
        const pocket=ease(reach/.26),raise=ease((reach-.26)/.74);
        arm.rotation.x=lerp(.32*pocket,0,raise);
        arm.rotation.z=lerp(lerp(.1,-.14,pocket),3.06,raise);
        elbow.rotation.x=lerp(-.76*pocket,-.05,raise);
        hand.rotation.x=lerp(.44*pocket,0,raise);
      }else{
        arm.rotation.x=-.43;arm.rotation.z=-.12;elbow.rotation.x=-2.55;hand.rotation.x=.18;
      }
    }else if(signaling&&!card){
      arm.rotation.x=-1.45;arm.rotation.z=-.38;elbow.rotation.x=-.15;
    }
  }
}
