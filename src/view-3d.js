import * as THREE from 'three';
import {W,H,advanceBall,shotPreview,findPassTarget,bestDefenderForSwitch} from '../public/engine.js';
import {createPlayerModel,updatePlayerModel} from './athlete.js';

const SCALE=.1,HALF_X=W*SCALE/2,HALF_Z=H*SCALE/2;
const KIT=[0xff836b,0x8acbea];
const solid=color=>new THREE.MeshStandardMaterial({color,roughness:.9,flatShading:true});
const white=solid(0xf0f1dd),dark=solid(0x203039);
function mesh(geometry,material,parent,x=0,y=0,z=0){
  const object=new THREE.Mesh(geometry,material);object.position.set(x,y,z);parent.add(object);return object;
}
function mergeGeometries(parts){
  let vCount=0,iCount=0,hasColor=false;
  for(const g of parts){vCount+=g.attributes.position.count;iCount+=g.index?g.index.count:g.attributes.position.count;if(g.attributes.color)hasColor=true;}
  const pos=new Float32Array(vCount*3),norm=new Float32Array(vCount*3),uv=new Float32Array(vCount*2),idx=new Uint32Array(iCount);
  const col=hasColor?new Float32Array(vCount*3).fill(1):null;
  let vOff=0,iOff=0;
  for(const g of parts){
    const p=g.attributes.position,n=g.attributes.normal,u=g.attributes.uv,c=g.attributes.color;
    pos.set(p.array,vOff*3);if(n)norm.set(n.array,vOff*3);if(u)uv.set(u.array,vOff*2);if(col&&c)col.set(c.array,vOff*3);
    if(g.index){for(let i=0;i<g.index.count;i++)idx[iOff++]=g.index.array[i]+vOff;}
    else{for(let i=0;i<p.count;i++)idx[iOff++]=vOff+i;}
    vOff+=p.count;g.dispose();
  }
  const out=new THREE.BufferGeometry();
  out.setAttribute('position',new THREE.BufferAttribute(pos,3));
  out.setAttribute('normal',new THREE.BufferAttribute(norm,3));
  out.setAttribute('uv',new THREE.BufferAttribute(uv,2));
  if(col)out.setAttribute('color',new THREE.BufferAttribute(col,3));
  out.setIndex(new THREE.BufferAttribute(idx,1));
  return out;
}
function softRadialTexture(r,g,b,power=1.8,size=32){
  const data=new Uint8Array(size*size*4);
  for(let y=0;y<size;y++)for(let x=0;x<size;x++){
    const dx=(x+.5)/size*2-1,dy=(y+.5)/size*2-1,dist=Math.min(1,Math.hypot(dx,dy));
    const a=Math.pow(1-dist,power),i=(y*size+x)*4;
    data[i]=r;data[i+1]=g;data[i+2]=b;data[i+3]=Math.round(a*255);
  }
  const tex=new THREE.DataTexture(data,size,size,THREE.RGBAFormat);tex.needsUpdate=true;return tex;
}

// Players are realistic skinned athletes built in ./athlete.js.
export {createPlayerModel,updatePlayerModel};

import {EffectComposer} from 'three/examples/jsm/postprocessing/EffectComposer.js';
import {RenderPass} from 'three/examples/jsm/postprocessing/RenderPass.js';
import {UnrealBloomPass} from 'three/examples/jsm/postprocessing/UnrealBloomPass.js';
import {OutputPass} from 'three/examples/jsm/postprocessing/OutputPass.js';
import {FXAAPass} from 'three/examples/jsm/postprocessing/FXAAPass.js';

const BROADCAST_FOV=32,WIDE_FOV=43,BALL_RADIUS=.155,BALL_HEIGHT=BALL_RADIUS+.005;
const _ballAxis=new THREE.Vector3(),_ballQuat=new THREE.Quaternion();
const MAX_DOTS=48,MAX_WAKE=16,MAX_TURF=64;
const clamp=THREE.MathUtils.clamp,lerp=THREE.MathUtils.lerp;

function hash2(x,y){
  let n=Math.imul(x,374761393)+Math.imul(y,668265263);
  n=Math.imul(n^(n>>>13),1274126177);
  return ((n^(n>>>16))>>>0)/4294967295;
}
function valueNoise2(x,y){
  const xi=Math.floor(x),yi=Math.floor(y),fx=x-xi,fy=y-yi;
  const ux=fx*fx*(3-2*fx),uy=fy*fy*(3-2*fy);
  const a=hash2(xi,yi),b=hash2(xi+1,yi),c=hash2(xi,yi+1),d=hash2(xi+1,yi+1);
  return a+(b-a)*ux+(c-a)*uy+(a-b-c+d)*ux*uy;
}
function fbm2(x,y){return valueNoise2(x,y)*.58+valueNoise2(x*2.13+17,y*2.13+31)*.28+valueNoise2(x*4.41+53,y*4.41+79)*.14;}
function smoothstep(a,b,x){const t=Math.max(0,Math.min(1,(x-a)/(b-a)));return t*t*(3-2*t);}
function makeCanvas(w,h){const c=document.createElement('canvas');c.width=w;c.height=h;return [c,c.getContext('2d')];}
function smoothMat(color,roughness=.75,metalness=.05,extra={}){return new THREE.MeshStandardMaterial({color,roughness,metalness,...extra});}

const BALL_PENTA=(()=>{
  const phi=(1+Math.sqrt(5))/2,verts=[];
  for(const s1 of [-1,1])for(const s2 of [-1,1]){
    verts.push(new THREE.Vector3(0,s1,s2*phi).normalize());
    verts.push(new THREE.Vector3(s1,s2*phi,0).normalize());
    verts.push(new THREE.Vector3(s2*phi,0,s1).normalize());
  }
  return verts;
})();
const BALL_HEXA=(()=>{
  const faces=[];
  for(let i=0;i<12;i++)for(let j=i+1;j<12;j++)if(BALL_PENTA[i].dot(BALL_PENTA[j])>.4)
    for(let k=j+1;k<12;k++)if(BALL_PENTA[i].dot(BALL_PENTA[k])>.4&&BALL_PENTA[j].dot(BALL_PENTA[k])>.4)
      faces.push(new THREE.Vector3().addVectors(BALL_PENTA[i],BALL_PENTA[j]).add(BALL_PENTA[k]).normalize());
  return faces;
})();

function createBallTextures(){
  const hasDom=typeof document!=='undefined';
  const w=hasDom?512:64,h=hasDom?256:32;
  const albedo=new Uint8Array(w*h*4),bump=new Uint8Array(w*h*4);
  for(let y=0;y<h;y++){
    const theta=(y+.5)/h*Math.PI,sinT=Math.sin(theta),cosT=Math.cos(theta);
    for(let x=0;x<w;x++){
      const phi=(x+.5)/w*Math.PI*2,nx=sinT*Math.cos(phi),ny=cosT,nz=sinT*Math.sin(phi);
      let b1=-2,b2=-2,isPenta=false,pIdx=0,hIdx=0;
      for(let k=0;k<12;k++){
        const p=BALL_PENTA[k],d=nx*p.x+ny*p.y+nz*p.z;
        if(d>b1){b2=b1;b1=d;isPenta=true;pIdx=k;}else if(d>b2)b2=d;
      }
      for(let k=0;k<20;k++){
        const q=BALL_HEXA[k],d=nx*q.x+ny*q.y+nz*q.z;
        if(d>b1){b2=b1;b1=d;isPenta=false;hIdx=k;}else if(d>b2)b2=d;
      }
      const edge=b1-b2,seam=smoothstep(0,.016,edge),grain=(hash2(x,y)-.5)*7;
      let r=244,g=243,b=234,bv=226;
      if(isPenta){
        const ring=b1>.975&&b1<.989;
        if(ring){if(pIdx%2===0){r=248;g=118;b=88;}else{r=92;g=188;b=232;}}
        else{r=26;g=40;b=52;}
      }else if(hIdx%3===0&&edge>.04&&edge<.085){
        r=34;g=52;b=66;
      }
      if(seam<1){
        const k=.36+.64*seam;
        r*=k;g*=k;b*=k;bv=Math.round(52+174*seam);
      }
      const i=(y*w+x)*4;
      albedo[i]=Math.max(0,Math.min(255,r+grain));
      albedo[i+1]=Math.max(0,Math.min(255,g+grain));
      albedo[i+2]=Math.max(0,Math.min(255,b+grain));
      albedo[i+3]=255;
      bump[i]=bump[i+1]=bump[i+2]=bv;bump[i+3]=255;
    }
  }
  const makeTex=(buf,srgb)=>{
    if(hasDom){
      const [c,ctx]=makeCanvas(w,h),img=ctx.createImageData(w,h);
      img.data.set(buf);ctx.putImageData(img,0,0);
      const t=new THREE.CanvasTexture(c);
      if(srgb)t.colorSpace=THREE.SRGBColorSpace;
      t.wrapS=THREE.RepeatWrapping;t.wrapT=THREE.ClampToEdgeWrapping;return t;
    }
    const t=new THREE.DataTexture(buf,w,h,THREE.RGBAFormat);
    if(srgb)t.colorSpace=THREE.SRGBColorSpace;
    t.wrapS=THREE.RepeatWrapping;t.wrapT=THREE.ClampToEdgeWrapping;t.needsUpdate=true;return t;
  };
  return {map:makeTex(albedo,true),bumpMap:makeTex(bump,false)};
}

export function updateBall(world,ball,dt=1/60,interpolate=false,prediction=0){
  const state=world.userData,projected=state.ballPrediction;
  let display=ball;
  if(prediction>0&&ball.owner==null){
    projected.x=ball.x;projected.y=ball.y;projected.z=ball.z||0;
    projected.vx=ball.vx||0;projected.vy=ball.vy||0;projected.vz=ball.vz||0;projected.spin=ball.spin||0;
    advanceBall(projected,prediction);
    display=projected;
  }else if(prediction>0){
    projected.x=ball.x+(ball.vx||0)*prediction;projected.y=ball.y+(ball.vy||0)*prediction;
    projected.z=(ball.z||0)+(ball.vz||0)*prediction;projected.vx=ball.vx;projected.vy=ball.vy;
    projected.vz=ball.vz;projected.spin=ball.spin;
    display=projected;
  }
  const bx=(display.x-W/2)*SCALE,bz=(display.y-H/2)*SCALE;
  const bzHeight=Math.max(0,display.z||0),by=BALL_HEIGHT+bzHeight*SCALE;
  const blend=interpolate?1-Math.exp(-25*dt):1,fresh=!state.ballInitialized||Math.hypot(world.ball.position.x-bx,world.ball.position.z-bz)>12;
  const spin=state.ballSpin;
  if(fresh){
    world.ball.position.set(bx,by,bz);
    state.ballInitialized=true;
    spin.set(0,0,0);
  }else{
    world.ball.position.x+=(bx-world.ball.position.x)*blend;
    world.ball.position.y+=(by-world.ball.position.y)*blend;
    world.ball.position.z+=(bz-world.ball.position.z)*blend;
  }
  const vx=(display.vx||0)*SCALE,vz=(display.vy||0)*SCALE,speed=Math.hypot(vx,vz),airborne=bzHeight>.12||display.vz>0;
  if(!airborne){
    spin.x=vz/BALL_RADIUS;spin.z=-vx/BALL_RADIUS;
  }else{
    if(spin.x*spin.x+spin.z*spin.z<1e-3&&speed>.2){
      spin.x=vz/BALL_RADIUS*.75;spin.z=-vx/BALL_RADIUS*.75;
    }else{
      const airDrag=Math.exp(-.25*dt);spin.x*=airDrag;spin.z*=airDrag;
    }
  }
  const sideSpin=(airborne||speed>2.8)?-(display.spin||0)*145:0;
  spin.y=lerp(spin.y,sideSpin,1-Math.exp(-(sideSpin?22:airborne?4:17)*dt));
  if(Math.abs(spin.y)<1e-4)spin.y=0;
  const spinRate=spin.length();
  if(spinRate>1e-4&&dt>0){
    _ballAxis.copy(spin).divideScalar(spinRate);
    _ballQuat.setFromAxisAngle(_ballAxis,spinRate*dt);
    world.ball.quaternion.premultiply(_ballQuat);
  }
  const h=Math.max(0,world.ball.position.y-BALL_HEIGHT);
  world.ballShadow.position.set(world.ball.position.x,.06,world.ball.position.z);
  world.ballShadow.scale.setScalar(Math.max(.3,1/(1+h*.26)));
  world.ballShadow.material.opacity=Math.max(.05,.4*Math.exp(-h*.32));
  updateBallTrail(world,display,vx,vz,speed,ball.owner==null);
}

function pooledInstances(scene,name,geometry,material,capacity){
  const pool=new THREE.InstancedMesh(geometry,material,capacity);
  pool.name=name;pool.count=0;pool.visible=false;pool.frustumCulled=false;
  pool.instanceMatrix.setUsage(THREE.DynamicDrawUsage);
  scene.add(pool);
  return pool;
}
function updatePool(pool,count){
  pool.count=count;pool.visible=count>0;
  if(count)pool.instanceMatrix.needsUpdate=true;
}

function updateBallTrail(world,ball,vx,vz,speed,free){
  const {ballTrail:trail}=world;
  const bend=ball.spin||0;
  const strength=free&&speed>5?Math.max(smoothstep(15,27,speed),smoothstep(.07,.27,Math.abs(bend)),ball.finesse?.65:0):0;
  if(!strength){updatePool(trail,0);return;}
  trail.material.color.setHex(ball.finesse?0xffe4a0:0xdceeff);
  trail.material.opacity=.22*strength;
  const object=world.userData.fxTransform,vy=(ball.vz||0)*SCALE;
  for(let i=0;i<MAX_WAKE;i++){
    const u=i/(MAX_WAKE-1),age=.012+u*lerp(.037,.095,strength),angle=-bend*age*.5;
    const c=Math.cos(angle),s=Math.sin(angle),dx=vx*c-vz*s,dz=vx*s+vz*c;
    const head=world.ball.position,radius=lerp(.082,.009,u);
    object.position.set(head.x-dx*age,Math.max(.075,head.y-vy*age-4.9*age*age),head.z-dz*age);
    object.rotation.set(0,Math.atan2(dx,dz),0);
    object.scale.set(radius,radius*.72,lerp(.16,.05,u)*lerp(.65,1,strength));
    object.updateMatrix();trail.setMatrixAt(i,object.matrix);
  }
  updatePool(trail,MAX_WAKE);
}

export function updateAimCurve(world,preview){
  const dots=world.aimCurveDots,points=preview?.points;
  if(!points||points.length<2){updatePool(dots,0);return;}
  dots.material.color.setHex(preview.finesse?0xffe066:0xe5ffac);
  let length=0,count=0;
  for(let i=1;i<points.length;i++)length+=Math.hypot(points[i].x-points[i-1].x,points[i].y-points[i-1].y);
  const step=Math.max(8,length/(MAX_DOTS-1)),object=world.userData.fxTransform;
  let next=Math.min(5,length*.25);
  object.rotation.set(0,0,0);
  for(let i=1;i<points.length&&count<MAX_DOTS-1;i++){
    const a=points[i-1],b=points[i],dx=b.x-a.x,dy=b.y-a.y,span=Math.hypot(dx,dy);
    if(!span)continue;
    for(;next<span&&count<MAX_DOTS-1;next+=step){
      const t=next/span;
      object.position.set((a.x+dx*t-W/2)*SCALE,.045,(a.y+dy*t-H/2)*SCALE);
      object.scale.setScalar(lerp(.095,.145,count/(MAX_DOTS-1)));
      object.updateMatrix();dots.setMatrixAt(count++,object.matrix);
    }
    next-=span;
  }
  const end=points[points.length-1];
  object.position.set((end.x-W/2)*SCALE,.05,(end.y-H/2)*SCALE);
  object.scale.setScalar(.22);object.updateMatrix();dots.setMatrixAt(count++,object.matrix);
  updatePool(dots,count);
}

export function sprayTurf(world,x,y,count,dx=0,dy=0,strength=1){
  if(!Number.isFinite(x)||!Number.isFinite(y))return;
  const state=world.userData,particles=state.turfParticles,speed=Math.hypot(dx,dy);
  for(let i=0;i<count;i++){
    const index=state.nextTurf,blade=particles[index],angle=Math.random()*Math.PI*2,scatter=.5+Math.random()*1.9;
    state.nextTurf=(index+1)%MAX_TURF;
    blade.x=(x-W/2)*SCALE;blade.z=(y-H/2)*SCALE;blade.y=.035;
    blade.vx=(Math.cos(angle)*scatter-(speed?dx/speed*.95:0))*strength;
    blade.vz=(Math.sin(angle)*scatter-(speed?dy/speed*.95:0))*strength;
    blade.vy=(.95+Math.random()*1.8)*strength;blade.spin=(Math.random()-.5)*18;
    blade.yaw=angle;blade.age=0;blade.life=.24+Math.random()*.26;blade.size=.095+Math.random()*.11;
    blade.color=Math.random()<.29?0x80603d:Math.random()<.5?0x749943:0x3e702e;
  }
}

export function updateTurfSpray(world,dt){
  const spray=world.turfSpray,{turfParticles,fxTransform:object,fxColor:color}=world.userData;
  let count=0;
  for(const blade of turfParticles){
    if(blade.age>=blade.life)continue;
    blade.age+=dt;blade.x+=blade.vx*dt;blade.z+=blade.vz*dt;
    blade.vy-=8*dt;blade.y+=blade.vy*dt;
    if(blade.y<0||blade.age>=blade.life){blade.age=blade.life;continue;}
    const size=blade.size*(1-smoothstep(.3,1,blade.age/blade.life));
    object.position.set(blade.x,blade.y,blade.z);
    object.rotation.set(blade.age*blade.spin,blade.yaw,blade.age*blade.spin*.65);
    object.scale.set(size*.38,size,size*.27);
    object.updateMatrix();spray.setMatrixAt(count,object.matrix);spray.setColorAt(count++,color.setHex(blade.color));
  }
  updatePool(spray,count);
  if(count)spray.instanceColor.needsUpdate=true;
}

function lineAlphaTexture(){
  const w=64,h=8,buf=new Uint8Array(w*h*4);
  for(let y=0;y<h;y++)for(let x=0;x<w;x++){
    const u=(x+.5)/w,fade=smoothstep(0,.16,Math.min(u,1-u));
    const grain=.94+hash2(x+13,y+7)*.06,v=Math.round(255*fade*grain),i=(y*w+x)*4;
    buf[i]=buf[i+1]=buf[i+2]=v;buf[i+3]=255;
  }
  if(typeof document!=='undefined'){
    const [c,ctx]=makeCanvas(w,h),img=ctx.createImageData(w,h);img.data.set(buf);ctx.putImageData(img,0,0);
    const t=new THREE.CanvasTexture(c);t.wrapS=THREE.ClampToEdgeWrapping;t.wrapT=THREE.RepeatWrapping;return t;
  }
  const t=new THREE.DataTexture(buf,w,h,THREE.RGBAFormat);t.wrapS=THREE.ClampToEdgeWrapping;t.wrapT=THREE.RepeatWrapping;t.needsUpdate=true;return t;
}

function pitchMarkings(){
  const pos=[],uvs=[],y=.008,lw=.135;
  const pushTri=(ax,az,au,av,bx,bz,bu,bv,cx,cz,cu,cv)=>{
    pos.push(ax,y,az,bx,y,bz,cx,y,cz);uvs.push(au,av,bu,bv,cu,cv);
  };
  const line=(x1,z1,x2,z2,width=lw)=>{
    const d=Math.hypot(x2-x1,z2-z1);if(d<1e-6)return;
    const nx=-(z2-z1)/d*width/2,nz=(x2-x1)/d*width/2;
    pushTri(x1+nx,z1+nz,0,0, x1-nx,z1-nz,1,0, x2+nx,z2+nz,0,1);
    pushTri(x2+nx,z2+nz,0,1, x1-nx,z1-nz,1,0, x2-nx,z2-nz,1,1);
  };
  const rect=(x,z,w,h)=>{
    const hw=lw/2;
    line(x-hw,z,x+w+hw,z);line(x-hw,z+h,x+w+hw,z+h);
    line(x,z+hw,x,z+h-hw);line(x+w,z+hw,x+w,z+h-hw);
  };
  const arc=(x,z,r,start=0,end=Math.PI*2)=>{
    for(let n=0;n<96;n++){
      const a=start+(end-start)*n/96,b=start+(end-start)*(n+1)/96;
      line(x+Math.cos(a)*r,z+Math.sin(a)*r,x+Math.cos(b)*r,z+Math.sin(b)*r);
    }
  };
  const spot=(x,z,r)=>{
    for(let n=0;n<20;n++){
      const a=n/20*Math.PI*2,b=(n+1)/20*Math.PI*2;
      pushTri(x,z,.5,.5, x+Math.cos(a)*r,z+Math.sin(a)*r,.02,.5, x+Math.cos(b)*r,z+Math.sin(b)*r,.02,.5);
    }
  };
  rect(-HALF_X,-HALF_Z,HALF_X*2,HALF_Z*2);
  line(0,-HALF_Z+lw/2,0,HALF_Z-lw/2);
  arc(0,0,9.1);spot(0,0,.22);
  for(const side of [-1,1]){
    rect(side<0?-HALF_X:HALF_X-16.5,-20.2,16.5,40.4);
    rect(side<0?-HALF_X:HALF_X-5.5,-9.2,5.5,18.4);
    spot(side*(HALF_X-11),0,.18);
    const middle=side<0?0:Math.PI;arc(side*(HALF_X-11),0,9.1,middle-.93,middle+.93);
    for(const end of [-1,1])arc(side*HALF_X,end*HALF_Z,1.2,side<0?(end<0?0:-Math.PI/2):(end<0?Math.PI/2:Math.PI),side<0?(end<0?Math.PI/2:0):(end<0?Math.PI:Math.PI*1.5));
  }
  const geometry=new THREE.BufferGeometry();
  geometry.setAttribute('position',new THREE.Float32BufferAttribute(pos,3));
  geometry.setAttribute('uv',new THREE.Float32BufferAttribute(uvs,2));
  geometry.computeVertexNormals();
  const mat=new THREE.MeshStandardMaterial({
    color:0xf0f2e6,emissive:0xdde4d6,emissiveIntensity:.14,
    alphaMap:lineAlphaTexture(),transparent:true,alphaTest:.04,
    roughness:.82,metalness:0,depthWrite:false,
    polygonOffset:true,polygonOffsetFactor:-2,polygonOffsetUnits:-2,side:THREE.DoubleSide,forceSinglePass:true
  });
  const markings=new THREE.Mesh(geometry,mat);
  markings.receiveShadow=true;markings.renderOrder=1;markings.name='pitch-markings';
  return markings;
}

function beamGeo(from,to,radius=.1,radialSegments=16){
  const a=new THREE.Vector3(...from),b=new THREE.Vector3(...to),dir=b.clone().sub(a);
  const g=new THREE.CylinderGeometry(radius,radius,dir.length(),radialSegments);
  const q=new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0,1,0),dir.normalize());
  const mid=a.add(b).multiplyScalar(.5);
  return g.applyMatrix4(new THREE.Matrix4().compose(mid,q,new THREE.Vector3(1,1,1)));
}

function createNetAlphaTexture(){
  let tex;
  if(typeof document!=='undefined'){
    const s=128,[c,ctx]=makeCanvas(s,s);
    ctx.fillStyle='#000';ctx.fillRect(0,0,s,s);
    ctx.strokeStyle='#fff';ctx.lineWidth=6;ctx.lineCap='square';
    for(const p of [32,96]){
      ctx.beginPath();ctx.moveTo(p,0);ctx.lineTo(p,s);ctx.stroke();
      ctx.beginPath();ctx.moveTo(0,p);ctx.lineTo(s,p);ctx.stroke();
    }
    ctx.strokeStyle='#bbb';ctx.lineWidth=2.5;
    for(const p of [32,96])for(const q of [32,96]){ctx.beginPath();ctx.arc(p,q,4.5,0,Math.PI*2);ctx.stroke();}
    tex=new THREE.CanvasTexture(c);
  }else{
    const s=32,buf=new Uint8Array(s*s*4);
    for(let y=0;y<s;y++)for(let x=0;x<s;x++){
      const on=(x%16)<2||(y%16)<2,v=on?255:0,i=(y*s+x)*4;
      buf[i]=buf[i+1]=buf[i+2]=v;buf[i+3]=255;
    }
    tex=new THREE.DataTexture(buf,s,s,THREE.RGBAFormat);tex.needsUpdate=true;
  }
  tex.wrapS=tex.wrapT=THREE.RepeatWrapping;
  return tex;
}

function buildGoalNetGeometry(side,x,back,topY){
  const pos=[],uv=[],idx=[],pins=[],y0=.05;
  const addPanel=(cols,rows,fn)=>{
    const base=pos.length/3;
    for(let r=0;r<=rows;r++)for(let c=0;c<=cols;c++){
      const u=c/cols,v=r/rows,[px,py,pz,pin,mu,mv]=fn(u,v);
      pos.push(px,py,pz);uv.push(mu/.28,mv/.28);pins.push(pin);
    }
    for(let r=0;r<rows;r++)for(let c=0;c<cols;c++){
      const a=base+r*(cols+1)+c,b=a+1,d=a+(cols+1),e=d+1;
      idx.push(a,b,d,b,e,d);
    }
  };
  const backW=7.32,backH=topY-y0,depth=Math.abs(back-x);
  addPanel(14,8,(u,v)=>{
    const z=-3.66+u*backW,y=y0+v*backH,sag=Math.sin(Math.PI*u)*Math.sin(Math.PI*v);
    return [back-side*.07*sag,y-.04*sag,z,sag,u*backW,v*backH];
  });
  addPanel(14,7,(u,v)=>{
    const z=-3.66+u*backW,px=x+(back-x)*v,sag=Math.sin(Math.PI*u)*Math.sin(Math.PI*v);
    const py=2.44+(topY-2.44)*v-.11*sag;
    return [px,py,z,sag,u*backW,v*depth];
  });
  for(const sz of [-3.66,3.66]){
    addPanel(7,8,(u,v)=>{
      const px=x+(back-x)*u,topAtU=2.44+(topY-2.44)*u,y=y0+v*(topAtU-y0);
      const sag=Math.sin(Math.PI*u)*Math.sin(Math.PI*v);
      return [px,y,sz-Math.sign(sz)*.05*sag,sag,u*depth,v*(topAtU-y0)];
    });
  }
  const geo=new THREE.BufferGeometry();
  geo.setAttribute('position',new THREE.Float32BufferAttribute(pos,3));
  geo.setAttribute('uv',new THREE.Float32BufferAttribute(uv,2));
  geo.setIndex(idx);
  geo.computeVertexNormals();
  return {geo,restPos:new Float32Array(pos),pins:new Float32Array(pins)};
}

function goal(side,netAlphaTex=createNetAlphaTexture()){
  const group=new THREE.Group();group.name=side<0?'goal-left':'goal-right';
  const x=side*HALF_X,back=x+side*2.75,topY=2.24,y0=.05;
  const postMat=new THREE.MeshPhysicalMaterial({color:0xf4f6f2,roughness:.24,metalness:.18,clearcoat:.65,clearcoatRoughness:.18});
  const stanchionMat=smoothMat(0xcdd6d1,.36,.58);
  const postParts=[
    beamGeo([x,0,-3.66],[x,2.44,-3.66],.085,20),
    beamGeo([x,0,3.66],[x,2.44,3.66],.085,20),
    beamGeo([x,2.44,-3.66],[x,2.44,3.66],.085,20)
  ];
  for(const z of [-3.66,3.66])postParts.push(new THREE.SphereGeometry(.085,16,12).translate(x,2.44,z));
  const posts=new THREE.Mesh(mergeGeometries(postParts),postMat);
  posts.castShadow=true;posts.receiveShadow=true;posts.name='goal-posts';
  const frameParts=[
    beamGeo([back,topY,-3.66],[back,topY,3.66],.046,12),
    beamGeo([back,y0,-3.66],[back,y0,3.66],.046,12)
  ];
  for(const z of [-3.66,3.66]){
    frameParts.push(
      beamGeo([x,2.44,z],[back,topY,z],.05,12),
      beamGeo([back,topY,z],[back,y0,z],.05,12),
      beamGeo([x,y0,z],[back,y0,z],.046,12),
      beamGeo([back,topY,z],[back+side*.55,.04,z],.04,10)
    );
  }
  const stanchions=new THREE.Mesh(mergeGeometries(frameParts),stanchionMat);
  stanchions.receiveShadow=true;stanchions.name='goal-stanchions';
  const {geo,restPos,pins}=buildGoalNetGeometry(side,x,back,topY);
  const netMat=new THREE.MeshStandardMaterial({
    color:0xedf2ee,alphaMap:netAlphaTex,transparent:true,opacity:.9,alphaTest:.05,
    side:THREE.DoubleSide,depthWrite:false,roughness:.72,metalness:.02
  });
  const net=new THREE.Mesh(geo,netMat);
  net.name='goal-net';net.renderOrder=3;
  net.userData={side,back,restPos,pins,rippleEnergy:0,goalActive:false,impactY:1.2,impactZ:0};
  group.add(posts,stanchions,net);
  group.userData.net=net;
  return group;
}

export function updateGoalNets(world,game,now,dt=1/60,goalEvent=null){
  if(!world.goals)return;
  const isGoal=game?.phase==='goal';
  // The engine resets the ball for kickoff in the same step, so read where it crossed from the goal event.
  if(isGoal&&!goalEvent&&game.events){
    for(let i=game.events.length-1;i>=0;i--){
      if(game.events[i]?.type==='goal'){goalEvent=game.events[i];break;}
    }
  }
  const targetIdx=goalEvent&&typeof goalEvent.team==='number'?(goalEvent.team===0?1:0):game?.ball?((game.ball.x<W/2)?0:1):-1;
  for(let gIdx=0;gIdx<world.goals.length;gIdx++){
    const net=world.goals[gIdx]?.userData?.net;
    if(!net)continue;
    const ud=net.userData,posAttr=net.geometry.attributes.position,arr=posAttr.array;
    if(isGoal&&gIdx===targetIdx){
      if(!ud.goalActive){
        ud.goalActive=true;ud.rippleEnergy=1;
        const crossZ=Number.isFinite(goalEvent?.z)?goalEvent.z:(game.ball.z||0),crossY=Number.isFinite(goalEvent?.y)?goalEvent.y:game.ball.y;
        ud.impactY=THREE.MathUtils.clamp(crossZ*SCALE+BALL_HEIGHT,.25,2.2);
        ud.impactZ=THREE.MathUtils.clamp((crossY-H/2)*SCALE,-3.4,3.4);
      }
    }else{
      ud.goalActive=false;
    }
    if(ud.rippleEnergy>.002){
      ud.rippleEnergy*=Math.exp(-1.55*dt);
      const rest=ud.restPos,pins=ud.pins,e=ud.rippleEnergy,side=ud.side;
      for(let i=0;i<pins.length;i++){
        const p=pins[i];
        if(p<=0)continue;
        const j=i*3,rx=rest[j],ry=rest[j+1],rz=rest[j+2];
        const dist=Math.hypot(rx-ud.back,ry-ud.impactY,rz-ud.impactZ);
        const wave=Math.sin(now*.022-dist*2.5)*Math.exp(-dist*.38);
        const push=(.15*Math.exp(-dist*.55)+.13*wave)*e*p;
        arr[j]=rx+side*push;
        arr[j+1]=ry+.03*Math.cos(now*.026-dist*2.1)*e*p;
        arr[j+2]=rz;
      }
      posAttr.needsUpdate=true;
    }else if(ud.rippleEnergy>0){
      ud.rippleEnergy=0;
      arr.set(ud.restPos);
      posAttr.needsUpdate=true;
    }
  }
}

function skyDome(){
  const geo=new THREE.SphereGeometry(440,28,16),pos=geo.attributes.position,colors=[],c=new THREE.Color();
  const low=new THREE.Color(0x070f17),horizon=new THREE.Color(0x182e42),mid=new THREE.Color(0x0c1929),zenith=new THREE.Color(0x040811);
  for(let i=0;i<pos.count;i++){
    const h=pos.getY(i)/440;
    if(h<=0)c.copy(low).lerp(horizon,Math.max(0,1+h*4));
    else if(h<.16)c.copy(horizon).lerp(mid,h/.16);
    else c.copy(mid).lerp(zenith,(h-.16)/.84);
    colors.push(c.r,c.g,c.b);
  }
  geo.setAttribute('color',new THREE.Float32BufferAttribute(colors,3));
  return new THREE.Mesh(geo,new THREE.MeshBasicMaterial({vertexColors:true,side:THREE.BackSide,depthWrite:false,fog:false}));
}

function createPitchTextures(){
  const hasDom=typeof document!=='undefined';
  const w=hasDom?2048:64,h=hasDom?1024:32,bands=18,crossBands=10;
  const rw=hasDom?1024:64,rh=hasDom?512:32;
  const nw=hasDom?512:32,nh=hasDom?512:32;

  const cw=128,ch=64,macro=new Float32Array(cw*ch),wearMap=new Float32Array(cw*ch);
  for(let y=0;y<ch;y++)for(let x=0;x<cw;x++){
    const u=x/(cw-1),v=y/(ch-1),end=Math.min(u,1-u)*2*HALF_X,z=Math.abs(v-.5)*2*HALF_Z;
    const grass=fbm2(x*.085+11,y*.085+23);
    macro[y*cw+x]=grass;
    const box=(1-smoothstep(12,17,end))*(1-smoothstep(15,20.5,z));
    const six=(1-smoothstep(3,6.5,end))*(1-smoothstep(4,9.3,z));
    const spot=Math.exp(-((end-11)**2/2.5+z*z/2));
    const center=Math.exp(-(((u-.5)/.035)**2+((v-.5)/.052)**2)*2.1);
    const ring=Math.abs(Math.hypot((u-.5)*2*HALF_X,z)-9.1);
    wearMap[y*cw+x]=Math.min(.46,(box*.105+six*.27+spot*.23+center*.24+Math.exp(-ring*ring*2.5)*.075)*(.54+grass*.92));
  }
  const sample=(field,u,v)=>{
    const gx=u*(cw-1),gy=v*(ch-1),x0=Math.floor(gx),y0=Math.floor(gy),x1=Math.min(cw-1,x0+1),y1=Math.min(ch-1,y0+1);
    const fx=gx-x0,fy=gy-y0,a=field[y0*cw+x0],b=field[y0*cw+x1],c=field[y1*cw+x0],d=field[y1*cw+x1];
    return a+(b-a)*fx+(c-a)*fy+(a-b-c+d)*fx*fy;
  };

  const albedo=new Uint8Array(w*h*4);
  for(let y=0;y<h;y++){
    const v=(y+.5)/h,crossPos=v*crossBands,crossIdx=Math.floor(crossPos)%2,crossF=crossPos-Math.floor(crossPos);
    const crossEdge=smoothstep(0,.08,crossF)*(1-smoothstep(.92,1,crossF));
    const crossBias=(crossIdx?1:-1)*crossEdge*2.4;
    for(let x=0;x<w;x++){
      const u=(x+.5)/w,bandPos=u*bands,bandIdx=Math.floor(bandPos)%2,bandF=bandPos-Math.floor(bandPos);
      const feather=smoothstep(0,.045,bandF)*(1-smoothstep(.955,1,bandF));
      const stripeMix=.5+(bandIdx-.5)*feather;
      // Overlapping pools of floodlight, edge falloff and small mower tracks.
      const falloff=(u-.5)**2*24+(v-.5)**2*48;
      const flecks=hash2((x-(y&3))>>1,y>>2)-.5;
      const grain=(hash2(x,y)-.5)*16+flecks*19;
      const org=(sample(macro,u,v)-.5)*23-falloff+1.6*Math.cos(bandPos*18.85);
      const wear=sample(wearMap,u,v)*(1+flecks*.27);
      let r=55+stripeMix*11+org*.83+crossBias+grain;
      let g=99+stripeMix*14+org+crossBias*1.35+grain*1.12;
      let b=39+stripeMix*8+org*.52+crossBias*.65+grain*.68;
      if(wear>.005){
        r=lerp(r,104,wear);g=lerp(g,95,wear);b=lerp(b,57,wear);
      }
      const i=(y*w+x)*4;
      albedo[i]=Math.max(0,Math.min(255,r));
      albedo[i+1]=Math.max(0,Math.min(255,g));
      albedo[i+2]=Math.max(0,Math.min(255,b));
      albedo[i+3]=255;
    }
  }

  const rough=new Uint8Array(rw*rh*4);
  for(let y=0;y<rh;y++){
    const v=(y+.5)/rh,crossBias=(Math.floor(v*crossBands)%2?6:-6);
    for(let x=0;x<rw;x++){
      const u=(x+.5)/rw,bandPos=u*bands,bandIdx=Math.floor(bandPos)%2,bandF=bandPos-Math.floor(bandPos);
      const feather=smoothstep(0,.04,bandF)*(1-smoothstep(.96,1,bandF));
      const baseR=bandIdx?174:224,altR=bandIdx?224:174,stripeR=altR+(baseR-altR)*feather;
      const wear=sample(wearMap,u,v),noise=(hash2(x+311,y+197)-.5)*18;
      const rv=Math.max(145,Math.min(248,stripeR*(1-wear)+244*wear+crossBias+noise));
      const i=(y*rw+x)*4;
      rough[i]=rough[i+1]=rough[i+2]=rv;rough[i+3]=255;
    }
  }

  const norm=new Uint8Array(nw*nh*4),relief=new Float32Array(nw*nh);
  for(let y=0;y<nh;y++)for(let x=0;x<nw;x++){
    const row=y>>3,bladeX=x+(row&1)*2,blade=hash2((bladeX>>2)%(nw>>2),row);
    const along=((y&7)+.5)/8,across=((bladeX&3)+.5)/4-.5-(blade-.5)*along*.9;
    const profile=Math.max(0,1-Math.abs(across)*3.6)*Math.sin(along*Math.PI);
    relief[y*nw+x]=profile*(.38+blade*.48)+hash2(x,y)*.19;
  }
  for(let y=0;y<nh;y++)for(let x=0;x<nw;x++){
    const u=(x+.5)/nw,tilt=u<.5?smoothstep(0,.03,u)*(1-smoothstep(.47,.5,u)):-smoothstep(.5,.53,u)*(1-smoothstep(.97,1,u));
    const h0=relief[y*nw+x],hx=relief[y*nw+(x+1)%nw],hy=relief[((y+1)%nh)*nw+x];
    const nx=(h0-hx)*.53+tilt*.085,ny=(h0-hy)*.53,nz=1;
    const inv=1/Math.hypot(nx,ny,nz),i=(y*nw+x)*4;
    norm[i]=Math.round((nx*inv*.5+.5)*255);
    norm[i+1]=Math.round((ny*inv*.5+.5)*255);
    norm[i+2]=Math.round((nz*inv*.5+.5)*255);
    norm[i+3]=255;
  }

  const wrapTex=(buf,tw,th,srgb,rx,ry)=>{
    let t;
    if(hasDom){
      const [c,ctx]=makeCanvas(tw,th),img=ctx.createImageData(tw,th);img.data.set(buf);ctx.putImageData(img,0,0);
      t=new THREE.CanvasTexture(c);
    }else{
      t=new THREE.DataTexture(buf,tw,th,THREE.RGBAFormat);
      t.magFilter=THREE.LinearFilter;t.minFilter=THREE.LinearMipmapLinearFilter;t.generateMipmaps=true;t.needsUpdate=true;
    }
    if(srgb)t.colorSpace=THREE.SRGBColorSpace;
    t.wrapS=t.wrapT=THREE.RepeatWrapping;
    t.repeat.set(rx,ry);
    return t;
  };
  return {
    map:wrapTex(albedo,w,h,true,1,1),
    roughnessMap:wrapTex(rough,rw,rh,false,1,1),
    normalMap:wrapTex(norm,nw,nh,false,15,13)
  };
}

function turfPitch(userData){
  const textures=createPitchTextures();
  if(userData)userData.pitchTextures=[textures.map,textures.roughnessMap,textures.normalMap];
  const plane=new THREE.Mesh(
    new THREE.PlaneGeometry(W*SCALE,H*SCALE),
    new THREE.MeshStandardMaterial({
      map:textures.map,
      normalMap:textures.normalMap,
      normalScale:new THREE.Vector2(.62,.62),
      roughnessMap:textures.roughnessMap,
      roughness:1,
      metalness:.02
    })
  );
  plane.rotation.x=-Math.PI/2;plane.receiveShadow=true;plane.name='pitch-turf';
  return plane;
}

function adAtlas(){
  if(typeof document!=='undefined'){
    const [canvas,ctx]=makeCanvas(1024,512);
    const panels=[
      {bg:'#0f212a',accent:'#d5f581',fg:'#f0f1dd',title:'TOUCHLINE DUEL',sub:'ELEVEN A SIDE'},
      {bg:'#e66c54',accent:'#14252d',fg:'#f4f2e3',title:'CORAL FC',sub:'MAKE THE PLAY'},
      {bg:'#5bb3dc',accent:'#112333',fg:'#f4f2e3',title:'SKY UNITED',sub:'READ THE GAME'},
      {bg:'#15242e',accent:'#efc45f',fg:'#d5f581',title:'MATCHDAY 01',sub:'FIND THE SPACE'}
    ];
    panels.forEach((p,idx)=>{
      const y=idx*128;ctx.fillStyle=p.bg;ctx.fillRect(0,y,1024,128);
      ctx.fillStyle=p.accent;
      for(let s=0;s<3;s++){
        ctx.beginPath();ctx.moveTo(40+s*26,y+128);ctx.lineTo(75+s*26,y);ctx.lineTo(92+s*26,y);ctx.lineTo(57+s*26,y+128);ctx.fill();
        ctx.beginPath();ctx.moveTo(910+s*26,y+128);ctx.lineTo(945+s*26,y);ctx.lineTo(962+s*26,y);ctx.lineTo(927+s*26,y+128);ctx.fill();
      }
      ctx.fillRect(0,y+118,1024,10);ctx.fillStyle=p.fg;ctx.textAlign='center';ctx.textBaseline='middle';
      ctx.font='900 44px Arial';ctx.fillText(p.title,470,y+52);
      ctx.font='bold 22px Arial';ctx.fillStyle=p.accent;ctx.fillText(p.sub,470,y+96);
    });
    const tex=new THREE.CanvasTexture(canvas);tex.colorSpace=THREE.SRGBColorSpace;return tex;
  }
  const w=64,h=32,data=new Uint8Array(w*h*4),cols=[[15,33,42],[230,108,84],[91,179,220],[21,36,46]];
  for(let y=0;y<h;y++)for(let x=0;x<w;x++){
    const c=cols[Math.floor(y*4/h)%4],stripe=(x+y)%8<2,i=(y*w+x)*4;
    data[i]=stripe?213:c[0];data[i+1]=stripe?245:c[1];data[i+2]=stripe?129:c[2];data[i+3]=255;
  }
  const tex=new THREE.DataTexture(data,w,h,THREE.RGBAFormat);tex.colorSpace=THREE.SRGBColorSpace;tex.needsUpdate=true;return tex;
}

function perimeterBoards(scene){
  const faces=[],frames=[];
  const addBoard=(cx,cz,w,h,rotY,idx)=>{
    const f=new THREE.PlaneGeometry(w,h),uv=f.attributes.uv,row=idx%4,v0=1-(row+1)/4+.018,v1=1-row/4-.018;
    for(let i=0;i<uv.count;i++)uv.setY(i,uv.getY(i)>.5?v1:v0);
    f.rotateY(rotY);f.translate(cx,h/2+.02,cz);faces.push(f);
    const b=new THREE.BoxGeometry(w,.95*h,.26);b.translate(0,0,-.15);b.rotateY(rotY);b.translate(cx,h/2+.02,cz);frames.push(b);
  };
  for(let i=0;i<10;i++){
    const x=-46.5+i*10.33;
    addBoard(x,-37.2,10.1,1.05,0,i);
    addBoard(x,37.5,10.1,.78,Math.PI,i+2);
  }
  for(const side of [-1,1])for(const zBase of [-29.5,-20.5,-11.5,11.5,20.5,29.5]){
    addBoard(side*57.2,zBase,8.6,1.05,side<0?Math.PI/2:-Math.PI/2,Math.abs(Math.round(zBase)));
  }
  const tex=adAtlas();
  scene.add(
    Object.assign(new THREE.Mesh(mergeGeometries(faces),new THREE.MeshStandardMaterial({map:tex,emissiveMap:tex,emissive:0xffffff,emissiveIntensity:.48,roughness:.36,metalness:.08})),{name:'perimeter-boards'}),
    Object.assign(new THREE.Mesh(mergeGeometries(frames),smoothMat(0x152028,.55,.35)),{name:'perimeter-boards'})
  );
}

function technicalArea(scene){
  const parts=[],color=new THREE.Color();
  const add=(geometry,hex)=>{
    color.setHex(hex);
    const colors=new Float32Array(geometry.attributes.position.count*3);
    for(let i=0;i<colors.length;i+=3)color.toArray(colors,i);
    geometry.setAttribute('color',new THREE.BufferAttribute(colors,3));parts.push(geometry);
  };
  const box=(x,y,z,w,h,d,hex,turn=0)=>add(new THREE.BoxGeometry(w,h,d).rotateY(turn).translate(x,y,z),hex);
  for(const side of [-1,1]){
    const x=side*8.6,z=-35.8,kit=KIT[side===-1?0:1];
    box(x,1.87,z,6.7,.11,1.8,0x314956);
    box(x,.99,z-.82,6.5,1.68,.075,0x354650);
    box(x,1.8,z+.88,6.7,.085,.085,kit);
    box(x,.09,z,6.65,.16,1.75,0x343f45);
    for(const edge of [-1,1]){
      box(x+edge*3.24,1,z+.81,.075,1.76,.075,0x202f35);
      box(x+edge*3.24,.84,z-.21,.085,1.43,1.28,0x354f5c);
    }
    for(let i=0;i<8;i++){
      const seat=x+(i-3.5)*.73;
      box(seat,.53,z+.04,.53,.105,.47,kit);
      box(seat,.78,z-.2,.53,.43,.09,kit);
      box(seat,.31,z+.02,.1,.37,.26,0x223139);
    }
    for(const flank of [-1,1]){
      const tx=side*(HALF_X+3.65),tz=flank*10.4;
      for(let i=0;i<3;i++){
        const a=i*Math.PI*2/3;
        add(beamGeo([tx+.49*Math.cos(a),.04,tz+.49*Math.sin(a)],[tx,1.27,tz],.031,6),0x313d46);
      }
      box(tx,1.39,tz,.47,.23,.3,0x202b35);
      add(beamGeo([tx-side*.18,1.4,tz],[tx-side*.43,1.4,tz],.107,10),0x506170);
      box(tx+side*.17,1.55,tz,.23,.1,.12,0x263642);
      box(tx-side*.21,1.52,tz+.12,.10,.045,.045,0xcd533f);
    }
  }
  const props=new THREE.Mesh(mergeGeometries(parts),smoothMat(0xffffff,.59,.23,{vertexColors:true}));
  props.name='pitchside-equipment';props.receiveShadow=true;scene.add(props);
}

function cornerFlags(scene){
  const poles=[],cloth=new THREE.InstancedMesh(new THREE.PlaneGeometry(.68,.4).translate(.34,0,0),
    new THREE.MeshStandardMaterial({color:0xd5f581,roughness:.75,side:THREE.DoubleSide}),4);
  const anchors=[];
  for(const side of [-1,1])for(const end of [-1,1]){
    const x=side*(HALF_X+.4),z=end*(HALF_Z+.4);
    poles.push(beamGeo([x,0,z],[x,1.55,z],.034,10));
    anchors.push(new THREE.Vector3(x,1.32,z));
  }
  cloth.name='corner-flags';cloth.instanceMatrix.setUsage(THREE.DynamicDrawUsage);cloth.frustumCulled=false;
  scene.add(new THREE.Mesh(mergeGeometries(poles),white),cloth);
  return {cloth,anchors,matrix:new THREE.Matrix4()};
}

function updateFlags(flags,now){
  const {cloth,anchors,matrix}=flags;
  anchors.forEach((anchor,i)=>{
    matrix.makeRotationY(Math.sin(now*.004+i*1.7)*.31);
    matrix.setPosition(anchor);cloth.setMatrixAt(i,matrix);
  });
  cloth.instanceMatrix.needsUpdate=true;
}

function stadiumAndCrowd(scene){
  const darkParts=[],midParts=[],trimParts=[],seats=[];
  const box=(arr,cx,cy,cz,sx,sy,sz,ry=0,rx=0)=>{
    const g=new THREE.BoxGeometry(sx,sy,sz);if(rx)g.rotateX(rx);if(ry)g.rotateY(ry);g.translate(cx,cy,cz);arr.push(g);
  };
  const pushSeats=(x,y,z,ry,span,count,isX,teamBias)=>{
    for(let i=0;i<count;i++){
      const u=-span/2+(i+.5)*span/count,hash=hash2(Math.round(x*10+i*7),Math.round(z*10+y*13));
      if(hash<.14)continue;
      const j=(hash-.5)*.16;
      seats.push({x:isX?x:x+u+j,y:y+.02,z:isX?z+u+j:z,ry,hash,teamBias});
    }
  };
  box(darkParts,0,-.38,-48.5,116,.55,18);box(darkParts,0,-.38,44,116,.55,9);
  for(const side of [-1,1])box(darkParts,side*67,-.38,-1,16,.55,82);
  for(let r=0;r<7;r++){const y=.7+r*.65,z=-40.6-r*1.15;box(r%2?midParts:darkParts,0,y/2-.1,z,112,y+.2,1.18);pushSeats(0,y,z,0,108,146,false,.5);}
  box(midParts,0,5.5,-48.3,112,1.7,.6);box(trimParts,0,5.8,-47.95,112,.32,.15);
  for(let r=0;r<6;r++){const y=6.9+r*.8,z=-49.1-r*1.15;box(r%2?midParts:darkParts,0,y/2+1.2,z,112,y-2.4,1.18);pushSeats(0,y,z,0,108,146,false,.5);}
  box(darkParts,0,6.7,-56.3,114,13.6,.8);
  box(midParts,0,14.1,-51.8,114,.42,10.2,0,-.13);
  for(let b=-50;b<=50;b+=20)box(darkParts,b,13.6,-51.8,.5,.55,9.6,0,-.13);
  for(const side of [-1,1]){
    for(let r=0;r<6;r++){const y=.7+r*.65,x=side*(60.2+r*1.15);box(r%2?midParts:darkParts,x,y/2-.1,0,1.18,y+.2,76);pushSeats(x,y,0,side<0?Math.PI/2:-Math.PI/2,72,94,true,side<0?.75:.25);}
    box(midParts,side*66.8,4.75,0,.6,1.5,76);box(trimParts,side*66.45,5.05,0,.15,.28,76);
    for(let r=0;r<5;r++){const y=6+r*.8,x=side*(67.6+r*1.15);box(r%2?midParts:darkParts,x,y/2+1,0,1.18,y-2,76);pushSeats(x,y,0,side<0?Math.PI/2:-Math.PI/2,72,94,true,side<0?.75:.25);}
    box(darkParts,side*73.7,5.7,0,.8,11.6,78);
    const roof=new THREE.BoxGeometry(9.2,.4,78);roof.rotateZ(side*.13);roof.translate(side*69.9,12.1,0);midParts.push(roof);
  }
  for(let r=0;r<4;r++){const y=.65+r*.52,z=40.6+r*1.15;box(r%2?midParts:darkParts,0,y/2-.1,z,112,y+.2,1.18);pushSeats(0,y,z,Math.PI,108,142,false,.5);}
  box(midParts,0,1.4,45.3,112,2.8,.6);
  for(const side of [-1,1])for(let r=0;r<4;r++){
    const dist=r*1.2,cx=side*(59+dist*.7),cz=-41-dist*.7,y=.9+r*.75;
    box(r%2?midParts:darkParts,cx,y/2-.1,cz,12,y+.2,1.2,side*-Math.PI/4);
  }
  scene.add(
    Object.assign(new THREE.Mesh(mergeGeometries(darkParts),smoothMat(0x1a2630,.84,.08)),{name:'stadium-stands',receiveShadow:true}),
    Object.assign(new THREE.Mesh(mergeGeometries(midParts),smoothMat(0x283844,.68,.18)),{name:'stadium-stands',receiveShadow:true}),
    Object.assign(new THREE.Mesh(mergeGeometries(trimParts),smoothMat(0x52a8cc,.35,.15,{emissive:0x3992b8,emissiveIntensity:.72})),{name:'stadium-stands'})
  );
  const specGeo=mergeGeometries([
    new THREE.CylinderGeometry(.24,.18,.69,6).scale(1,1,.67).translate(0,.35,0),
    new THREE.IcosahedronGeometry(.136,0).translate(0,.81,0)
  ]);
  const crowd=new THREE.InstancedMesh(specGeo,new THREE.MeshStandardMaterial({roughness:.84,metalness:.02}),seats.length);
  const m=new THREE.Matrix4(),c=new THREE.Color(),palette=[0x263843,0xcfd6db,0x435d68,0xb8965d,0x304550],baseY=new Float32Array(seats.length);
  seats.forEach((s,i)=>{
    m.makeRotationY(s.ry);m.setPosition(s.x,s.y,s.z);crowd.setMatrixAt(i,m);baseY[i]=s.y;
    const pick=s.hash<.32?KIT[s.hash<s.teamBias*.32?0:1]:palette[Math.floor(s.hash*29)%palette.length];
    c.setHex(pick).offsetHSL(0,0,(s.hash-.5)*.08);crowd.setColorAt(i,c);
  });
  crowd.instanceMatrix.needsUpdate=true;if(crowd.instanceColor)crowd.instanceColor.needsUpdate=true;
  crowd.computeBoundingSphere();crowd.frustumCulled=true;crowd.name='stadium-crowd';scene.add(crowd);
  return {crowd,baseY};
}

function createFloodlightLampTexture(){
  if(typeof document!=='undefined'){
    const [c,ctx]=makeCanvas(128,64);
    ctx.fillStyle='#1d2a34';ctx.fillRect(0,0,128,64);
    for(let row=0;row<4;row++)for(let col=0;col<8;col++){
      const x=8+col*15,y=7+row*14,g=ctx.createRadialGradient(x+5,y+5,1,x+5,y+5,7);
      g.addColorStop(0,'#ffffff');g.addColorStop(.6,'#eef5ff');g.addColorStop(1,'#4c6275');
      ctx.fillStyle=g;ctx.fillRect(x,y,11,10);
    }
    const t=new THREE.CanvasTexture(c);t.colorSpace=THREE.SRGBColorSpace;return t;
  }
  const t=new THREE.DataTexture(new Uint8Array([240,246,255,255]),1,1,THREE.RGBAFormat);t.colorSpace=THREE.SRGBColorSpace;t.needsUpdate=true;return t;
}

function floodlights(scene){
  const steelParts=[],lampParts=[],coneParts=[];
  const glowTex=softRadialTexture(238,246,255,2.1,64);
  const glowMat=new THREE.SpriteMaterial({map:glowTex,color:0xeaf4ff,transparent:true,opacity:.56,blending:THREE.AdditiveBlending,depthWrite:false,fog:false});
  const beamMat=new THREE.MeshBasicMaterial({color:0xe8f3ff,vertexColors:true,transparent:true,opacity:.075,blending:THREE.AdditiveBlending,side:THREE.DoubleSide,depthWrite:false});
  const p=new THREE.Vector3(),q=new THREE.Quaternion(),e=new THREE.Euler(),s=new THREE.Vector3(1,1,1);
  for(const side of [-1,1])for(const end of [-1,1]){
    const tx=side*68.5,tz=end*49.5,ry=Math.atan2(-tx,-tz);
    const towerMat=new THREE.Matrix4().compose(p.set(tx,0,tz),q.setFromEuler(e.set(0,ry,0)),s);
    const headMat=new THREE.Matrix4().compose(p.set(0,30.6,.9),q.setFromEuler(e.set(.46,0,0)),s).premultiply(towerMat);
    steelParts.push(
      new THREE.BoxGeometry(2.8,1.4,2.8).translate(0,.7,0).applyMatrix4(towerMat),
      new THREE.CylinderGeometry(.42,.88,30,12).translate(0,15.5,0).applyMatrix4(towerMat),
      new THREE.BoxGeometry(6.8,2.4,.5).applyMatrix4(headMat)
    );
    lampParts.push(new THREE.PlaneGeometry(6.1,1.85).translate(0,0,.28).applyMatrix4(headMat));
    const cone=new THREE.ConeGeometry(9.5,22,16,6,true),cPos=cone.attributes.position,cols=new Float32Array(cPos.count*3);
    for(let i=0;i<cPos.count;i++){
      const t=THREE.MathUtils.clamp((cPos.getY(i)+11)/22,0,1),falloff=t*t;
      cols[i*3]=cols[i*3+1]=cols[i*3+2]=falloff;
    }
    cone.setAttribute('color',new THREE.BufferAttribute(cols,3));
    cone.rotateX(-Math.PI/2).translate(0,0,11.2).applyMatrix4(headMat);
    coneParts.push(cone);
    const glow=new THREE.Sprite(glowMat);glow.position.set(0,0,.7).applyMatrix4(headMat);glow.scale.set(22,22,1);glow.name='floodlight-glow';glow.renderOrder=4;
    scene.add(glow);
  }
  const mergedBeams=mergeGeometries(coneParts);
  const beamPos=mergedBeams.attributes.position,bCols=new Float32Array(beamPos.count*3);
  const perConeVerts=beamPos.count/4;
  for(let k=0;k<4;k++){
    const tx=k<2?-68.5:68.5,tz=(k%2===0)?-49.5:49.5,ry=Math.atan2(-tx,-tz);
    const towerMat=new THREE.Matrix4().compose(p.set(tx,0,tz),q.setFromEuler(e.set(0,ry,0)),s);
    const headPos=new THREE.Vector3(0,30.6,.9).applyMatrix4(towerMat);
    for(let v=0;v<perConeVerts;v++){
      const idx=(k*perConeVerts+v)*3,d=Math.hypot(beamPos.array[idx]-headPos.x,beamPos.array[idx+1]-headPos.y,beamPos.array[idx+2]-headPos.z);
      const t=THREE.MathUtils.clamp(1-d/22.5,0,1),f=t*t;
      bCols[idx]=bCols[idx+1]=bCols[idx+2]=f;
    }
  }
  mergedBeams.setAttribute('color',new THREE.BufferAttribute(bCols,3));
  scene.add(
    Object.assign(new THREE.Mesh(mergeGeometries(steelParts),smoothMat(0x25333d,.42,.65)),{name:'floodlight-towers'}),
    Object.assign(new THREE.Mesh(mergeGeometries(lampParts),new THREE.MeshBasicMaterial({map:createFloodlightLampTexture(),color:new THREE.Color(2.5,2.45,2.25),toneMapped:false})),{name:'floodlight-lamps'}),
    Object.assign(new THREE.Mesh(mergedBeams,beamMat),{name:'floodlight-beams',renderOrder:4})
  );
}

export function updateCrowd(world,dt=1/60,celebrating=false,reaction=null){
  if(!world.crowd||!world.userData?.crowdBaseY)return;
  const peak=reaction?.strength||0,save=reaction?.type==='save';
  world.userData.crowdPhase+=dt*(celebrating?11:2.2+(save?7:3)*peak);
  const arr=world.crowd.instanceMatrix.array,baseY=world.userData.crowdBaseY,phase=world.userData.crowdPhase;
  for(let i=0;i<baseY.length;i++){
    const j=i*16,x=arr[j+12],homeEnd=reaction?.team===0?1:-1;
    const standWave=Math.sin(phase-x*.12+arr[j+14]*.06)*.5+.5;
    const individual=Math.sin(phase+i*1.732)*.5+.5;
    const jump=celebrating
      ?.054+(.12+.075*smoothstep(-22,34,homeEnd*x))*(standWave*.62+individual*.38)
      :individual*.045+peak*(save?.15*standWave:.069*individual);
    arr[j+13]=baseY[i]+jump;
  }
  world.crowd.instanceMatrix.needsUpdate=true;
}
function selection(color){
  const group=new THREE.Group(),ring=mesh(new THREE.RingGeometry(.65,.71,48),new THREE.MeshBasicMaterial({color,side:THREE.DoubleSide,toneMapped:false}),group,0,.09);
  ring.rotation.x=-Math.PI/2;ring.renderOrder=2;
  const pointer=mesh(new THREE.ConeGeometry(.18,.32,4),new THREE.MeshBasicMaterial({color,toneMapped:false}),group,0,2.53);
  pointer.rotation.z=Math.PI;group.userData.pointer=pointer;return group;
}

export function fitWideCamera(camera,aspect){
  camera.aspect=aspect;camera.updateProjectionMatrix();let distance=90;
  const direction=new THREE.Vector3(0,1,.88).normalize(),point=new THREE.Vector3();
  for(let n=0;n<55;n++){
    camera.position.copy(direction).multiplyScalar(distance);camera.lookAt(0,0,0);camera.updateMatrixWorld(true);
    let fits=true;
    for(const x of [-HALF_X-5,HALF_X+5])for(const z of [-HALF_Z-6,HALF_Z+6])for(const y of [0,4]){
      point.set(x,y,z).project(camera);if(Math.abs(point.x)>.92||Math.abs(point.y)>.92)fits=false;
    }
    if(fits)return distance;distance*=1.06;
  }
  return distance;
}

// Include the controlled receiver as well as the ball, so a pass never causes
// the camera to abandon the player the human needs to steer.
export function followFrame(ball,active,aspect=1.5,out=null){
  const fx=ball.x*.65+active.x*.35,fz=ball.z*.65+active.z*.35;
  const spread=Math.max(Math.abs(ball.x-active.x)/Math.max(.65,aspect),Math.abs(ball.z-active.z));
  const distance=Math.max(38,spread*2+28);
  if(out){out.focus.set(fx,0,fz);out.distance=distance;return out;}
  return {focus:new THREE.Vector3(fx,0,fz),distance};
}

// Use the receiver as the secondary focus in flight. Cap the distance to
// a trailing defender so a breakaway doesn't zoom out to a stadium view.
export function matchFrame(ball,active,aspect,out){
  const frame=followFrame(ball,active,aspect,out);
  const limit=Math.min(1,Math.max(.6,aspect));
  frame.focus.x=ball.x+THREE.MathUtils.clamp(frame.focus.x-ball.x,-5*limit,5*limit);
  frame.focus.z=ball.z+THREE.MathUtils.clamp(frame.focus.z-ball.z,-4,4);
  frame.distance=38+13*Math.tanh((frame.distance-38)/20);
  return frame;
}

// The server has already reset for kickoff. Hold the finish in the net
// for the goal interval, using the actual crossing point from the event.
export function goalBall(event,pause,out={vx:0,vy:0,vz:0}){
  const t=Math.max(0,2-pause),depth=24*(1-Math.exp(-25*t))+4*Math.sin(t*20)*Math.exp(-4*t);
  out.x=event.team===0?W+depth:0-depth;out.y=event.y;out.z=Math.max(0,(event.z||0)-49*t*t);
  return out;
}

export function broadcastCameraPose(frame,lookAhead=null,outPos=null,outTarget=null){
  const d=frame.distance*1.3-12.5; // close for normal play, pulls back as ball and player separate
  const tx=frame.focus.x+(lookAhead?.x||0),tz=frame.focus.z+(lookAhead?.z||0);
  const pos=outPos||new THREE.Vector3(),target=outTarget||new THREE.Vector3();
  target.set(tx,0,tz);
  pos.set(tx,d*.58,tz+d*1.04);
  return {position:pos,target};
}

// Lower touchline lens for dribbling. Pull back for high balls and
// narrower screens, with the same control axes as the broadcast lens.
export function sidelineCameraPose(frame,look,aspect,height,pos,target){
  const d=25+Math.max(0,frame.distance-38)*1.18+Math.max(0,1.35-aspect)*10+Math.max(0,height-2)*2;
  target.set(frame.focus.x+look.x,.7+Math.max(0,height-1)*.28,frame.focus.z+look.z);
  pos.set(target.x,d*.39,target.z+d);
  return {position:pos,target};
}

export function selectQuality({width=1280,height=720,dpr=1,coarsePointer=false,hardwareConcurrency=8}={}){
  if(coarsePointer||Math.min(width,height)<600||width<760)return 'low';
  if(hardwareConcurrency>0&&hardwareConcurrency<=2)return 'low';
  if(dpr>2&&width<900)return 'low';
  return 'high';
}
export function createQualityMonitor(initial='high'){return {quality:initial,avgFrameMs:16.7,slowMs:0};}
export function updateQualityMonitor(state,frameMs){
  if(!Number.isFinite(frameMs)||frameMs<=0)return state.quality;
  const dt=Math.min(100,Math.max(1,frameMs));
  state.avgFrameMs=state.avgFrameMs*.9+dt*.1;
  if(state.quality==='high'){
    if(state.avgFrameMs>19){state.slowMs+=dt;if(state.slowMs>=2000)state.quality='low';}
    else{state.slowMs=Math.max(0,state.slowMs-dt*.5);}
  }
  return state.quality;
}

function createNightEnvScene(){
  const env=new THREE.Scene();env.background=new THREE.Color(0x07111c);
  const boxGeo=new THREE.BoxGeometry(1,1,1);boxGeo.deleteAttribute('uv');
  const wallMat=new THREE.MeshLambertMaterial({color:0x0b1724,emissive:0x0a1622,side:THREE.BackSide});
  const room=new THREE.Mesh(boxGeo,wallMat);room.scale.set(42,26,34);room.position.y=7;env.add(room);
  const turfGeo=new THREE.PlaneGeometry(40,32);turfGeo.rotateX(-Math.PI/2);
  const turfBounce=new THREE.Mesh(turfGeo,new THREE.MeshLambertMaterial({color:0x000000,emissive:0x1b4228,emissiveIntensity:1.1}));
  turfBounce.position.y=-3.5;env.add(turfBounce);
  const panelGeo=new THREE.PlaneGeometry(5.5,2.4);
  const panelMat=new THREE.MeshLambertMaterial({color:0x000000,emissive:0xeaf4ff,emissiveIntensity:9,side:THREE.DoubleSide});
  for(const sx of [-1,1])for(const sz of [-1,1]){
    const panel=new THREE.Mesh(panelGeo,panelMat);
    panel.position.set(sx*16,13.5,sz*12);panel.lookAt(0,0,0);env.add(panel);
  }
  const rimMat=new THREE.MeshLambertMaterial({color:0x000000,emissive:0x2b5570,emissiveIntensity:1.5,side:THREE.DoubleSide});
  for(const sz of [-1,1]){
    const rim=new THREE.Mesh(panelGeo,rimMat);
    rim.scale.set(5.5,.6,1);rim.position.set(0,3,sz*15.5);rim.lookAt(0,0,0);env.add(rim);
  }
  return env;
}
function disposeSceneObjects(root){
  const geos=new Set(),mats=new Set(),texs=new Set();
  root.traverse(obj=>{
    if(obj.geometry)geos.add(obj.geometry);
    const list=Array.isArray(obj.material)?obj.material:[obj.material];
    for(const m of list){
      if(!m)continue;mats.add(m);
      for(const k of ['map','normalMap','roughnessMap','alphaMap','bumpMap','aoMap','emissiveMap','metalnessMap'])if(m[k])texs.add(m[k]);
    }
  });
  for(const g of geos)g.dispose();
  for(const t of texs)t.dispose();
  for(const m of mats)m.dispose();
}

export function createWorld(){
  const userData={
    crowdBaseY:null,crowdPhase:0,ballInitialized:false,ballSpin:new THREE.Vector3(),ballPrediction:{},pitchTextures:[],
    fxTransform:new THREE.Object3D(),fxColor:new THREE.Color(),nextTurf:0,
    turfParticles:Array.from({length:MAX_TURF},()=>({age:0,life:0}))
  };
  const scene=new THREE.Scene();scene.background=new THREE.Color(0x071019);scene.fog=new THREE.Fog(0x0f1f2d,175,440);
  scene.add(skyDome());
  scene.add(new THREE.HemisphereLight(0xa8c6e8,0x172d1f,.75));
  const keyLight=new THREE.DirectionalLight(0xfff4dd,3.15);
  keyLight.position.set(-28,62,34);keyLight.castShadow=true;
  keyLight.shadow.mapSize.set(2048,2048);
  Object.assign(keyLight.shadow.camera,{left:-36,right:36,top:28,bottom:-28,near:12,far:145});
  keyLight.shadow.normalBias=.035;keyLight.shadow.bias=-.00025;keyLight.shadow.radius=2;
  scene.add(keyLight,keyLight.target);
  const fillLight=new THREE.DirectionalLight(0xc4dcff,.7);fillLight.position.set(42,48,-36);scene.add(fillLight);
  const rimLight=new THREE.DirectionalLight(0xe6f3ff,.75);rimLight.position.set(22,34,-44);scene.add(rimLight);
  const apron=mesh(new THREE.BoxGeometry(122,.8,84),smoothMat(0x284929,.92,.02),scene,0,-.43);apron.receiveShadow=true;
  const netAlphaTex=createNetAlphaTexture();
  const leftGoal=goal(-1,netAlphaTex),rightGoal=goal(1,netAlphaTex);
  scene.add(turfPitch(userData),pitchMarkings(),leftGoal,rightGoal);
  perimeterBoards(scene);const {crowd,baseY}=stadiumAndCrowd(scene);userData.crowdBaseY=baseY;floodlights(scene);
  technicalArea(scene);
  const flags=cornerFlags(scene);updateFlags(flags,0);
  const players=new Map();for(let id=0;id<22;id++){const model=createPlayerModel({id,team:Math.floor(id/11),n:id%11+1});players.set(id,model);scene.add(model);}
  const referee=createPlayerModel({id:22,n:0,role:'REF'});scene.add(referee);
  const ballTex=createBallTextures();
  const ballGeometry=new THREE.SphereGeometry(BALL_RADIUS,32,24);
  const ballMat=new THREE.MeshPhysicalMaterial({map:ballTex.map,bumpMap:ballTex.bumpMap,bumpScale:.012,roughness:.3,metalness:.04,clearcoat:.6,clearcoatRoughness:.2});
  const ball=mesh(ballGeometry,ballMat,scene,0,BALL_HEIGHT);ball.castShadow=true;ball.name='match-ball';
  const shadowPlane=new THREE.PlaneGeometry(.68,.68),shadowTex=softRadialTexture(7,24,28,1.9,32);
  const ballShadow=mesh(shadowPlane,new THREE.MeshBasicMaterial({map:shadowTex,transparent:true,opacity:.4,depthWrite:false}),scene,0,.06);ballShadow.rotation.x=-Math.PI/2;ballShadow.renderOrder=2;
  const selected=selection(0xd5f581),opponent=selection(0xd6e2e5);opponent.userData.pointer.visible=false;scene.add(selected,opponent);
  const receiver=selection(0xffd986);receiver.userData.pointer.visible=false;scene.add(receiver);
  const energy=new THREE.Group();mesh(new THREE.BoxGeometry(1.32,.083,.075),dark,energy);
  const energyFill=mesh(new THREE.BoxGeometry(1.26,.065,.09),new THREE.MeshBasicMaterial({color:0xd5f581,toneMapped:false}),energy);scene.add(energy);
  const charge=new THREE.Group();mesh(new THREE.BoxGeometry(3,.18,.12),dark,charge);
  const chargeFill=mesh(new THREE.BoxGeometry(2.9,.13,.14),new THREE.MeshBasicMaterial({color:0xffbb70,toneMapped:false}),charge);scene.add(charge);
  const aim=new THREE.ArrowHelper(new THREE.Vector3(1,0,0),new THREE.Vector3(),1.25,0xd5f581,.4,.29);scene.add(aim);
  const aimCurveDots=pooledInstances(scene,'aimCurveDots',new THREE.SphereGeometry(1,8,5).scale(1,.24,1),
    new THREE.MeshBasicMaterial({color:0xe5ffac,transparent:true,opacity:.85,depthWrite:false,toneMapped:false}),MAX_DOTS);
  const ballTrail=pooledInstances(scene,'ballTrail',new THREE.SphereGeometry(1,8,5),
    new THREE.MeshBasicMaterial({color:0xdceeff,transparent:true,opacity:.22,depthWrite:false,toneMapped:false}),MAX_WAKE);
  const turfSpray=pooledInstances(scene,'turfSpray',new THREE.ConeGeometry(.5,1,3),smoothMat(0xffffff,.89,0),MAX_TURF);
  turfSpray.setColorAt(0,userData.fxColor.setHex(0xffffff));
  turfSpray.instanceColor.setUsage(THREE.DynamicDrawUsage);
  const passLineGeo=new THREE.BufferGeometry().setFromPoints([new THREE.Vector3(0,.08,0),new THREE.Vector3(1,.08,0)]);
  const passLine=new THREE.Line(passLineGeo,new THREE.LineBasicMaterial({color:0xd5f581,transparent:true,opacity:.72,toneMapped:false}));
  passLine.visible=false;passLine.renderOrder=3;scene.add(passLine);
  const switchRing=selection(0x7be0ff);switchRing.userData.pointer.scale.setScalar(.75);switchRing.visible=false;scene.add(switchRing);
  const setPieceTarget=mesh(new THREE.RingGeometry(.85,1.15,32),new THREE.MeshBasicMaterial({color:0xffe066,side:THREE.DoubleSide,transparent:true,opacity:.85,toneMapped:false}),scene,0,.1);
  setPieceTarget.rotation.x=-Math.PI/2;setPieceTarget.visible=false;setPieceTarget.renderOrder=3;
  const camera=new THREE.PerspectiveCamera(WIDE_FOV,1.5,.1,1000);fitWideCamera(camera,1.5);
  return {scene,camera,players,referee,ball,ballShadow,selected,opponent,receiver,energy,energyFill,charge,chargeFill,aim,aimCurveDots,
    ballTrail,turfSpray,passLine,switchRing,setPieceTarget,crowd,flags,keyLight,goals:[leftGoal,rightGoal],userData};
}

export function create3DView(canvas,onUnavailable=()=>{}){
  const renderer=new THREE.WebGLRenderer({canvas,antialias:true});
  const initRect=canvas.parentElement?.getBoundingClientRect?.()||{width:1280,height:720};
  const qualityMonitor=createQualityMonitor(selectQuality({
    width:initRect.width||1280,
    height:initRect.height||720,
    dpr:window.devicePixelRatio||1,
    coarsePointer:typeof window.matchMedia==='function'&&window.matchMedia('(pointer: coarse)').matches,
    hardwareConcurrency:navigator?.hardwareConcurrency||8
  }));
  renderer.setPixelRatio(Math.min(window.devicePixelRatio||1,qualityMonitor.quality==='high'?1.75:1.25));
  renderer.outputColorSpace=THREE.SRGBColorSpace;
  renderer.toneMapping=THREE.ACESFilmicToneMapping;renderer.toneMappingExposure=1.05;
  renderer.shadowMap.enabled=true;renderer.shadowMap.type=THREE.PCFShadowMap;
  const world=createWorld();
  const maxAniso=Math.min(8,renderer.capabilities?.getMaxAnisotropy?.()||1);
  for(const t of world.userData.pitchTextures||[])if(t){t.anisotropy=maxAniso;t.needsUpdate=true;}
  let envRT=null;
  // PMREM and the composer render into half-float targets; without support they would draw blank frames.
  const floatTargets=!!(renderer.extensions?.has?.('EXT_color_buffer_float')||renderer.extensions?.has?.('EXT_color_buffer_half_float'));
  if(!floatTargets)qualityMonitor.quality='low';
  if(floatTargets)try{
    const pmrem=new THREE.PMREMGenerator(renderer);
    pmrem.compileEquirectangularShader?.();
    const envScene=createNightEnvScene();
    envRT=pmrem.fromScene(envScene,.04);
    world.scene.environment=envRT.texture;
    world.scene.environmentIntensity=.68;
    disposeSceneObjects(envScene);
    pmrem.dispose();
  }catch{envRT=null;}

  let composer=null,bloomPass=null,fxaaPass=null;
  const buildComposer=(w,h)=>{
    if(composer||qualityMonitor.quality!=='high')return;
    const cw=Math.max(32,w),ch=Math.max(32,h);
    try{
      const c=new EffectComposer(renderer);
      c.addPass(new RenderPass(world.scene,world.camera));
      bloomPass=new UnrealBloomPass(new THREE.Vector2(cw,ch),.2,.35,.98);
      c.addPass(bloomPass);
      c.addPass(new OutputPass());
      fxaaPass=new FXAAPass();
      c.addPass(fxaaPass);
      c.setSize(cw,ch);
      composer=c;
    }catch{
      composer=null;bloomPass=null;fxaaPass=null;
    }
  };
  const teardownComposer=()=>{
    if(!composer)return;
    for(const pass of composer.passes||[])pass.dispose?.();
    composer.dispose?.();
    composer=null;bloomPass=null;fxaaPass=null;
  };
  const applyQuality=q=>{
    const dpr=Math.min(window.devicePixelRatio||1,q==='high'?1.75:1.25);
    renderer.setPixelRatio(dpr);
    const shadowSize=q==='high'?2048:1024;
    if(world.keyLight&&world.keyLight.shadow.mapSize.x!==shadowSize){
      world.keyLight.shadow.mapSize.set(shadowSize,shadowSize);
      if(world.keyLight.shadow.map){world.keyLight.shadow.map.dispose();world.keyLight.shadow.map=null;}
    }
    if(q==='low')teardownComposer();
    composer?.setPixelRatio?.(dpr);
  };
  applyQuality(qualityMonitor.quality);
  buildComposer(Math.max(1,Math.round(initRect.width||1280)),Math.max(1,Math.round(initRect.height||720)));

  let cameraMode='follow',lastTime=0,prevPerf=0,lastGame=null,snapshotAt=0,cameraReady=false,cameraDistance=38,lastShadowSpan=-1;
  let lastMode,lastSeq=-1,goalEvent=null,goalAt=0,stagedGoal=null,scorerModel=null,foulEvent=null,foulAt=-Infinity,cardAt=-Infinity,saveAt=-Infinity;
  const poses=new Map([...world.players.keys()].map(id=>[id,{view:{},slideSpray:0}]));
  const crowdReaction={type:null,strength:0,team:null};
  const netBall={x:0,y:0,z:0,vx:0,vy:0,vz:0};
  const focus=new THREE.Vector3(),lookAhead=new THREE.Vector3(),desiredLook=new THREE.Vector3(),direction=new THREE.Vector3();
  const followScratch={focus:new THREE.Vector3(),distance:38},camPosePos=new THREE.Vector3(),camPoseTarget=new THREE.Vector3();
  const restartPos=new THREE.Vector3(),restartTarget=new THREE.Vector3();
  function captureEvents(game,mode,now){
    const events=game.events,seq=game.eventSeq??events?.[events.length-1]?.seq??-1;
    const rematch=seq<lastSeq&&(lastGame?.phase==='ended'||(game.phase==='kickoff'&&seq===0));
    if(lastMode!==mode||rematch||(mode!=='online'&&lastGame&&game!==lastGame)){
      lastSeq=-1;goalEvent=stagedGoal=foulEvent=null;scorerModel=null;
      foulAt=cardAt=saveAt=-Infinity;cameraReady=false;
      for(const pose of poses.values()){pose.hasLive=false;pose.slideSpray=0;}
      for(const blade of world.userData.turfParticles)blade.age=blade.life;
    }
    lastMode=mode;
    if(seq<lastSeq)return;
    const first=lastSeq<0;
    for(const e of events||[]){
      if(e.seq<=lastSeq)continue;
      if(e.type==='goal'){
        goalEvent=e;goalAt=now-Math.max(0,2-(game.pause??2))*1000;
      }else if(e.type==='foul'||e.type==='card'){
        foulEvent=e;foulAt=now;
        if(e.type==='card')cardAt=now;
      }
      if(first&&e.seq<seq-3)continue;
      if(e.type==='save')saveAt=now;
      if(e.type==='turf')sprayTurf(world,e.x,e.y,clamp(Math.round(e.count||8),1,16),e.dirX,e.dirY);
      if(e.type==='tackle')sprayTurf(world,e.x,e.y,e.slide?7:4,0,0,e.slide?.82:.58);
      if(e.type==='kick'&&e.power>=.67)sprayTurf(world,e.x,e.y,Math.round(4+6*e.power),game.ball.vx,game.ball.vy,.67);
    }
    if(game.lastFoul&&game.lastFoul.seq>(foulEvent?.seq??lastSeq)){
      foulEvent=game.lastFoul;foulAt=now;
      if(game.referee?.card)cardAt=now;
    }
    lastSeq=seq;
  }
  function stageGoal(game){
    stagedGoal=goalEvent;scorerModel=null;
    const goalX=goalEvent.team?0:W;
    const scorer=game.players.find(p=>p.id===goalEvent.scorerId&&p.team===goalEvent.team&&!p.sentOff)
      ||(goalEvent.ownGoal?game.players.filter(p=>p.team===goalEvent.team&&!p.sentOff&&p.n!==1).sort((a,b)=>Math.hypot(a.x-goalX,a.y-goalEvent.y)-Math.hypot(b.x-goalX,b.y-goalEvent.y))[0]:null);
    for(const p of game.players){
      const state=poses.get(p.id);
      state.startX=state.hasLive?state.x:p.x;state.startY=state.hasLive?state.y:p.y;
      state.startFx=state.hasLive?state.fx:p.fx;state.startFy=state.hasLive?state.fy:p.fy;
      state.celebrate=false;
    }
    if(!scorer)return;
    scorerModel=world.players.get(scorer.id);
    const leader=poses.get(scorer.id),end=goalEvent.team===0?1:-1;
    if(!leader.hasLive){
      leader.startX=(end>0?W:0)-end*99;leader.startY=clamp(goalEvent.y,85,H-85);
    }
    const sideline=leader.startY<H/2?24:H-24;
    const dx=(end>0?W-25:25)-leader.startX,dy=sideline-leader.startY,length=Math.hypot(dx,dy)||1;
    leader.celebrate=true;leader.runX=dx/length;leader.runY=dy/length;
    leader.runDistance=Math.min(68,length);
    const nearby=game.players.filter(p=>p.team===scorer.team&&p.id!==scorer.id&&!p.sentOff&&p.n!==1);
    const distance=p=>{
      const state=poses.get(p.id);
      return Math.hypot(state.startX-leader.startX,state.startY-leader.startY);
    };
    nearby.sort((a,b)=>distance(a)-distance(b));
    nearby.slice(0,4).forEach((p,i)=>{
      const state=poses.get(p.id),spread=(i-1.5)*11;
      if(!leader.hasLive){
        state.startX=leader.startX-end*(24+i*11);state.startY=leader.startY+spread*2;
      }
      const x=leader.startX+leader.runX*36-leader.runY*spread-end*11-state.startX;
      const y=leader.startY+leader.runY*36+leader.runX*spread-state.startY;
      const gap=Math.hypot(x,y)||1;
      state.celebrate=true;state.runX=x/gap;state.runY=y/gap;state.runDistance=Math.min(62,gap);
    });
  }
  function goalPose(state,pose,isScorer,age){
    const running=state.celebrate;
    const start=isScorer?.35:.5;
    const t=clamp((age-start)/1.35,0,1),progress=1-(1-t)**2;
    pose.x=state.startX+(running?state.runX*state.runDistance*progress:0);
    pose.y=state.startY+(running?state.runY*state.runDistance*progress:0);
    pose.fx=running&&age>=start?state.runX:state.startFx;
    pose.fy=running&&age>=start?state.runY:state.startFy;
    const speed=running&&t>0?state.runDistance*2*(1-t)/1.35:0;
    pose.vx=speed?state.runX*speed:0;pose.vy=speed?state.runY*speed:0;
    pose.motion=null;pose.motionTime=0;pose.duel=false;pose.stun=0;
    pose.celebrate=running&&age>=start;pose.isScorer=isScorer;pose.celebrationTime=Math.max(0,age-start);
  }
  const updateShadowFrustum=(fx,fz,span)=>{
    const sun=world.keyLight;if(!sun)return;
    const sc=sun.shadow.camera;
    if(cameraMode==='wide'){
      sun.target.position.set(0,0,0);sun.position.set(-28,62,34);sun.target.updateMatrixWorld();
      if(lastShadowSpan!==-999){
        Object.assign(sc,{left:-68,right:68,top:54,bottom:-54});sc.updateProjectionMatrix();lastShadowSpan=-999;
      }
      return;
    }
    const step=(span*2)/Math.max(1024,sun.shadow.mapSize.x);
    const sx=Math.round(fx/step)*step,sz=Math.round(fz/step)*step;
    sun.target.position.set(sx,0,sz);sun.position.set(sx-26,58,sz+32);sun.target.updateMatrixWorld();
    if(Math.abs(span-lastShadowSpan)>1.5){
      const hy=span*.76;
      sc.left=-span;sc.right=span;sc.top=hy;sc.bottom=-hy;
      sc.updateProjectionMatrix();lastShadowSpan=span;
    }
  };
  const resize=()=>{
    const rect=canvas.parentElement.getBoundingClientRect(),width=Math.max(1,Math.round(rect.width)),height=Math.max(1,Math.round(rect.height));
    renderer.setSize(width,height,false);
    composer?.setPixelRatio?.(Math.min(renderer.getPixelRatio(),Math.sqrt(2.4e6/Math.max(1,width*height))));
    composer?.setSize(Math.max(32,width),Math.max(32,height));
    world.camera.aspect=width/height;
    world.camera.fov=cameraMode==='wide'?WIDE_FOV:BROADCAST_FOV;
    world.camera.updateProjectionMatrix();
    if(cameraMode==='wide')fitWideCamera(world.camera,width/height);
  };
  const observer=new ResizeObserver(resize);observer.observe(canvas.parentElement);resize();
  canvas.addEventListener('webglcontextlost',event=>{event.preventDefault();onUnavailable();});
  return {
    setCameraMode(value){cameraMode=value;cameraReady=false;lastShadowSpan=-1;resize();},
    render(game,{team=0,mode='lobby',input={},chargeStart=0,chargeAction="",now=0}={}){
      const rawMs=prevPerf>0?now-prevPerf:0;prevPerf=now;
      if(rawMs>0&&rawMs<1000&&!globalThis.document?.hidden&&qualityMonitor.quality==='high'){
        if(updateQualityMonitor(qualityMonitor,rawMs)==='low'){applyQuality('low');resize();}
      }
      const dt=Math.min(.1,Math.max(1/240,(now-lastTime)/1000));lastTime=now;
      captureEvents(game,mode,now);
      if(game!==lastGame){lastGame=game;snapshotAt=now;}
      const playing=game.phase==='playing',finishing=game.phase==='goal'&&!!goalEvent;
      if(finishing&&stagedGoal!==goalEvent)stageGoal(game);
      if(!finishing)stagedGoal=null;
      const goalAge=finishing?Math.max(0,(now-goalAt)/1000,2-(game.pause??2)):0;
      const displayBall=finishing?goalBall(goalEvent,2-goalAge,netBall):game.ball;
      const power=chargeStart?clamp(.18+(now-chargeStart)/(chargeAction==='shoot'?820:650),0,1):0;
      const online=mode==='online',prediction=online&&playing?Math.min(.1,(now-snapshotAt)/1000):0;
      const sp=game.phase==='setpiece'?game.setPiece:null;
      const isHumanSetPiece=sp?.team===team;
      const apObj=game.players[game.selected[team]];
      const chargePlayer=isHumanSetPiece?game.players[sp.takerId]:apObj;
      const foulAge=(now-foulAt)/1000;
      for(const player of game.players){
        const model=world.players.get(player.id),state=poses.get(player.id);
        if(!model)continue;
        if(playing){
          state.x=player.x;state.y=player.y;state.fx=player.fx;state.fy=player.fy;state.hasLive=true;
        }
        const charging=power&&player.id===chargePlayer?.id&&(isHumanSetPiece||game.ball.owner===player.id)&&!finishing;
        const stumble=foulEvent?.victimId===player.id&&foulAge<.45?Math.max(0,.55-foulAge*.7):0;
        const restartCurl=game.ball.lastPlayer===player.id&&!player.kickSpin&&player.motionTime>0&&
          (player.motion==='kick'||player.motion==='lob')?game.ball.spin:0;
        let pose=player;
        if(!playing||charging||stumble||restartCurl){
          pose=state.view;
          pose.id=player.id;pose.n=player.n;pose.x=player.x;pose.y=player.y;pose.fx=player.fx;pose.fy=player.fy;
          pose.vx=player.vx;pose.vy=player.vy;
          pose.motion=player.motion;pose.motionTime=player.motionTime;pose.diveDir=player.diveDir;
          pose.duel=player.duel;pose.kickFoot=player.kickFoot;pose.kickSpin=player.kickSpin||restartCurl;pose.sentOff=player.sentOff;
          pose.charge=charging?power:0;pose.stun=Math.max(player.stun||0,stumble);
          pose.celebrate=player.celebrate;pose.isScorer=false;pose.celebrationTime=undefined;
          if(finishing)goalPose(state,pose,player.id===goalEvent.scorerId,goalAge);
          else if(!playing){
            pose.vx=0;pose.vy=0;
            pose.motionTime=Math.max(0,(player.motionTime||0)-(sp&&foulAge<.8?foulAge:.8));
          }
        }
        updatePlayerModel(model,pose,now,dt,online,prediction);
        if(!pose.sentOff&&pose.motion==='slide'&&pose.motionTime>0){
          state.slideSpray+=dt*24;
          const count=Math.floor(state.slideSpray);state.slideSpray-=count;
          if(count)sprayTurf(world,pose.x-pose.fx*5,pose.y-pose.fy*5,count,pose.fx,pose.fy,.64);
        }else state.slideSpray=0;
      }
      if(game.referee)updatePlayerModel(world.referee,game.referee,now,dt,online,prediction);
      world.referee.visible=!!game.referee&&!finishing;
      const active=world.players.get(game.selected[team]),rival=world.players.get(game.selected[1-team]);
      world.selected.visible=mode!=='lobby'&&!finishing;world.opponent.visible=online&&!finishing;
      world.selected.position.copy(active.position);world.opponent.position.copy(rival.position);
      world.selected.userData.pointer.rotation.y=now*.001;
      world.energy.visible=world.selected.visible&&game.players[game.selected[team]].stamina<.995;world.energy.position.copy(active.position);world.energy.position.y=2.25;
      const stamina=game.players[game.selected[team]].stamina;world.energyFill.scale.x=Math.max(.01,stamina);world.energyFill.position.x=-(1-stamina)*.63;
      world.charge.visible=!!chargeStart&&world.selected.visible;world.charge.position.copy(active.position);world.charge.position.y=3.05;
      world.chargeFill.material.color.setHex(chargeAction!=='shoot'?0x7be0ff:input.duel?0xffe066:power>.85?0xff7251:0xd5f581);
      world.chargeFill.scale.x=Math.max(.01,power);world.chargeFill.position.x=-(1-power)*1.45;
      updateBall(world,displayBall,dt,online&&!finishing,prediction);
      updateTurfSpray(world,dt);
      const saveStrength=1-smoothstep(.08,.68,(now-saveAt)/1000),cardStrength=1-smoothstep(.1,1.4,(now-cardAt)/1000);
      crowdReaction.type=saveStrength>cardStrength?'save':'card';
      crowdReaction.strength=Math.max(saveStrength,cardStrength);
      crowdReaction.team=finishing?goalEvent.team:null;
      updateCrowd(world,dt,finishing,crowdReaction);
      updateGoalNets(world,game,now,dt,finishing?goalEvent:null);
      updateFlags(world.flags,now);
      world.receiver.visible=mode!=='lobby'&&!!game.pass;
      if(game.pass){world.receiver.position.set((game.pass.x-W/2)*SCALE,.02,(game.pass.y-H/2)*SCALE);world.receiver.scale.setScalar(.7);}
      const shotRestart=isHumanSetPiece&&sp.kind!=='throwin'&&sp.kind!=='corner';
      const canShoot=sp?shotRestart:(playing||game.phase==='penalty')&&game.ball.owner===apObj.id;
      const showCurve=!!chargeStart&&chargeAction==='shoot'&&world.selected.visible&&canShoot&&!chargePlayer?.sentOff;
      updateAimCurve(world,showCurve?shotPreview(game,chargePlayer,sp?.kind==='penalty'?(sp.aimY||input.y||0):input.y||0,power,input.duel):null);
      world.aim.visible=chargeAction!=='shoot'&&(!!chargeStart||!!input.duel)&&world.selected.visible&&game.ball.owner===game.selected[team];
      if(world.aim.visible){
        const moving=Math.hypot(input.x||0,input.y||0)>.1;
        direction.set(moving?input.x:apObj.fx,0,moving?input.y:apObj.fy);
        direction.normalize();world.aim.setDirection(direction);
        world.aim.position.copy(active.position).addScaledVector(direction,1.25);world.aim.position.y=.12;
      }
      const carrying=world.selected.visible&&game.ball.owner===apObj.id&&chargeAction!=='shoot'&&(chargeStart||isHumanSetPiece);
      if(world.passLine){
        let showLine=false;
        if(carrying&&apObj&&(!isHumanSetPiece||game.setPiece.kind!=='penalty')){
          const ax=isHumanSetPiece?(game.setPiece.aimX??apObj.fx):(Math.hypot(input.x||0,input.y||0)>.1?input.x:apObj.fx);
          const ay=isHumanSetPiece?(game.setPiece.aimY??apObj.fy):(Math.hypot(input.x||0,input.y||0)>.1?input.y:apObj.fy);
          const cand=findPassTarget(game,apObj,chargeAction||'pass',ax,ay,power||.18);
          if(cand){
            const pos=world.passLine.geometry.attributes.position;
            pos.setXYZ(0,(apObj.x-W/2)*SCALE,.09,(apObj.y-H/2)*SCALE);
            pos.setXYZ(1,(cand.x-W/2)*SCALE,.09,(cand.y-H/2)*SCALE);
            pos.needsUpdate=true;world.passLine.frustumCulled=false;showLine=true;
          }
        }
        world.passLine.visible=showLine;
      }
      if(world.switchRing){
        const defending=mode!=='lobby'&&game.phase==='playing'&&game.pass?.team!==team&&game.ball.owner!==game.selected[team]&&(game.ball.owner===null||game.players[game.ball.owner]?.team!==team);
        const nextId=defending?(bestDefenderForSwitch(game,team,game.selected[team])?.id??null):null;
        const nextModel=nextId!==null&&nextId!==game.selected[team]?world.players.get(nextId):null;
        world.switchRing.visible=!!nextModel;
        if(nextModel){world.switchRing.position.copy(nextModel.position);world.switchRing.userData.pointer.rotation.y=-now*.0015;}
      }
      if(world.setPieceTarget){
        world.setPieceTarget.visible=mode!=='lobby'&&isHumanSetPiece&&(game.setPiece.kind==='corner'||game.setPiece.kind==='freekick'||game.setPiece.kind==='penalty');
        if(world.setPieceTarget.visible){
          const {targetX:tx,targetY:ty}=game.setPiece;
          world.setPieceTarget.position.set((tx-W/2)*SCALE,.1,(ty-H/2)*SCALE);
        }
      }
      if(cameraMode!=='wide'){
        if(world.camera.fov!==BROADCAST_FOV){world.camera.fov=BROADCAST_FOV;world.camera.updateProjectionMatrix();}
        const anchor=finishing?world.ball:world.players.get(game.pass?.to)||active;
        const frame=matchFrame(world.ball.position,anchor.position,world.camera.aspect,followScratch);
        const scorerPan=finishing&&scorerModel?smoothstep(.7,1.22,goalAge):0;
        const official=game.referee,foul=game.lastFoul||foulEvent;
        const cardTime=finishing||!official?.card?0:official.signalTime||0;
        const cardPan=cardTime>0?smoothstep(0,.25,1.65-cardTime)*smoothstep(0,.24,cardTime):0;
        const moment=Math.max(scorerPan,cardPan),portrait=Math.max(0,1.2-world.camera.aspect)*8;
        if(finishing){
          frame.distance=lerp(33,30+portrait,scorerPan);
          if(scorerPan>0)frame.focus.lerp(scorerModel.position,scorerPan);
        }
        else if(game.phase==='penalty')frame.distance=35;
        if(cardPan>0){
          const ref=world.referee.position;
          const foulX=Number.isFinite(foul?.x)?(foul.x-W/2)*SCALE:ref.x;
          const foulZ=Number.isFinite(foul?.y)?(foul.y-H/2)*SCALE:ref.z;
          frame.focus.x=lerp(frame.focus.x,lerp(ref.x,foulX,.36),cardPan);
          frame.focus.z=lerp(frame.focus.z,lerp(ref.z,foulZ,.36),cardPan);
          frame.distance=lerp(frame.distance,30+portrait,cardPan);
        }
        const ap=game.players[game.selected[team]];
        const motion=game.players[game.ball.owner]||displayBall;
        const bvx=(motion.vx||0)*SCALE,bvz=(motion.vy||0)*SCALE;
        const ballMoving=Math.hypot(bvx,bvz)>.2;
        const vx=ballMoving?bvx:(ap?.vx||0)*SCALE*.45;
        const vz=ballMoving?bvz:(ap?.vy||0)*SCALE*.45;
        const aspectScale=Math.min(1,world.camera.aspect);
        desiredLook.set(THREE.MathUtils.clamp(vx*.22,-4*aspectScale,4*aspectScale),0,THREE.MathUtils.clamp(vz*.15,-2.2*aspectScale,2.2*aspectScale));
        desiredLook.multiplyScalar(finishing?0:1-cardPan);
        if(!cameraReady){
          focus.copy(frame.focus);lookAhead.copy(desiredLook);cameraDistance=frame.distance;cameraReady=true;
        }else{
          const lag=focus.distanceTo(frame.focus);
          focus.lerp(frame.focus,1-Math.exp(-(3.6+Math.min(6,lag*.33))*dt));
          lookAhead.lerp(desiredLook,1-Math.exp(-2.8*dt));
          cameraDistance+=(frame.distance-cameraDistance)*(1-Math.exp(-3.5*dt));
        }
        followScratch.focus.copy(focus);followScratch.distance=cameraDistance;
        // Pan toward space infield at the goal line and along the touchlines.
        followScratch.focus.x=THREE.MathUtils.clamp(focus.x,-HALF_X+5,HALF_X-5);
        followScratch.focus.z=THREE.MathUtils.clamp(focus.z,-HALF_Z+5,HALF_Z-5);
        const pose=cameraMode==='sideline'
          ?sidelineCameraPose(followScratch,lookAhead,world.camera.aspect,world.ball.position.y,camPosePos,camPoseTarget)
          :broadcastCameraPose(followScratch,lookAhead,camPosePos,camPoseTarget);
        // Keep a fast ball in shot during a transition or sudden change of play.
        const margin=(pose.position.z-pose.target.z)*world.camera.aspect*.21;
        const dx=world.ball.position.x-pose.target.x;
        const shift=(dx-clamp(dx,-margin,margin))*(1-moment);
        pose.position.x+=shift;pose.target.x+=shift;
        if(sp){
          const spX=(sp.x-W/2)*SCALE,spZ=(sp.y-H/2)*SCALE;
          if(sp.kind==='penalty'){
            const dir=sp.team===0?1:-1;
            restartPos.set(spX-dir*14,5.4,spZ);
            restartTarget.set(dir*HALF_X,1.1,0);
            pose.position.lerp(restartPos,1-cardPan);pose.target.lerp(restartTarget,1-cardPan);
          }else if(sp.kind==='corner'){
            const dir=sp.team===0?1:-1,sideZ=sp.y<H/2?-1:1;
            restartPos.set(spX+dir*14,11.2,spZ+sideZ*13.5);
            restartTarget.set(lerp(spX,dir*(HALF_X-11),.42),1,spZ*.62);
            pose.position.lerp(restartPos,1-cardPan);pose.target.lerp(restartTarget,1-cardPan);
          }
        }
        world.camera.position.copy(pose.position);world.camera.lookAt(pose.target);world.camera.updateMatrixWorld(true);
        updateShadowFrustum(pose.target.x,pose.target.z,THREE.MathUtils.clamp(cameraDistance*.72,30,62));
      }else{
        updateShadowFrustum(0,0,62);
      }
      if(composer&&qualityMonitor.quality==='high'){
        try{composer.render(dt);}catch{teardownComposer();renderer.setRenderTarget(null);renderer.autoClear=true;renderer.render(world.scene,world.camera);}
      }else{
        renderer.render(world.scene,world.camera);
      }
    },
    dispose(){
      observer.disconnect();
      teardownComposer();
      if(envRT){envRT.dispose();envRT=null;world.scene.environment=null;}
      if(world.keyLight?.shadow?.map){world.keyLight.shadow.map.dispose();world.keyLight.shadow.map=null;}
      for(const model of world.players.values())model.userData.mesh?.skeleton?.dispose();
      world.referee.userData.mesh.skeleton.dispose();
      for(const pool of [world.crowd,world.flags.cloth,world.aimCurveDots,world.ballTrail,world.turfSpray])pool.dispose();
      disposeSceneObjects(world.scene);
      renderer.dispose();
    }
  };
}
