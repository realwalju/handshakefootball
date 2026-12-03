import * as THREE from 'three';
import {W,H} from '../public/engine.js';

const SCALE=.1,HALF_X=W*SCALE/2,HALF_Z=H*SCALE/2;
const KIT=[0xff836b,0x8acbea],SKIN=[0xdca578,0xa16a48,0x754b36,0xe7ba93,0xbc8159];
const solid=color=>new THREE.MeshStandardMaterial({color,roughness:.9,flatShading:true});
const white=solid(0xf0f1dd),dark=solid(0x203039);
const shapes={
  body:new THREE.CapsuleGeometry(.43,.72,3,8),head:new THREE.SphereGeometry(.32,8,6),
  boot:new THREE.BoxGeometry(.26,.14,.44),hand:new THREE.SphereGeometry(.13,7,5),
  upper:new THREE.CylinderGeometry(.135,.12,.4,6),lower:new THREE.CylinderGeometry(.12,.1,.37,6),
  shorts:new THREE.BoxGeometry(.75,.4,.54),hair:new THREE.SphereGeometry(.335,8,4,0,Math.PI*2,0,Math.PI/2)
};
const _axis=new THREE.Vector3();
function mesh(geometry,material,parent,x=0,y=0,z=0){
  const object=new THREE.Mesh(geometry,material);object.position.set(x,y,z);parent.add(object);return object;
}
function mergeGeometries(parts){
  let vCount=0,iCount=0;
  for(const g of parts){vCount+=g.attributes.position.count;iCount+=g.index?g.index.count:g.attributes.position.count;}
  const pos=new Float32Array(vCount*3),norm=new Float32Array(vCount*3),uv=new Float32Array(vCount*2),idx=new Uint32Array(iCount);
  let vOff=0,iOff=0;
  for(const g of parts){
    const p=g.attributes.position,n=g.attributes.normal,u=g.attributes.uv;
    pos.set(p.array,vOff*3);if(n)norm.set(n.array,vOff*3);if(u)uv.set(u.array,vOff*2);
    if(g.index){for(let i=0;i<g.index.count;i++)idx[iOff++]=g.index.array[i]+vOff;}
    else{for(let i=0;i<p.count;i++)idx[iOff++]=vOff+i;}
    vOff+=p.count;g.dispose();
  }
  const out=new THREE.BufferGeometry();
  out.setAttribute('position',new THREE.BufferAttribute(pos,3));
  out.setAttribute('normal',new THREE.BufferAttribute(norm,3));
  out.setAttribute('uv',new THREE.BufferAttribute(uv,2));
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

// This little articulated model can later be replaced with a rigged GLTF asset.
export function createPlayerModel(player){
  const root=new THREE.Group();root.name=`player-${player.id}`;
  root.scale.setScalar(.68);
  const rig=new THREE.Group();root.add(rig);
  const body=new THREE.Group();rig.add(body);
  const skin=solid(SKIN[player.id%SKIN.length]),shirt=solid(player.n===1?0xe4c76f:KIT[player.team]);
  const torso=mesh(shapes.body,shirt,body,0,1.55);torso.castShadow=true;
  mesh(shapes.shorts,dark,body,0,.88);
  const head=mesh(shapes.head,skin,body,0,2.48);head.castShadow=true;
  mesh(shapes.hair,solid(player.id%3===0?0x9d704c:0x302722),body,0,2.5);
  mesh(new THREE.BoxGeometry(.55,.1,.04),white,body,0,1.64,.42);
  const limbs=[];
  for(const side of [-1,1]){
    const arm=new THREE.Group();arm.position.set(side*.54,1.93,0);body.add(arm);
    mesh(shapes.upper,shirt,arm,0,-.2);arm.rotation.z=side*.12;
    const elbow=new THREE.Group();elbow.position.y=-.4;arm.add(elbow);mesh(shapes.lower,skin,elbow,0,-.18);mesh(shapes.hand,skin,elbow,0,-.42);
    const leg=new THREE.Group();leg.position.set(side*.22,.8,0);rig.add(leg);
    mesh(shapes.upper,dark,leg,0,-.2);const knee=new THREE.Group();knee.position.y=-.4;leg.add(knee);
    mesh(shapes.lower,white,knee,0,-.18);const foot=mesh(shapes.boot,dark,knee,0,-.36,.13);
    limbs.push({arm,leg,side,knee,elbow,foot});
  }
  const shadow=mesh(new THREE.CircleGeometry(.88,16),new THREE.MeshBasicMaterial({color:0x071d22,transparent:true,opacity:.2,depthWrite:false}),root,0,.045);
  shadow.rotation.x=-Math.PI/2;
  root.userData={rig,body,head,shadow,limbs,initialized:false,jerseyNumber:player.n,gaitPhase:player.id*2.39996,moveBlend:0,lastSpeed:0,lastMotion:null,motionDuration:0};
  return root;
}

const MOTION_DURATIONS={kick:.32,lob:.38,tackle:.4,block:.34,header:.42,dive:.5,touch:.38};
export function updatePlayerModel(model,player,now,dt=1/60,interpolate=false,prediction=0){
  const x=(THREE.MathUtils.clamp(player.x+player.vx*prediction,9,W-9)-W/2)*SCALE,z=(THREE.MathUtils.clamp(player.y+player.vy*prediction,9,H-9)-H/2)*SCALE;
  const blend=interpolate?1-Math.exp(-22*dt):1;
  const fresh=!model.userData.initialized||Math.hypot(model.position.x-x,model.position.z-z)>12;
  if(fresh){model.position.set(x,0,z);model.userData.initialized=true;model.rotation.y=Math.atan2(player.fx,player.fy);}
  else{model.position.x+=(x-model.position.x)*blend;model.position.z+=(z-model.position.z)*blend;}
  const direction=Math.atan2(player.fx,player.fy),delta=direction-model.rotation.y;
  const turn=Math.atan2(Math.sin(delta),Math.cos(delta));model.rotation.y+=turn*(1-Math.exp(-14*dt));
  const speed=Math.hypot(player.vx,player.vy),targetStride=Math.min(speed/72,1.18);
  model.userData.moveBlend+=(targetStride-model.userData.moveBlend)*(1-Math.exp(-10*dt));
  model.userData.gaitPhase+=speed/(30+player.id%5)*Math.PI*2*dt;
  const phase=model.userData.gaitPhase,stride=model.userData.moveBlend,{rig,body,shadow,limbs}=model.userData;
  const acceleration=(speed-model.userData.lastSpeed)/Math.max(dt,1/240);model.userData.lastSpeed=speed;
  const breathing=Math.sin(now*.0018+player.id)*.008*(1-Math.min(1,stride));
  rig.position.set(0,0,0);rig.quaternion.identity();shadow.position.set(0,.045,0);shadow.scale.set(1,1,1);
  body.position.y=Math.abs(Math.cos(phase))*.045*stride+breathing;body.position.x=Math.sin(phase)*.018*stride;
  body.rotation.x=.065*stride+THREE.MathUtils.clamp(acceleration/950,-.065,.09);body.rotation.y=THREE.MathUtils.clamp(turn,-.5,.5)*.3*stride;body.rotation.z=-Math.sin(phase)*.018*stride;
  const mt=player.motionTime||0,motionType=player.motion;
  if(mt>0){
    const base=MOTION_DURATIONS[motionType]||.38;
    if(motionType!==model.userData.lastMotion||mt>model.userData.motionDuration)model.userData.motionDuration=Math.max(base,mt);
    model.userData.lastMotion=motionType;
  }else{model.userData.lastMotion=null;model.userData.motionDuration=0;}
  const motion=mt>0?Math.sin(Math.min(1,mt/model.userData.motionDuration)*Math.PI):0;
  let diveX=0,diveZ=0;
  if(motion>0&&motionType==='header'){
    rig.position.y+=(.4/.68)*motion;shadow.scale.setScalar(1-.25*motion);body.rotation.x+=.45*motion;
  }else if(motion>0&&motionType==='lob'){
    body.rotation.x-=.16*motion;
  }else if(motion>0&&motionType==='dive'){
    const diveDir=player.diveDir<0?-1:1,cos=Math.cos(model.rotation.y),sin=Math.sin(model.rotation.y);
    diveX=-diveDir*sin;diveZ=diveDir*cos;
    rig.quaternion.setFromAxisAngle(_axis.set(diveZ,0,-diveX),1.32*motion);
    rig.position.y=.34*motion;shadow.position.set(diveX*.75*motion,.045,diveZ*.75*motion);shadow.scale.setScalar(1+.2*motion);
  }else if(player.celebrate){
    body.position.y+=Math.abs(Math.sin(now*.009+player.id))*.16;
  }
  for(const {arm,leg,side,knee,elbow,foot} of limbs){
    const swing=Math.sin(phase+(side>0?0:Math.PI));
    leg.rotation.x=swing*.58*stride;leg.position.y=.8+Math.max(0,-swing)*.035*stride;
    arm.rotation.x=-swing*.46*stride;arm.rotation.z=side*(.12+.025*stride);
    knee.rotation.x=(Math.max(0,-swing)*.72+Math.max(0,Math.cos(phase+(side>0?0:Math.PI)))*.18)*stride;
    elbow.rotation.x=-.22-.3*Math.max(0,swing)*stride;foot.rotation.x=-leg.rotation.x*.2-knee.rotation.x*.24;
    if(motion>0){
      if(motionType==='block'){
        arm.rotation.z+=side*.7*motion;arm.rotation.x-=.35*motion;knee.rotation.x+=.22*motion;
      }else if(motionType==='header'){
        arm.rotation.z+=side*.85*motion;arm.rotation.x-=.22*motion;elbow.rotation.x=-.45*motion;
        leg.rotation.x-=.24*motion;knee.rotation.x+=.58*motion;
      }else if(motionType==='dive'){
        arm.rotation.z=side*.14*(1-motion);arm.rotation.x-=2.85*motion;elbow.rotation.x*=1-motion;
        leg.rotation.x=(side>0?.18:-.12)*motion;knee.rotation.x=(side>0?.22:.08)*motion;
      }else if(motionType==='lob'){
        arm.rotation.z+=side*.32*motion;arm.rotation.x+=(side<0?-.42:.25)*motion;
        if(side===1){leg.rotation.x-=motion*1.48;knee.rotation.x+=motion*.12;foot.rotation.x-=motion*.28;}
      }else if(side===1){
        leg.rotation.x-=motion*(motionType==='kick'?1.02:motionType==='touch'?.42:.52);
        knee.rotation.x+=motion*.28;foot.rotation.x-=motion*.18;
      }
    }else if(player.celebrate){
      arm.rotation.z+=side*.45;arm.rotation.x-=2.35+Math.sin(now*.01+player.id+side)*.25;elbow.rotation.x=-.3;
    }
  }
}

import {EffectComposer} from 'three/examples/jsm/postprocessing/EffectComposer.js';
import {RenderPass} from 'three/examples/jsm/postprocessing/RenderPass.js';
import {UnrealBloomPass} from 'three/examples/jsm/postprocessing/UnrealBloomPass.js';
import {OutputPass} from 'three/examples/jsm/postprocessing/OutputPass.js';
import {FXAAPass} from 'three/examples/jsm/postprocessing/FXAAPass.js';

const BROADCAST_FOV=32,WIDE_FOV=43,BALL_RADIUS=.3;
const _ballAxis=new THREE.Vector3(),_ballQuat=new THREE.Quaternion(),_ballVel=new THREE.Vector3();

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
  const bx=(ball.x+(ball.vx||0)*prediction-W/2)*SCALE,bz=(ball.y+(ball.vy||0)*prediction-H/2)*SCALE;
  const bzHeight=Math.max(0,(ball.z||0)+(ball.vz||0)*prediction),by=.31+bzHeight*SCALE;
  const blend=interpolate?1-Math.exp(-25*dt):1,fresh=!world.userData?.ballInitialized||Math.hypot(world.ball.position.x-bx,world.ball.position.z-bz)>12;
  const spin=world.userData?.ballSpin||_ballVel.set(0,0,0);
  if(fresh){
    world.ball.position.set(bx,by,bz);
    if(world.userData)world.userData.ballInitialized=true;
    spin.set(0,0,0);
  }else{
    world.ball.position.x+=(bx-world.ball.position.x)*blend;
    world.ball.position.y+=(by-world.ball.position.y)*blend;
    world.ball.position.z+=(bz-world.ball.position.z)*blend;
  }
  const vx=(ball.vx||0)*SCALE,vz=(ball.vy||0)*SCALE,speed=Math.hypot(vx,vz);
  if(bzHeight<=.12){
    if(speed>1e-4){spin.set(vz/BALL_RADIUS,0,-vx/BALL_RADIUS);}
    else{spin.multiplyScalar(Math.exp(-12*dt));}
  }else{
    if(spin.lengthSq()<1e-3&&speed>.2){
      const side=(vx*bz-vz*bx)*.015;
      spin.set(vz/BALL_RADIUS*.75,THREE.MathUtils.clamp(side,-6,6),-vx/BALL_RADIUS*.75);
    }else{
      spin.multiplyScalar(Math.exp(-.25*dt));
    }
  }
  const spinRate=spin.length();
  if(spinRate>1e-4&&dt>0){
    _ballAxis.copy(spin).divideScalar(spinRate);
    _ballQuat.setFromAxisAngle(_ballAxis,spinRate*dt);
    world.ball.quaternion.premultiply(_ballQuat);
  }
  const h=Math.max(0,world.ball.position.y-.31);
  world.ballShadow.position.set(world.ball.position.x,.06,world.ball.position.z);
  world.ballShadow.scale.setScalar(Math.max(.3,1/(1+h*.26)));
  world.ballShadow.material.opacity=Math.max(.05,.4*Math.exp(-h*.32));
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
    polygonOffset:true,polygonOffsetFactor:-2,polygonOffsetUnits:-2,side:THREE.DoubleSide
  });
  const markings=new THREE.Mesh(geometry,mat);
  markings.receiveShadow=true;markings.renderOrder=1;markings.name='pitch-markings';
  return markings;
}

function beam(parent,from,to,radius=.1,material=white,shadow=false,radialSegments=14){
  const a=new THREE.Vector3(...from),b=new THREE.Vector3(...to),direction=b.clone().sub(a);
  const object=mesh(new THREE.CylinderGeometry(radius,radius,direction.length(),radialSegments),material,parent);
  object.position.copy(a.add(b).multiplyScalar(.5));object.quaternion.setFromUnitVectors(new THREE.Vector3(0,1,0),direction.normalize());
  object.castShadow=shadow;return object;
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

export function updateGoalNets(world,game,now,dt=1/60){
  if(!world.goals)return;
  const isGoal=game?.phase==='goal';
  const targetIdx=game?.ball?((game.ball.x<W/2)?0:1):-1;
  for(let gIdx=0;gIdx<world.goals.length;gIdx++){
    const net=world.goals[gIdx]?.userData?.net;
    if(!net)continue;
    const ud=net.userData,posAttr=net.geometry.attributes.position,arr=posAttr.array;
    if(isGoal&&gIdx===targetIdx){
      if(!ud.goalActive){
        ud.goalActive=true;ud.rippleEnergy=1;
        ud.impactY=THREE.MathUtils.clamp((game.ball.z||0)*SCALE+.31,.25,2.2);
        ud.impactZ=THREE.MathUtils.clamp((game.ball.y-H/2)*SCALE,-3.4,3.4);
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
  const w=hasDom?2048:64,h=hasDom?1024:32,bands=20,crossBands=14;
  const rw=hasDom?1024:64,rh=hasDom?512:32;
  const nw=hasDom?512:32,nh=hasDom?512:32;

  const cw=128,ch=64,macro=new Float32Array(cw*ch);
  for(let y=0;y<ch;y++)for(let x=0;x<cw;x++)macro[y*cw+x]=fbm2(x*.085+11,y*.085+23);
  const sampleMacro=(u,v)=>{
    const gx=u*(cw-1),gy=v*(ch-1),x0=Math.floor(gx),y0=Math.floor(gy),x1=Math.min(cw-1,x0+1),y1=Math.min(ch-1,y0+1);
    const fx=gx-x0,fy=gy-y0,a=macro[y0*cw+x0],b=macro[y0*cw+x1],c=macro[y1*cw+x0],d=macro[y1*cw+x1];
    return a+(b-a)*fx+(c-a)*fy+(a-b-c+d)*fx*fy;
  };
  const wearAt=(u,v)=>{
    const dxL=(u-.036)/.065,dyL=(v-.5)/.135,wL=Math.exp(-(dxL*dxL+dyL*dyL)*1.7);
    const dxR=(u-.964)/.065,dyR=(v-.5)/.135,wR=Math.exp(-(dxR*dxR+dyR*dyR)*1.7);
    const dxP1=(u-11/105)/.018,dyP1=(v-.5)/.026,p1=Math.exp(-(dxP1*dxP1+dyP1*dyP1)*2.4);
    const dxP2=(u-(1-11/105))/.018,dyP2=(v-.5)/.026,p2=Math.exp(-(dxP2*dxP2+dyP2*dyP2)*2.4);
    const dxC=(u-.5)/.035,dyC=(v-.5)/.052,cSpot=Math.exp(-(dxC*dxC+dyC*dyC)*2.1);
    const ringD=Math.abs(Math.hypot((u-.5)*105,(v-.5)*68)-9.1),cRing=Math.exp(-ringD*ringD*2.5)*.35;
    return Math.min(.42,wL*.36+wR*.36+p1*.26+p2*.26+cSpot*.24+cRing*.22);
  };

  const albedo=new Uint8Array(w*h*4);
  for(let y=0;y<h;y++){
    const v=(y+.5)/h,crossPos=v*crossBands,crossIdx=Math.floor(crossPos)%2,crossF=crossPos-Math.floor(crossPos);
    const crossEdge=smoothstep(0,.08,crossF)*(1-smoothstep(.92,1,crossF));
    const crossBias=(crossIdx?1:-1)*crossEdge*2.4;
    for(let x=0;x<w;x++){
      const u=(x+.5)/w,bandPos=u*bands,bandIdx=Math.floor(bandPos)%2,bandF=bandPos-Math.floor(bandPos);
      const blendEdge=smoothstep(.96,1,bandF)-smoothstep(0,.04,bandF);
      const stripeMix=(bandIdx?1:0)+(bandIdx?-1:1)*Math.max(0,blendEdge)*.5;
      const org=(sampleMacro(u,v)-.5)*14,blade=(hash2(x,y)-.5)*13,blade2=(hash2(x>>1,y>>1)-.5)*5;
      const wear=wearAt(u,v);
      let r=36+stripeMix*13+org*.6+crossBias+blade+blade2;
      let g=86+stripeMix*18+org+crossBias*1.3+blade*1.15+blade2;
      let b=44+stripeMix*10+org*.5+crossBias*.7+blade*.75;
      if(wear>.005){
        r=r*(1-wear)+82*wear;g=g*(1-wear)+90*wear;b=b*(1-wear)+49*wear;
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
      const wear=wearAt(u,v),noise=(hash2(x+311,y+197)-.5)*18;
      const rv=Math.max(145,Math.min(248,stripeR*(1-wear)+244*wear+crossBias+noise));
      const i=(y*rw+x)*4;
      rough[i]=rough[i+1]=rough[i+2]=rv;rough[i+3]=255;
    }
  }

  const norm=new Uint8Array(nw*nh*4),mask=nw-1;
  for(let y=0;y<nh;y++)for(let x=0;x<nw;x++){
    const u=(x+.5)/nw,tilt=u<.5?smoothstep(0,.03,u)*(1-smoothstep(.47,.5,u)):-smoothstep(.5,.53,u)*(1-smoothstep(.97,1,u));
    const h0=hash2(x&mask,y&mask),hx=hash2((x+1)&mask,y&mask),hy=hash2(x&mask,(y+1)&mask);
    const nx=(h0-hx)*.38+tilt*.085,ny=(h0-hy)*.38,nz=1;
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
    normalMap:wrapTex(norm,nw,nh,false,10,14)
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
      normalScale:new THREE.Vector2(.85,.85),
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

function stadiumAndCrowd(scene){
  const darkParts=[],midParts=[],trimParts=[],seats=[];
  const box=(arr,cx,cy,cz,sx,sy,sz,ry=0,rx=0)=>{
    const g=new THREE.BoxGeometry(sx,sy,sz);if(rx)g.rotateX(rx);if(ry)g.rotateY(ry);g.translate(cx,cy,cz);arr.push(g);
  };
  const pushSeats=(x,y,z,ry,span,count,isX,teamBias)=>{
    for(let i=0;i<count;i++){
      const u=-span/2+(i+.5)*span/count,hash=hash2(Math.round(x*10+i*7),Math.round(z*10+y*13));
      if(hash<.14)continue;
      const j=(hash-.5)*.45;
      seats.push({x:isX?x:x+u+j,y:y+.02,z:isX?z+u+j:z,ry,hash,teamBias});
    }
  };
  box(darkParts,0,-.38,-48.5,116,.55,18);box(darkParts,0,-.38,44,116,.55,9);
  for(const side of [-1,1])box(darkParts,side*67,-.38,-1,16,.55,82);
  for(let r=0;r<7;r++){const y=.7+r*.65,z=-40.6-r*1.15;box(r%2?midParts:darkParts,0,y/2-.1,z,112,y+.2,1.18);pushSeats(0,y,z,0,108,48,false,.5);}
  box(midParts,0,5.5,-48.3,112,1.7,.6);box(trimParts,0,5.8,-47.95,112,.32,.15);
  for(let r=0;r<6;r++){const y=6.9+r*.8,z=-49.1-r*1.15;box(r%2?midParts:darkParts,0,y/2+1.2,z,112,y-2.4,1.18);pushSeats(0,y,z,0,108,48,false,.5);}
  box(darkParts,0,6.7,-56.3,114,13.6,.8);
  box(midParts,0,14.1,-51.8,114,.42,10.2,0,-.13);
  for(let b=-50;b<=50;b+=20)box(darkParts,b,13.6,-51.8,.5,.55,9.6,0,-.13);
  for(const side of [-1,1]){
    for(let r=0;r<6;r++){const y=.7+r*.65,x=side*(60.2+r*1.15);box(r%2?midParts:darkParts,x,y/2-.1,0,1.18,y+.2,76);pushSeats(x,y,0,side<0?Math.PI/2:-Math.PI/2,72,32,true,side<0?.75:.25);}
    box(midParts,side*66.8,4.75,0,.6,1.5,76);box(trimParts,side*66.45,5.05,0,.15,.28,76);
    for(let r=0;r<5;r++){const y=6+r*.8,x=side*(67.6+r*1.15);box(r%2?midParts:darkParts,x,y/2+1,0,1.18,y-2,76);pushSeats(x,y,0,side<0?Math.PI/2:-Math.PI/2,72,32,true,side<0?.75:.25);}
    box(darkParts,side*73.7,5.7,0,.8,11.6,78);
    const roof=new THREE.BoxGeometry(9.2,.4,78);roof.rotateZ(side*.13);roof.translate(side*69.9,12.1,0);midParts.push(roof);
  }
  for(let r=0;r<4;r++){const y=.65+r*.52,z=40.6+r*1.15;box(r%2?midParts:darkParts,0,y/2-.1,z,112,y+.2,1.18);pushSeats(0,y,z,Math.PI,108,44,false,.5);}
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
    new THREE.CylinderGeometry(.21,.26,.58,8).translate(0,.29,0),
    new THREE.SphereGeometry(.14,8,6).translate(0,.73,0)
  ]);
  const crowd=new THREE.InstancedMesh(specGeo,new THREE.MeshStandardMaterial({roughness:.84,metalness:.02}),seats.length);
  const m=new THREE.Matrix4(),c=new THREE.Color(),palette=[0x263843,0xcfd6db,0x435d68,0xb8965d,0x304550],baseY=new Float32Array(seats.length);
  seats.forEach((s,i)=>{
    m.makeRotationY(s.ry);m.setPosition(s.x,s.y,s.z);crowd.setMatrixAt(i,m);baseY[i]=s.y;
    const pick=s.hash<.32?KIT[s.hash<s.teamBias*.32?0:1]:palette[Math.floor(s.hash*29)%palette.length];
    c.setHex(pick).offsetHSL(0,0,(s.hash-.5)*.08);crowd.setColorAt(i,c);
  });
  crowd.instanceMatrix.needsUpdate=true;if(crowd.instanceColor)crowd.instanceColor.needsUpdate=true;
  crowd.computeBoundingSphere();crowd.frustumCulled=false;crowd.name='stadium-crowd';scene.add(crowd);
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

export function updateCrowd(world,dt=1/60,celebrating=false){
  if(!world.crowd||!world.userData?.crowdBaseY)return;
  world.userData.crowdPhase=(world.userData.crowdPhase||0)+dt*(celebrating?11:2.2);
  const arr=world.crowd.instanceMatrix.array,baseY=world.userData.crowdBaseY,amp=celebrating?.24:.045,phase=world.userData.crowdPhase;
  for(let i=0;i<baseY.length;i++)arr[i*16+13]=baseY[i]+(Math.sin(phase+i*1.732)*.5+.5)*amp;
  world.crowd.instanceMatrix.needsUpdate=true;
}
function selection(color){
  const group=new THREE.Group(),ring=mesh(new THREE.RingGeometry(1.05,1.27,40),new THREE.MeshBasicMaterial({color,side:THREE.DoubleSide,toneMapped:false}),group,0,.09);
  ring.rotation.x=-Math.PI/2;ring.renderOrder=2;
  const pointer=mesh(new THREE.ConeGeometry(.26,.55,3),new THREE.MeshBasicMaterial({color,toneMapped:false}),group,0,3.65);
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

export function broadcastCameraPose(frame,lookAhead=null,outPos=null,outTarget=null){
  const d=frame.distance*1.28;
  const tx=frame.focus.x+(lookAhead?.x||0),tz=frame.focus.z+(lookAhead?.z||0);
  const pos=outPos||new THREE.Vector3(),target=outTarget||new THREE.Vector3();
  target.set(tx,0,tz);
  pos.set(tx,d*.58,tz+d*1.04);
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
    if(state.avgFrameMs>22){state.slowMs+=dt;if(state.slowMs>=2000)state.quality='low';}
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
  const userData={crowdBaseY:null,crowdPhase:0,ballInitialized:false,ballSpin:new THREE.Vector3(),pitchTextures:[]};
  const scene=new THREE.Scene();scene.background=new THREE.Color(0x071019);scene.fog=new THREE.Fog(0x0f1f2d,175,440);
  scene.add(skyDome());
  scene.add(new THREE.HemisphereLight(0xa8c6e8,0x172d1f,.75));
  const keyLight=new THREE.DirectionalLight(0xeef5ff,2.85);
  keyLight.position.set(-28,62,34);keyLight.castShadow=true;
  keyLight.shadow.mapSize.set(2048,2048);
  Object.assign(keyLight.shadow.camera,{left:-36,right:36,top:28,bottom:-28,near:12,far:145});
  keyLight.shadow.normalBias=.035;keyLight.shadow.bias=-.00025;keyLight.shadow.radius=2;
  scene.add(keyLight,keyLight.target);
  const fillLight=new THREE.DirectionalLight(0x9bc0e8,.88);fillLight.position.set(42,48,-36);scene.add(fillLight);
  const rimLight=new THREE.DirectionalLight(0xddeaff,.48);rimLight.position.set(22,34,-44);scene.add(rimLight);
  const apron=mesh(new THREE.BoxGeometry(122,.8,84),smoothMat(0x1f4329,.92,.02),scene,0,-.43);apron.receiveShadow=true;
  const netAlphaTex=createNetAlphaTexture();
  const leftGoal=goal(-1,netAlphaTex),rightGoal=goal(1,netAlphaTex);
  scene.add(turfPitch(userData),pitchMarkings(),leftGoal,rightGoal);
  perimeterBoards(scene);const {crowd,baseY}=stadiumAndCrowd(scene);userData.crowdBaseY=baseY;floodlights(scene);
  const flags=[];
  for(const side of [-1,1])for(const end of [-1,1]){
    const flag=new THREE.Group();flag.position.set(side*(HALF_X+.4),0,end*(HALF_Z+.4));
    beam(flag,[0,0,0],[0,1.55,0],.034,white,false,10);
    const cloth=mesh(new THREE.PlaneGeometry(.68,.4),new THREE.MeshStandardMaterial({color:0xd5f581,roughness:.75,side:THREE.DoubleSide}),flag,.34,1.32);
    flags.push(cloth);scene.add(flag);
  }
  const players=new Map();for(let id=0;id<22;id++){const model=createPlayerModel({id,team:Math.floor(id/11),n:id%11+1});players.set(id,model);scene.add(model);}
  const ballTex=createBallTextures();
  const ballGeometry=new THREE.SphereGeometry(BALL_RADIUS,32,24);
  const ballMat=new THREE.MeshPhysicalMaterial({map:ballTex.map,bumpMap:ballTex.bumpMap,bumpScale:.012,roughness:.3,metalness:.04,clearcoat:.6,clearcoatRoughness:.2});
  const ball=mesh(ballGeometry,ballMat,scene,0,.31);ball.castShadow=true;ball.name='match-ball';
  const shadowPlane=new THREE.PlaneGeometry(1.05,1.05),shadowTex=softRadialTexture(7,24,28,1.9,32);
  const ballShadow=mesh(shadowPlane,new THREE.MeshBasicMaterial({map:shadowTex,transparent:true,opacity:.4,depthWrite:false}),scene,0,.06);ballShadow.rotation.x=-Math.PI/2;ballShadow.renderOrder=2;
  const selected=selection(0xd5f581),opponent=selection(0xd6e2e5);opponent.userData.pointer.visible=false;scene.add(selected,opponent);
  const receiver=selection(0xffd986);receiver.userData.pointer.visible=false;scene.add(receiver);
  const energy=new THREE.Group();mesh(new THREE.BoxGeometry(2.2,.12,.1),dark,energy);
  const energyFill=mesh(new THREE.BoxGeometry(2.1,.09,.12),new THREE.MeshBasicMaterial({color:0xd5f581,toneMapped:false}),energy);scene.add(energy);
  const charge=new THREE.Group();mesh(new THREE.BoxGeometry(3,.18,.12),dark,charge);
  const chargeFill=mesh(new THREE.BoxGeometry(2.9,.13,.14),new THREE.MeshBasicMaterial({color:0xffbb70,toneMapped:false}),charge);scene.add(charge);
  const aim=new THREE.ArrowHelper(new THREE.Vector3(1,0,0),new THREE.Vector3(),5,0xd5f581,1,.55);scene.add(aim);
  const camera=new THREE.PerspectiveCamera(WIDE_FOV,1.5,.1,1000);fitWideCamera(camera,1.5);
  return {scene,camera,players,ball,ballShadow,selected,opponent,receiver,energy,energyFill,charge,chargeFill,aim,crowd,flags,keyLight,goals:[leftGoal,rightGoal],userData};
}

function addJerseyNumbers(players){
  const materials=new Map();
  for(const model of players.values()){
    const number=model.userData.jerseyNumber;
    if(!materials.has(number)){
      const canvas=document.createElement('canvas');canvas.width=canvas.height=128;
      const context=canvas.getContext('2d');context.fillStyle='#182c32';context.font='bold 88px Arial';context.textAlign='center';context.textBaseline='middle';context.fillText(number,64,67);
      const texture=new THREE.CanvasTexture(canvas);texture.colorSpace=THREE.SRGBColorSpace;
      materials.set(number,new THREE.MeshBasicMaterial({map:texture,transparent:true,depthWrite:false,polygonOffset:true,polygonOffsetFactor:-1}));
    }
    for(const side of [-1,1]){const label=mesh(new THREE.PlaneGeometry(.51,.51),materials.get(number),model.userData.body,0,1.5,side*.445);if(side<0)label.rotation.y=Math.PI;}
  }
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
  renderer.toneMapping=THREE.AgXToneMapping;renderer.toneMappingExposure=1.25;
  renderer.shadowMap.enabled=true;renderer.shadowMap.type=THREE.PCFShadowMap;
  const world=createWorld();addJerseyNumbers(world.players);
  const maxAniso=Math.min(8,renderer.capabilities?.getMaxAnisotropy?.()||1);
  for(const t of world.userData.pitchTextures||[])if(t){t.anisotropy=maxAniso;t.needsUpdate=true;}
  let envRT=null;
  try{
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

  let cameraMode='follow',lastTime=0,prevPerf=0,lastGame=null,snapshotAt=0,cameraReady=false,cameraDistance=38,lastScore=[0,0],goalScorer=-1,lastShadowSpan=-1;
  const focus=new THREE.Vector3(),lookAhead=new THREE.Vector3(),desiredLook=new THREE.Vector3(),direction=new THREE.Vector3();
  const followScratch={focus:new THREE.Vector3(),distance:38},camPosePos=new THREE.Vector3(),camPoseTarget=new THREE.Vector3();
  const updateShadowFrustum=(fx,fz,span)=>{
    const sun=world.keyLight;if(!sun)return;
    const sc=sun.shadow.camera;
    if(cameraMode==='wide'){
      sun.target.position.set(0,0,0);sun.position.set(-28,62,34);sun.target.updateMatrixWorld();
      if(lastShadowSpan!==-999){
        Object.assign(sc,{left:-62,right:62,top:44,bottom:-44});sc.updateProjectionMatrix();lastShadowSpan=-999;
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
    composer?.setPixelRatio?.(renderer.getPixelRatio());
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
    render(game,{team=0,mode='lobby',input={},chargeStart=0,now=0}={}){
      const rawMs=prevPerf>0?now-prevPerf:0;prevPerf=now;
      if(rawMs>0&&rawMs<250&&qualityMonitor.quality==='high'){
        if(updateQualityMonitor(qualityMonitor,rawMs)==='low'){applyQuality('low');resize();}
      }
      const dt=Math.min(.1,Math.max(1/240,(now-lastTime)/1000));lastTime=now;
      if(game!==lastGame){lastGame=game;snapshotAt=now;}
      if(game.score){
        if(game.score[0]>lastScore[0])goalScorer=0;
        else if(game.score[1]>lastScore[1])goalScorer=1;
        lastScore=[game.score[0],game.score[1]];
      }
      if(game.phase==='goal'&&Array.isArray(game.events)){
        const gEv=[...game.events].reverse().find(e=>e?.type==='goal');
        if(gEv&&typeof gEv.team==='number')goalScorer=gEv.team;
      }
      if(game.phase==='goal'&&goalScorer<0){
        goalScorer=typeof game.kickTeam==='number'?1-game.kickTeam:/SKY/i.test(game.message||'')?1:/CORAL/i.test(game.message||'')?0:-1;
      }else if(game.phase!=='goal')goalScorer=-1;
      const celebrators=new Set();
      if(game.phase==='goal'&&goalScorer>=0){
        const near=game.players.filter(p=>p.team===goalScorer&&p.n!==1).sort((a,b)=>Math.hypot(a.x-game.ball.x,a.y-game.ball.y)-Math.hypot(b.x-game.ball.x,b.y-game.ball.y));
        for(const p of near.slice(0,4))celebrators.add(p.id);
      }
      const prediction=mode==='online'&&game.phase==='playing'?Math.min(.1,(now-snapshotAt)/1000):0;
      for(const player of game.players){
        const model=world.players.get(player.id),pose=game.phase==='playing'?player:{...player,vx:0,vy:0,celebrate:celebrators.has(player.id)};
        if(model)updatePlayerModel(model,pose,now,dt,mode==='online',prediction);
      }
      const active=world.players.get(game.selected[team]),rival=world.players.get(game.selected[1-team]);
      world.selected.visible=mode!=='lobby';world.opponent.visible=mode==='online';
      world.selected.position.copy(active.position);world.opponent.position.copy(rival.position);
      world.selected.userData.pointer.rotation.y=now*.001;
      world.energy.visible=mode!=='lobby';world.energy.position.copy(active.position);world.energy.position.y=2.25;
      const stamina=game.players[game.selected[team]].stamina;world.energyFill.scale.x=Math.max(.01,stamina);world.energyFill.position.x=-(1-stamina)*1.05;
      world.charge.visible=!!chargeStart&&mode!=='lobby';world.charge.position.copy(active.position);world.charge.position.y=4.15;
      const power=Math.min(1,Math.max(0,(now-chargeStart)/900));world.chargeFill.scale.x=Math.max(.01,power);world.chargeFill.position.x=-(1-power)*1.45;
      updateBall(world,game.ball,dt,mode==='online',prediction);
      updateCrowd(world,dt,game.phase==='goal');
      updateGoalNets(world,game,now,dt);
      if(world.flags)world.flags.forEach((f,i)=>{f.rotation.y=Math.sin(now*.004+i*1.7)*.18;});
      world.receiver.visible=mode!=='lobby'&&!!game.pass;
      if(game.pass){world.receiver.position.set((game.pass.x-W/2)*SCALE,.02,(game.pass.y-H/2)*SCALE);world.receiver.scale.setScalar(.7);}
      world.aim.visible=mode!=='lobby'&&game.ball.owner===game.selected[team];
      if(world.aim.visible){const p=game.players[game.selected[team]],moving=Math.hypot(input.x||0,input.y||0)>.1;direction.set(moving?input.x:p.fx,0,moving?input.y:p.fy).normalize();world.aim.setDirection(direction);world.aim.position.copy(active.position).addScaledVector(direction,1.5);world.aim.position.y=.12;}
      if(cameraMode==='follow'){
        if(world.camera.fov!==BROADCAST_FOV){world.camera.fov=BROADCAST_FOV;world.camera.updateProjectionMatrix();}
        const frame=followFrame(world.ball.position,active.position,world.camera.aspect,followScratch);
        const ap=game.players[game.selected[team]];
        const bvx=(game.ball.vx||0)*SCALE,bvz=(game.ball.vy||0)*SCALE;
        const ballMoving=Math.hypot(bvx,bvz)>.2;
        const vx=ballMoving?bvx:(ap?.vx||0)*SCALE*.45;
        const vz=ballMoving?bvz:(ap?.vy||0)*SCALE*.45;
        const aspectScale=Math.min(1,world.camera.aspect);
        desiredLook.set(THREE.MathUtils.clamp(vx*.22,-4*aspectScale,4*aspectScale),0,THREE.MathUtils.clamp(vz*.15,-2.2*aspectScale,2.2*aspectScale));
        if(!cameraReady){
          focus.copy(frame.focus);lookAhead.copy(desiredLook);cameraDistance=frame.distance;cameraReady=true;
        }else{
          focus.lerp(frame.focus,1-Math.exp(-3.2*dt));
          lookAhead.lerp(desiredLook,1-Math.exp(-2.8*dt));
          cameraDistance+=(frame.distance-cameraDistance)*(1-Math.exp(-3.5*dt));
        }
        followScratch.focus.copy(focus);followScratch.distance=cameraDistance;
        const pose=broadcastCameraPose(followScratch,lookAhead,camPosePos,camPoseTarget);
        world.camera.position.copy(pose.position);world.camera.lookAt(pose.target);world.camera.updateMatrixWorld(true);
        updateShadowFrustum(pose.target.x,pose.target.z,THREE.MathUtils.clamp(cameraDistance*.72,30,62));
      }else{
        updateShadowFrustum(0,0,62);
      }
      if(composer&&qualityMonitor.quality==='high'){
        try{composer.render(dt);}catch{teardownComposer();renderer.render(world.scene,world.camera);}
      }else{
        renderer.render(world.scene,world.camera);
      }
    },
    dispose(){
      observer.disconnect();
      teardownComposer();
      if(envRT){envRT.dispose();envRT=null;world.scene.environment=null;}
      if(world.keyLight?.shadow?.map){world.keyLight.shadow.map.dispose();world.keyLight.shadow.map=null;}
      disposeSceneObjects(world.scene);
      renderer.dispose();
    }
  };
}
