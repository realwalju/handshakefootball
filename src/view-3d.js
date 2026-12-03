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

export function updateBall(world,ball,dt=1/60,interpolate=false,prediction=0){
  const bx=(ball.x+(ball.vx||0)*prediction-W/2)*SCALE,bz=(ball.y+(ball.vy||0)*prediction-H/2)*SCALE;
  const bzHeight=Math.max(0,(ball.z||0)+(ball.vz||0)*prediction),by=.31+bzHeight*SCALE;
  const blend=interpolate?1-Math.exp(-25*dt):1,fresh=!world.userData?.ballInitialized||Math.hypot(world.ball.position.x-bx,world.ball.position.z-bz)>12;
  if(fresh){world.ball.position.set(bx,by,bz);if(world.userData)world.userData.ballInitialized=true;}
  else{
    world.ball.position.x+=(bx-world.ball.position.x)*blend;
    world.ball.position.y+=(by-world.ball.position.y)*blend;
    world.ball.position.z+=(bz-world.ball.position.z)*blend;
  }
  world.ball.rotation.z-=(ball.vx||0)*SCALE*dt/.3;world.ball.rotation.x+=(ball.vy||0)*SCALE*dt/.3;
  const h=Math.max(0,world.ball.position.y-.31);
  world.ballShadow.position.set(world.ball.position.x,.06,world.ball.position.z);
  world.ballShadow.scale.setScalar(Math.max(.3,1/(1+h*.26)));
  world.ballShadow.material.opacity=Math.max(.05,.4*Math.exp(-h*.32));
}

function pitchMarkings(){
  const vertices=[];
  const line=(x1,z1,x2,z2,width=.13)=>{
    const d=Math.hypot(x2-x1,z2-z1),nx=-(z2-z1)/d*width/2,nz=(x2-x1)/d*width/2;
    vertices.push(x1+nx,.03,z1+nz,x1-nx,.03,z1-nz,x2+nx,.03,z2+nz,
      x2+nx,.03,z2+nz,x1-nx,.03,z1-nz,x2-nx,.03,z2-nz);
  };
  const rect=(x,z,w,h)=>{line(x,z,x+w,z);line(x+w,z,x+w,z+h);line(x+w,z+h,x,z+h);line(x,z+h,x,z);};
  const arc=(x,z,r,start=0,end=Math.PI*2)=>{for(let n=0;n<96;n++){const a=start+(end-start)*n/96,b=start+(end-start)*(n+1)/96;line(x+Math.cos(a)*r,z+Math.sin(a)*r,x+Math.cos(b)*r,z+Math.sin(b)*r);}};
  rect(-HALF_X,-HALF_Z,HALF_X*2,HALF_Z*2);line(0,-HALF_Z,0,HALF_Z);arc(0,0,9.1);arc(0,0,.2);
  for(const side of [-1,1]){
    rect(side<0?-HALF_X:HALF_X-16.5,-20.2,16.5,40.4);
    rect(side<0?-HALF_X:HALF_X-5.5,-9.2,5.5,18.4);
    arc(side*(HALF_X-11),0,.2);
    const middle=side<0?0:Math.PI;arc(side*(HALF_X-11),0,9.1,middle-.93,middle+.93);
    for(const end of [-1,1])arc(side*HALF_X,end*HALF_Z,1.2,side<0?(end<0?0:-Math.PI/2):(end<0?Math.PI/2:Math.PI),side<0?(end<0?Math.PI/2:0):(end<0?Math.PI:Math.PI*1.5));
  }
  const geometry=new THREE.BufferGeometry();geometry.setAttribute('position',new THREE.Float32BufferAttribute(vertices,3));geometry.computeVertexNormals();
  return new THREE.Mesh(geometry,new THREE.MeshBasicMaterial({color:0xe4eed6,side:THREE.DoubleSide,toneMapped:false}));
}
function beam(parent,from,to,radius=.1,material=white,shadow=false){
  const a=new THREE.Vector3(...from),b=new THREE.Vector3(...to),direction=b.clone().sub(a);
  const object=mesh(new THREE.CylinderGeometry(radius,radius,direction.length(),8),material,parent);
  object.position.copy(a.add(b).multiplyScalar(.5));object.quaternion.setFromUnitVectors(new THREE.Vector3(0,1,0),direction.normalize());
  object.castShadow=shadow;return object;
}
function goal(side){
  const group=new THREE.Group();group.name=side<0?'goal-left':'goal-right';
  const x=side*HALF_X,back=x+side*2.75,topY=2.24,frameMat=solid(0xd6e1da);
  for(const z of [-3.66,3.66]){
    beam(group,[x,0,z],[x,2.44,z],.1,white,true);
    beam(group,[x,2.44,z],[back,topY,z],.055,frameMat);
    beam(group,[back,topY,z],[back,.08,z],.055,frameMat);
    beam(group,[x,.08,z],[back,.08,z],.055,frameMat);
  }
  beam(group,[x,2.44,-3.66],[x,2.44,3.66],.1,white,true);
  beam(group,[back,topY,-3.66],[back,topY,3.66],.05,frameMat);
  beam(group,[back,.08,-3.66],[back,.08,3.66],.05,frameMat);
  const points=[];const segment=(a,b)=>points.push(...a,...b);
  for(let z=-3.66;z<=3.66;z+=.32){segment([back,.08,z],[back,topY,z]);segment([x,2.44,z],[back,topY,z]);}
  for(let y=.08;y<=topY+.02;y+=.3){
    segment([back,y,-3.66],[back,y,3.66]);
    for(const z of [-3.66,3.66])segment([x,y,z],[back,y,z]);
  }
  for(let t=.25;t<1;t+=.2){const px=x+(back-x)*t,py=2.44+(topY-2.44)*t;segment([px,py,-3.66],[px,py,3.66]);for(const z of [-3.66,3.66])segment([px,.08,z],[px,py,z]);}
  const netGeometry=new THREE.BufferGeometry();netGeometry.setAttribute('position',new THREE.Float32BufferAttribute(points,3));
  group.add(new THREE.LineSegments(netGeometry,new THREE.LineBasicMaterial({color:0xe8f2eb,transparent:true,opacity:.52})));
  const veilMat=new THREE.MeshBasicMaterial({color:0xd8ece3,transparent:true,opacity:.09,side:THREE.DoubleSide,depthWrite:false});
  const backVeil=mesh(new THREE.PlaneGeometry(7.32,topY-.08),veilMat,group,back,topY/2+.04,0);backVeil.rotation.y=Math.PI/2;
  const topVeil=mesh(new THREE.PlaneGeometry(Math.hypot(2.75,2.44-topY),7.32),veilMat,group,(x+back)/2,(2.44+topY)/2,0);
  topVeil.rotation.x=-Math.PI/2;topVeil.rotation.y=side*Math.atan2(2.44-topY,2.75);
  return group;
}
function skyDome(){
  const geo=new THREE.SphereGeometry(440,24,14),pos=geo.attributes.position,colors=[],c=new THREE.Color();
  const low=new THREE.Color(0x0b161e),horizon=new THREE.Color(0x1f3646),mid=new THREE.Color(0x122335),zenith=new THREE.Color(0x08101c);
  for(let i=0;i<pos.count;i++){
    const h=pos.getY(i)/440;
    if(h<=0)c.copy(low).lerp(horizon,Math.max(0,1+h*4));
    else if(h<.18)c.copy(horizon).lerp(mid,h/.18);
    else c.copy(mid).lerp(zenith,(h-.18)/.82);
    colors.push(c.r,c.g,c.b);
  }
  geo.setAttribute('color',new THREE.Float32BufferAttribute(colors,3));
  return new THREE.Mesh(geo,new THREE.MeshBasicMaterial({vertexColors:true,side:THREE.BackSide,depthWrite:false,fog:false}));
}
function turfPitch(){
  const w=320,h=192,data=new Uint8Array(w*h*4),bands=20;
  for(let y=0;y<h;y++)for(let x=0;x<w;x++){
    const band=Math.floor(x*bands/w)%2,cross=Math.floor(y*12/h)%2;
    const hash=((Math.sin(x*12.9898+y*78.233)*43758.5453)%1+1)%1;
    const grain=(hash-.5)*7+(cross?2:-2),base=band?[54,116,78]:[47,108,72];
    const i=(y*w+x)*4;
    data[i]=Math.max(0,Math.min(255,base[0]+grain));
    data[i+1]=Math.max(0,Math.min(255,base[1]+grain));
    data[i+2]=Math.max(0,Math.min(255,base[2]+grain));
    data[i+3]=255;
  }
  const tex=new THREE.DataTexture(data,w,h,THREE.RGBAFormat);
  tex.colorSpace=THREE.SRGBColorSpace;tex.magFilter=THREE.LinearFilter;tex.minFilter=THREE.LinearMipmapLinearFilter;tex.generateMipmaps=true;tex.needsUpdate=true;
  const plane=new THREE.Mesh(new THREE.PlaneGeometry(W*SCALE,H*SCALE),new THREE.MeshStandardMaterial({map:tex,roughness:.92}));
  plane.rotation.x=-Math.PI/2;plane.receiveShadow=true;return plane;
}
function adAtlas(){
  if(typeof document!=='undefined'){
    const canvas=document.createElement('canvas');canvas.width=1024;canvas.height=512;
    const ctx=canvas.getContext('2d');
    const panels=[
      {bg:'#10242c',accent:'#d5f581',fg:'#f0f1dd',title:'TOUCHLINE DUEL',sub:'ELEVEN A SIDE'},
      {bg:'#e66c54',accent:'#14252d',fg:'#f4f2e3',title:'CORAL FC',sub:'MAKE THE PLAY'},
      {bg:'#63b8e0',accent:'#112333',fg:'#f4f2e3',title:'SKY UNITED',sub:'READ THE GAME'},
      {bg:'#172731',accent:'#efc45f',fg:'#d5f581',title:'MATCHDAY 01',sub:'FIND THE SPACE'}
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
  const w=64,h=32,data=new Uint8Array(w*h*4),cols=[[16,36,44],[230,108,84],[99,184,224],[23,39,49]];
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
  scene.add(
    Object.assign(new THREE.Mesh(mergeGeometries(faces),new THREE.MeshBasicMaterial({map:adAtlas(),toneMapped:false})),{name:'perimeter-boards'}),
    Object.assign(new THREE.Mesh(mergeGeometries(frames),solid(0x162229)),{name:'perimeter-boards'})
  );
}
function stadiumAndCrowd(scene){
  const darkParts=[],midParts=[],trimParts=[],seats=[];
  const box=(arr,cx,cy,cz,sx,sy,sz,ry=0,rx=0)=>{
    const g=new THREE.BoxGeometry(sx,sy,sz);if(rx)g.rotateX(rx);if(ry)g.rotateY(ry);g.translate(cx,cy,cz);arr.push(g);
  };
  const pushSeats=(x,y,z,ry,span,count,isX,teamBias)=>{
    for(let i=0;i<count;i++){
      const u=-span/2+(i+.5)*span/count,hash=((Math.sin((x+i)*12.9898+(z+y)*78.233)*43758.5453)%1+1)%1;
      if(hash<.14)continue;
      const j=(hash-.5)*.45;
      seats.push({x:isX?x:x+u+j,y:y+.02,z:isX?z+u+j:z,ry,hash,teamBias});
    }
  };
  box(darkParts,0,-.38,-48.5,116,.55,18);box(darkParts,0,-.38,44,116,.55,9);
  for(const side of [-1,1])box(darkParts,side*67,-.38,-1,16,.55,82);
  // North stand (lower + upper + canopy)
  for(let r=0;r<7;r++){const y=.7+r*.65,z=-40.6-r*1.15;box(r%2?midParts:darkParts,0,y/2-.1,z,112,y+.2,1.18);pushSeats(0,y,z,0,108,48,false,.5);}
  box(midParts,0,5.5,-48.3,112,1.7,.6);box(trimParts,0,5.8,-47.95,112,.32,.15);
  for(let r=0;r<6;r++){const y=6.9+r*.8,z=-49.1-r*1.15;box(r%2?midParts:darkParts,0,y/2+1.2,z,112,y-2.4,1.18);pushSeats(0,y,z,0,108,48,false,.5);}
  box(darkParts,0,6.7,-56.3,114,13.6,.8);
  box(midParts,0,14.1,-51.8,114,.42,10.2,0,-.13);
  for(let b=-50;b<=50;b+=20)box(darkParts,b,13.6,-51.8,.5,.55,9.6,0,-.13);
  // East & West stands
  for(const side of [-1,1]){
    for(let r=0;r<6;r++){const y=.7+r*.65,x=side*(60.2+r*1.15);box(r%2?midParts:darkParts,x,y/2-.1,0,1.18,y+.2,76);pushSeats(x,y,0,side<0?Math.PI/2:-Math.PI/2,72,32,true,side<0?.75:.25);}
    box(midParts,side*66.8,4.75,0,.6,1.5,76);box(trimParts,side*66.45,5.05,0,.15,.28,76);
    for(let r=0;r<5;r++){const y=6+r*.8,x=side*(67.6+r*1.15);box(r%2?midParts:darkParts,x,y/2+1,0,1.18,y-2,76);pushSeats(x,y,0,side<0?Math.PI/2:-Math.PI/2,72,32,true,side<0?.75:.25);}
    box(darkParts,side*73.7,5.7,0,.8,11.6,78);
    const roof=new THREE.BoxGeometry(9.2,.4,78);roof.rotateZ(side*.13);roof.translate(side*69.9,12.1,0);midParts.push(roof);
  }
  // Low South stand (stays well below broadcast and wide camera sightlines)
  for(let r=0;r<4;r++){const y=.65+r*.52,z=40.6+r*1.15;box(r%2?midParts:darkParts,0,y/2-.1,z,112,y+.2,1.18);pushSeats(0,y,z,Math.PI,108,44,false,.5);}
  box(midParts,0,1.4,45.3,112,2.8,.6);
  // North-West & North-East corner connector stands
  for(const side of [-1,1])for(let r=0;r<4;r++){
    const dist=r*1.2,cx=side*(59+dist*.7),cz=-41-dist*.7,y=.9+r*.75;
    box(r%2?midParts:darkParts,cx,y/2-.1,cz,12,y+.2,1.2,side*-Math.PI/4);
  }
  scene.add(
    Object.assign(new THREE.Mesh(mergeGeometries(darkParts),solid(0x1f2f38)),{name:'stadium-stands'}),
    Object.assign(new THREE.Mesh(mergeGeometries(midParts),solid(0x2d414c)),{name:'stadium-stands'}),
    Object.assign(new THREE.Mesh(mergeGeometries(trimParts),new THREE.MeshBasicMaterial({color:0x7eb8cf})),{name:'stadium-stands'})
  );
  const specGeo=mergeGeometries([
    new THREE.BoxGeometry(.54,.62,.32).translate(0,.31,0),
    new THREE.BoxGeometry(.28,.28,.28).translate(0,.8,0)
  ]);
  const crowd=new THREE.InstancedMesh(specGeo,new THREE.MeshStandardMaterial({roughness:.9,flatShading:true}),seats.length);
  const m=new THREE.Matrix4(),c=new THREE.Color(),palette=[0x2c3f4a,0xd7dce0,0x4c6873,0xc7a368,0x374c57],baseY=new Float32Array(seats.length);
  seats.forEach((s,i)=>{
    m.makeRotationY(s.ry);m.setPosition(s.x,s.y,s.z);crowd.setMatrixAt(i,m);baseY[i]=s.y;
    const pick=s.hash<.32?KIT[s.hash<s.teamBias*.32?0:1]:palette[Math.floor(s.hash*29)%palette.length];
    c.setHex(pick).offsetHSL(0,0,(s.hash-.5)*.08);crowd.setColorAt(i,c);
  });
  crowd.instanceMatrix.needsUpdate=true;if(crowd.instanceColor)crowd.instanceColor.needsUpdate=true;
  crowd.computeBoundingSphere();crowd.frustumCulled=false;crowd.name='stadium-crowd';scene.add(crowd);
  return {crowd,baseY};
}
function floodlights(scene){
  const steelParts=[],lampParts=[],coneParts=[];
  const glowTex=softRadialTexture(255,242,205,1.7,48);
  const glowMat=new THREE.SpriteMaterial({map:glowTex,color:0xfff3d4,transparent:true,opacity:.68,blending:THREE.AdditiveBlending,depthWrite:false,fog:false});
  const beamMat=new THREE.MeshBasicMaterial({color:0xfff3d4,transparent:true,opacity:.035,blending:THREE.AdditiveBlending,side:THREE.DoubleSide,depthWrite:false});
  const m=new THREE.Matrix4(),q=new THREE.Quaternion(),e=new THREE.Euler(),p=new THREE.Vector3(),s=new THREE.Vector3(1,1,1);
  for(const side of [-1,1])for(const end of [-1,1]){
    const tx=side*68.5,tz=end*49.5,ry=Math.atan2(-tx,-tz);
    const towerMat=new THREE.Matrix4().compose(p.set(tx,0,tz),q.setFromEuler(e.set(0,ry,0)),s);
    const headMat=new THREE.Matrix4().compose(p.set(0,30.6,.9),q.setFromEuler(e.set(.46,0,0)),s).premultiply(towerMat);
    steelParts.push(
      new THREE.BoxGeometry(2.8,1.4,2.8).translate(0,.7,0).applyMatrix4(towerMat),
      new THREE.CylinderGeometry(.42,.88,30,6).translate(0,15.5,0).applyMatrix4(towerMat),
      new THREE.BoxGeometry(6.8,2.4,.5).applyMatrix4(headMat)
    );
    lampParts.push(new THREE.PlaneGeometry(6.1,1.85).translate(0,0,.28).applyMatrix4(headMat));
    coneParts.push(new THREE.ConeGeometry(8.5,18,12,1,true).rotateX(-Math.PI/2).translate(0,0,9.2).applyMatrix4(headMat));
    const glow=new THREE.Sprite(glowMat);glow.position.set(0,0,.6).applyMatrix4(headMat);glow.scale.set(19,19,1);glow.name='floodlight-glow';
    scene.add(glow);
  }
  scene.add(
    Object.assign(new THREE.Mesh(mergeGeometries(steelParts),solid(0x283842)),{name:'floodlight-towers'}),
    Object.assign(new THREE.Mesh(mergeGeometries(lampParts),new THREE.MeshBasicMaterial({color:0xfff7e2,toneMapped:false})),{name:'floodlight-lamps'}),
    Object.assign(new THREE.Mesh(mergeGeometries(coneParts),beamMat),{name:'floodlight-beams'})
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
  ring.rotation.x=-Math.PI/2;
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
export function followFrame(ball,active,aspect=1.5){
  const focus=new THREE.Vector3(ball.x*.65+active.x*.35,0,ball.z*.65+active.z*.35);
  const spread=Math.max(Math.abs(ball.x-active.x)/Math.max(.65,aspect),Math.abs(ball.z-active.z));
  return {focus,distance:Math.max(38,spread*2+28)};
}

export function createWorld(){
  const scene=new THREE.Scene();scene.background=new THREE.Color(0x0f1d28);scene.fog=new THREE.Fog(0x182b37,230,520);
  scene.add(skyDome());
  scene.add(new THREE.HemisphereLight(0xd4e2f2,0x274b3a,1.9));
  const sun=new THREE.DirectionalLight(0xfff0d6,2.55);sun.position.set(-30,72,38);sun.castShadow=true;
  sun.shadow.mapSize.set(1024,1024);Object.assign(sun.shadow.camera,{left:-68,right:68,top:52,bottom:-52,near:10,far:165});
  sun.shadow.normalBias=.06;sun.shadow.bias=-.0003;scene.add(sun);
  const fill=new THREE.DirectionalLight(0x88b4e8,.62);fill.position.set(42,48,-36);scene.add(fill);
  const apron=mesh(new THREE.BoxGeometry(122,.8,84),solid(0x214838),scene,0,-.45);apron.receiveShadow=true;
  scene.add(turfPitch(),pitchMarkings(),goal(-1),goal(1));
  perimeterBoards(scene);const {crowd,baseY}=stadiumAndCrowd(scene);floodlights(scene);
  const flags=[];
  for(const side of [-1,1])for(const end of [-1,1]){
    const flag=new THREE.Group();flag.position.set(side*(HALF_X+.4),0,end*(HALF_Z+.4));
    beam(flag,[0,0,0],[0,1.55,0],.034,white);
    const cloth=mesh(new THREE.PlaneGeometry(.68,.4),new THREE.MeshBasicMaterial({color:0xd5f581,side:THREE.DoubleSide}),flag,.34,1.32);
    flags.push(cloth);scene.add(flag);
  }
  const players=new Map();for(let id=0;id<22;id++){const model=createPlayerModel({id,team:Math.floor(id/11),n:id%11+1});players.set(id,model);scene.add(model);}
  const ballGeometry=new THREE.IcosahedronGeometry(.3,1),colors=[],color=new THREE.Color();
  for(let n=0;n<ballGeometry.attributes.position.count;n++){color.setHex(Math.floor(n/3)%5===0?0x24343a:0xf4f2e3);colors.push(color.r,color.g,color.b);}
  ballGeometry.setAttribute('color',new THREE.Float32BufferAttribute(colors,3));
  const ball=mesh(ballGeometry,new THREE.MeshStandardMaterial({vertexColors:true,roughness:.8,flatShading:true}),scene,0,.31);ball.castShadow=true;ball.name='match-ball';
  const shadowPlane=new THREE.PlaneGeometry(1.05,1.05),shadowTex=softRadialTexture(7,24,28,1.9,32);
  const ballShadow=mesh(shadowPlane,new THREE.MeshBasicMaterial({map:shadowTex,transparent:true,opacity:.4,depthWrite:false}),scene,0,.06);ballShadow.rotation.x=-Math.PI/2;
  const selected=selection(0xd5f581),opponent=selection(0xd6e2e5);opponent.userData.pointer.visible=false;scene.add(selected,opponent);
  const receiver=selection(0xffd986);receiver.userData.pointer.visible=false;scene.add(receiver);
  const energy=new THREE.Group();mesh(new THREE.BoxGeometry(2.2,.12,.1),dark,energy);
  const energyFill=mesh(new THREE.BoxGeometry(2.1,.09,.12),new THREE.MeshBasicMaterial({color:0xd5f581,toneMapped:false}),energy);scene.add(energy);
  const charge=new THREE.Group();mesh(new THREE.BoxGeometry(3,.18,.12),dark,charge);
  const chargeFill=mesh(new THREE.BoxGeometry(2.9,.13,.14),new THREE.MeshBasicMaterial({color:0xffbb70,toneMapped:false}),charge);scene.add(charge);
  const aim=new THREE.ArrowHelper(new THREE.Vector3(1,0,0),new THREE.Vector3(),5,0xd5f581,1,.55);scene.add(aim);
  const camera=new THREE.PerspectiveCamera(43,1.5,.1,1000);fitWideCamera(camera,1.5);
  return {scene,camera,players,ball,ballShadow,selected,opponent,receiver,energy,energyFill,charge,chargeFill,aim,crowd,flags,userData:{crowdBaseY:baseY,crowdPhase:0,ballInitialized:false}};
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
  renderer.setPixelRatio(Math.min(window.devicePixelRatio||1,1.75));renderer.outputColorSpace=THREE.SRGBColorSpace;
  renderer.toneMapping=THREE.ACESFilmicToneMapping;renderer.toneMappingExposure=1.15;
  renderer.shadowMap.enabled=true;renderer.shadowMap.type=THREE.PCFShadowMap;
  const world=createWorld();addJerseyNumbers(world.players);
  let cameraMode='follow',lastTime=0,lastGame=null,snapshotAt=0,cameraReady=false,cameraDistance=38,lastScore=[0,0],goalScorer=-1;
  const focus=new THREE.Vector3(),direction=new THREE.Vector3();
  const resize=()=>{
    const rect=canvas.parentElement.getBoundingClientRect(),width=Math.max(1,Math.round(rect.width)),height=Math.max(1,Math.round(rect.height));
    renderer.setSize(width,height,false);world.camera.aspect=width/height;world.camera.updateProjectionMatrix();
    if(cameraMode==='wide')fitWideCamera(world.camera,width/height);
  };
  const observer=new ResizeObserver(resize);observer.observe(canvas.parentElement);resize();
  canvas.addEventListener('webglcontextlost',event=>{event.preventDefault();onUnavailable();});
  return {
    setCameraMode(value){cameraMode=value;cameraReady=false;resize();},
    render(game,{team=0,mode='lobby',input={},chargeStart=0,now=0}={}){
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
      if(world.flags)world.flags.forEach((f,i)=>{f.rotation.y=Math.sin(now*.004+i*1.7)*.18;});
      world.receiver.visible=mode!=='lobby'&&!!game.pass;
      if(game.pass){world.receiver.position.set((game.pass.x-W/2)*SCALE,.02,(game.pass.y-H/2)*SCALE);world.receiver.scale.setScalar(.7);}
      world.aim.visible=mode!=='lobby'&&game.ball.owner===game.selected[team];
      if(world.aim.visible){const p=game.players[game.selected[team]],moving=Math.hypot(input.x||0,input.y||0)>.1;direction.set(moving?input.x:p.fx,0,moving?input.y:p.fy).normalize();world.aim.setDirection(direction);world.aim.position.copy(active.position).addScaledVector(direction,1.5);world.aim.position.y=.12;}
      if(cameraMode==='follow'){
        const frame=followFrame(world.ball.position,active.position,world.camera.aspect);
        if(!cameraReady){focus.copy(frame.focus);cameraDistance=frame.distance;cameraReady=true;}
        else{focus.lerp(frame.focus,1-Math.exp(-2.5*dt));cameraDistance+=(frame.distance-cameraDistance)*(1-Math.exp(-3*dt));}
        world.camera.position.set(focus.x,cameraDistance*.75,focus.z+cameraDistance*.66);world.camera.lookAt(focus);world.camera.updateMatrixWorld(true);
      }
      renderer.render(world.scene,world.camera);
    },
    dispose(){observer.disconnect();world.scene.traverse(object=>{object.geometry?.dispose();object.dispose?.();const materials=Array.isArray(object.material)?object.material:[object.material];for(const material of materials)if(material){material.map?.dispose();material.dispose();}});renderer.dispose();}
  };
}
