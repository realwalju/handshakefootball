import test from 'node:test';
import assert from 'node:assert/strict';
import * as THREE from 'three';
import {createWorld,createPlayerModel,updatePlayerModel,updateBall,updateCrowd,fitWideCamera,followFrame,matchFrame,goalBall,sidelineCameraPose,broadcastCameraPose,updateGoalNets,updateAimCurve,sprayTurf,updateTurfSpray,selectQuality,createQualityMonitor,updateQualityMonitor} from '../src/view-3d.js';
import {W,H,createGame,shotPreview} from '../public/engine.js';

test('3D world has 22 articulated players, two goals and a grounded ball',()=>{
  const world=createWorld();assert.equal(world.players.size,22);
  assert.ok(world.scene.getObjectByName('goal-left'));assert.ok(world.scene.getObjectByName('goal-right'));
  assert.equal(world.ball.name,'match-ball');assert.ok(world.ball.position.y>0);world.ball.geometry.computeBoundingSphere();assert.ok(world.ball.geometry.boundingSphere.radius<=.156);
  for(const [id,model] of world.players){
    assert.equal(model.name,`player-${id}`);assert.equal(model.userData.jerseyNumber,id%11+1);
    assert.equal(model.userData.limbs.length,2);assert.ok(model.userData.limbs.every(limb=>limb.foot));const height=new THREE.Box3().setFromObject(model).max.y;assert.ok(height>1.8&&height<2.05);
  }
});
test('broadcast camera includes the controlled player and ball with a stable minimum distance',()=>{
  const frame=followFrame(new THREE.Vector3(20,0,10),new THREE.Vector3(-10,0,-5),1.5);
  assert.deepEqual(frame.focus.toArray(),[9.5,0,4.75]);assert.equal(frame.distance,68);
  assert.equal(followFrame(new THREE.Vector3(),new THREE.Vector3(),1.5).distance,38);
});
test('3D models map pitch coordinates, face movement and animate without mutating simulation data',()=>{
  const player={id:9,n:10,team:0,x:W/2+100,y:H/2-50,fx:1,fy:0,vx:145,vy:0},before=JSON.stringify(player);
  const model=createPlayerModel(player);updatePlayerModel(model,player,1000);
  assert.equal(model.position.x,10);assert.equal(model.position.z,-5);assert.ok(Math.abs(model.rotation.y-Math.PI/2)<1e-9);
  assert.notEqual(model.userData.limbs[0].leg.rotation.x,0);assert.equal(JSON.stringify(player),before);
  assert.notEqual(model.userData.limbs[0].knee.rotation.x,0);assert.notEqual(model.userData.limbs[0].foot.rotation.x,0);
  const moving=Math.abs(model.userData.limbs[0].leg.rotation.x);updatePlayerModel(model,{...player,vx:0},1100);
  assert.ok(Math.abs(model.userData.limbs[0].leg.rotation.x)<moving);
  const arm=model.userData.limbs[0].arm,restingArm=Math.abs(arm.rotation.z);updatePlayerModel(model,{...player,vx:0,motion:'block',motionTime:.17},1150);assert.ok(Math.abs(arm.rotation.z)>restingArm);
  for(let i=0;i<60;i++)updatePlayerModel(model,{...player,vx:0},1200+i*17);
  assert.ok(Math.abs(model.userData.limbs[0].leg.rotation.x)<.001);
});
test('wide 3D camera keeps both goals and the full pitch in frame across viewport shapes',()=>{
  for(const aspect of [.75,1.2,1.5,2]){
    const camera=new THREE.PerspectiveCamera(43,aspect,.1,1000);fitWideCamera(camera,aspect);
    for(const x of [-W/20-5,W/20+5])for(const z of [-H/20-6,H/20+6])for(const y of [0,4]){
      const point=new THREE.Vector3(x,y,z).project(camera);
      assert.ok(Math.abs(point.x)<=.92&&Math.abs(point.y)<=.92,`clipped pitch at aspect ${aspect}`);
      assert.ok(point.z>-1&&point.z<1);
    }
  }
});
test('ball mesh height follows ball.z while soft shadow shrinks and fades with height',()=>{
  const world=createWorld();
  const baseBall={x:W/2,y:H/2,vx:0,vy:0,z:0};
  updateBall(world,baseBall);
  assert.ok(Math.abs(world.ball.position.y-.16)<1e-6);
  assert.equal(world.ballShadow.position.y,.06);
  const groundScale=world.ballShadow.scale.x,groundOpacity=world.ballShadow.material.opacity;
  updateBall(world,{x:W/2+50,y:H/2-30,vx:0,vy:0,z:20});
  assert.equal(world.ball.position.x,5);assert.equal(world.ball.position.z,-3);
  assert.ok(Math.abs(world.ball.position.y-2.16)<1e-6);
  assert.equal(world.ballShadow.position.x,5);assert.equal(world.ballShadow.position.z,-3);assert.equal(world.ballShadow.position.y,.06);
  assert.ok(world.ballShadow.scale.x<groundScale);
  assert.ok(world.ballShadow.material.opacity<groundOpacity);
  const midScale=world.ballShadow.scale.x,midOpacity=world.ballShadow.material.opacity;
  updateBall(world,{x:W/2+50,y:H/2-30,vx:0,vy:0,z:50});
  assert.ok(Math.abs(world.ball.position.y-5.16)<1e-6);
  assert.ok(world.ballShadow.scale.x<midScale&&world.ballShadow.material.opacity<midOpacity);
  updateBall(world,{x:W/2,y:H/2,vx:0,vy:0});
  assert.ok(Math.abs(world.ball.position.y-.16)<1e-6);
});
test('header, lob and dive motions animate poses cleanly without mutating player state',()=>{
  const player={id:1,n:1,team:0,x:W/2,y:H/2,fx:1,fy:0,vx:0,vy:0};
  const model=createPlayerModel(player);
  updatePlayerModel(model,player,1000);
  const restingArm=Math.abs(model.userData.limbs[0].arm.rotation.z);
  const headerInput={...player,motion:'header',motionTime:.21},headerBefore=JSON.stringify(headerInput);
  updatePlayerModel(model,headerInput,1050);
  assert.equal(JSON.stringify(headerInput),headerBefore);
  const jumpHeight=model.userData.rig.position.y*model.scale.y;
  assert.ok(jumpHeight>.35&&jumpHeight<.45,`expected ~0.4m jump, got ${jumpHeight}`);
  assert.ok(model.userData.body.rotation.x>.2);
  assert.ok(Math.abs(model.userData.limbs[0].arm.rotation.z)>restingArm);

  updatePlayerModel(model,{...player,motion:'kick',motionTime:.16},1100);
  const kickLegX=model.userData.limbs[1].leg.rotation.x;
  updatePlayerModel(model,{...player,motion:'lob',motionTime:.19},1150);
  assert.ok(model.userData.limbs[1].leg.rotation.x<kickLegX);

  const headWorld=new THREE.Vector3();
  const divePlus={...player,motion:'dive',motionTime:.25,diveDir:1},diveBefore=JSON.stringify(divePlus);
  updatePlayerModel(model,divePlus,1200);
  assert.equal(JSON.stringify(divePlus),diveBefore);
  model.updateMatrixWorld(true);
  model.userData.head.getWorldPosition(headWorld);
  assert.ok(model.userData.rig.quaternion.angleTo(new THREE.Quaternion())>1);
  assert.ok(headWorld.z>model.position.z+.5);
  assert.ok(headWorld.y<.85);
  assert.ok(model.userData.limbs[0].arm.rotation.x<-2);

  updatePlayerModel(model,{...player,motion:'dive',motionTime:.25,diveDir:-1},1250);
  model.updateMatrixWorld(true);
  model.userData.head.getWorldPosition(headWorld);
  assert.ok(headWorld.z<model.position.z-.5);

  updatePlayerModel(model,{...player,motion:'dive',motionTime:.25},1300);
  updatePlayerModel(model,player,1350);
  assert.equal(model.userData.rig.position.y,0);
  assert.ok(model.userData.rig.quaternion.angleTo(new THREE.Quaternion())<.001);
});
test('stadium builds cleanly with low draw calls, animated crowd and unobstructed cameras',()=>{
  const world=createWorld();
  assert.ok(world.crowd&&world.crowd.isInstancedMesh&&world.crowd.count>500);
  assert.ok(world.scene.getObjectByName('stadium-stands'));
  assert.ok(world.scene.getObjectByName('perimeter-boards'));
  assert.ok(world.scene.getObjectByName('floodlight-towers'));
  assert.ok(world.scene.getObjectByName('floodlight-lamps'));
  const baseY0=world.userData.crowdBaseY[0];
  updateCrowd(world,1/60,false);const idleY=world.crowd.instanceMatrix.array[13];
  updateCrowd(world,.2,true);const goalY=world.crowd.instanceMatrix.array[13];
  assert.ok(idleY>baseY0&&idleY<=baseY0+.046);
  assert.ok(goalY>baseY0+.05&&goalY<=baseY0+.25);

  world.scene.updateMatrixWorld(true);
  const hudRoots=new Set([world.selected,world.opponent,world.receiver,world.switchRing,world.passLine,world.setPieceTarget,world.energy,world.charge,world.aim,world.ball,world.ballShadow]);
  let stadiumDrawCalls=0;const blockers=[];
  world.scene.traverse(obj=>{
    if(obj.name==='stadium-stands'||obj.name==='perimeter-boards'||obj.name==='floodlight-towers'||obj.name==='stadium-crowd'){
      assert.equal(obj.castShadow,false);blockers.push(obj);
    }
    if(obj.isMesh||obj.isInstancedMesh||obj.isLineSegments||obj.isSprite){
      let p=obj,skip=false;
      while(p){if(hudRoots.has(p)||/^(player-|goal-)/.test(p.name||''))skip=true;p=p.parent;}
      if(!skip)stadiumDrawCalls++;
    }
  });
  assert.ok(stadiumDrawCalls<=26,`expected compact stadium draw calls, got ${stadiumDrawCalls}`);

  const raycaster=new THREE.Raycaster(),target=new THREE.Vector3();
  const assertClear=(camPos,tx,tz,label)=>{
    target.set(tx,.5,tz);const dir=target.clone().sub(camPos),dist=dir.length();
    raycaster.set(camPos,dir.normalize());raycaster.far=dist-.2;
    const hits=raycaster.intersectObjects(blockers,false);
    assert.equal(hits.length,0,`camera blocked in ${label} at (${tx},${tz})`);
  };
  for(const aspect of [.75,1.2,1.5,2]){
    const cam=new THREE.PerspectiveCamera(43,aspect,.1,1000);fitWideCamera(cam,aspect);
    for(const x of [-W/20,0,W/20])for(const z of [-H/20,0,H/20])assertClear(cam.position,x,z,`wide-${aspect}`);
  }
  const spots=[[0,0],[W/20,H/20],[-W/20,H/20],[W/20,-H/20],[-W/20,-H/20],[0,H/20],[0,-H/20]];
  for(const [bx,bz] of spots)for(const [ax,az] of spots){
    const frame=followFrame(new THREE.Vector3(bx,0,bz),new THREE.Vector3(ax,0,az),1.5);
    const camPos=new THREE.Vector3(frame.focus.x,frame.distance*.75,frame.focus.z+frame.distance*.66);
    assertClear(camPos,bx,bz,'follow-ball');assertClear(camPos,ax,az,'follow-active');
  }
});

test('ball uses smooth PBR clearcoat material and rotates sensibly on the ground and in the air',()=>{
  const world=createWorld();
  assert.equal(world.ball.geometry.type,'SphereGeometry');
  assert.ok(world.ball.material.isMeshPhysicalMaterial&&world.ball.material.clearcoat>0);
  assert.ok(world.ball.material.map&&world.ball.material.bumpMap);

  updateBall(world,{x:W/2,y:H/2,vx:0,vy:0,z:0},1/60);
  const startQuat=world.ball.quaternion.clone();
  updateBall(world,{x:W/2+2,y:H/2,vx:120,vy:0,z:0},1/60);
  const rollAngle=startQuat.angleTo(world.ball.quaternion);
  const expectedAngle=(120*.1/60)/.155;
  assert.ok(Math.abs(rollAngle-expectedAngle)<.05,`expected roll ~${expectedAngle}, got ${rollAngle}`);
  assert.ok(world.ball.quaternion.z<0,'rolling toward +X rotates top around -Z');

  const midQuat=world.ball.quaternion.clone();
  updateBall(world,{x:W/2+4,y:H/2+1.5,vx:80,vy:60,z:25},1/60);
  assert.ok(midQuat.angleTo(world.ball.quaternion)>.05,'ball retains spin in the air');
});

test('goals feature painted-metal posts, stanchions and box nets that ripple on goals',()=>{
  const world=createWorld();
  for(const name of ['goal-left','goal-right']){
    const g=world.scene.getObjectByName(name);
    assert.ok(g,`missing ${name}`);
    const posts=g.getObjectByName('goal-posts');
    const stanchions=g.getObjectByName('goal-stanchions');
    const net=g.getObjectByName('goal-net');
    assert.ok(posts&&posts.castShadow&&posts.material.clearcoat>0);
    assert.ok(stanchions);
    assert.ok(net&&net.material.alphaMap&&net.material.transparent&&net.material.side===THREE.DoubleSide);
  }
  const leftNet=world.scene.getObjectByName('goal-left').getObjectByName('goal-net');
  const before=new Float32Array(leftNet.geometry.attributes.position.array);
  updateGoalNets(world,{phase:'goal',ball:{x:10,y:H/2,z:10}},1000,1/60);
  const after=leftNet.geometry.attributes.position.array;
  let maxDelta=0;
  for(let i=0;i<before.length;i++)maxDelta=Math.max(maxDelta,Math.abs(after[i]-before[i]));
  assert.ok(maxDelta>.02,'goal net ripples on goal');
});

test('pitch turf, markings, smooth stadium materials and night key light are properly configured',()=>{
  const world=createWorld();
  const turf=world.scene.getObjectByName('pitch-turf');
  assert.ok(turf&&turf.receiveShadow&&turf.material.map&&turf.material.normalMap&&turf.material.roughnessMap);
  const markings=world.scene.getObjectByName('pitch-markings');
  assert.ok(markings&&markings.receiveShadow&&markings.material.alphaMap&&markings.material.polygonOffset);
  assert.ok(world.keyLight&&world.keyLight.castShadow&&world.keyLight.shadow.mapSize.x===2048);
  assert.equal(world.keyLight.target.parent,world.scene);
  world.scene.traverse(obj=>{
    if(obj.name==='stadium-stands'||obj.name==='stadium-crowd'){
      assert.notEqual(obj.material.flatShading,true);
    }
  });
});

test('quality selection and adaptive frame-time monitor switch cleanly between high and low',()=>{
  assert.equal(selectQuality({width:1280,height:720,dpr:1.5,coarsePointer:false,hardwareConcurrency:8}),'high');
  assert.equal(selectQuality({width:390,height:844,dpr:2,coarsePointer:true,hardwareConcurrency:6}),'low');
  assert.equal(selectQuality({width:640,height:480,dpr:1,coarsePointer:false,hardwareConcurrency:8}),'low');
  assert.equal(selectQuality({width:1280,height:720,dpr:1,coarsePointer:false,hardwareConcurrency:2}),'low');

  const monitor=createQualityMonitor('high');
  for(let i=0;i<150;i++)assert.equal(updateQualityMonitor(monitor,16.6),'high');
  for(let i=0;i<30;i++)updateQualityMonitor(monitor,26);
  assert.equal(monitor.quality,'high','transient slowdown does not immediately downgrade');
  for(let i=0;i<100;i++)updateQualityMonitor(monitor,28);
  assert.equal(monitor.quality,'low','sustained >22ms frame time downgrades to low');
});

test('TV broadcast camera framing keeps ball and controlled player in view across aspects',()=>{
  const world=createWorld();
  const blockers=[];
  world.scene.traverse(obj=>{
    if(['stadium-stands','perimeter-boards','floodlight-towers','stadium-crowd'].includes(obj.name))blockers.push(obj);
  });
  const raycaster=new THREE.Raycaster(),dir=new THREE.Vector3(),target=new THREE.Vector3();
  const spots=[[0,0],[W/20,H/20],[-W/20,H/20],[W/20,-H/20],[-W/20,-H/20],[0,H/20],[0,-H/20]];
  for(const aspect of [.75,1.2,1.5,2]){
    const cam=new THREE.PerspectiveCamera(32,aspect,.1,1000);
    for(const [bx,bz] of spots)for(const [ax,az] of spots){
      const frame=followFrame(new THREE.Vector3(bx,0,bz),new THREE.Vector3(ax,0,az),aspect);
      const look=new THREE.Vector3(Math.min(1,aspect)*4,0,Math.min(1,aspect)*2.2);
      const pose=broadcastCameraPose(frame,look);
      cam.position.copy(pose.position);cam.lookAt(pose.target);cam.updateMatrixWorld(true);
      for(const [px,pz] of [[bx,bz],[ax,az]]){
        const ndc=new THREE.Vector3(px,1,pz).project(cam);
        assert.ok(Math.abs(ndc.x)<=.94&&Math.abs(ndc.y)<=.94,`clipped broadcast at aspect ${aspect} (${px},${pz})`);
        target.set(px,.5,pz);dir.copy(target).sub(cam.position);
        const dist=dir.length();
        raycaster.set(cam.position,dir.normalize());raycaster.far=dist-.2;
        assert.equal(raycaster.intersectObjects(blockers,false).length,0,'broadcast sightline blocked');
      }
    }
  }
});

test('match framing stays close to a breakaway and the goal holds at the net',()=>{
  const ball=new THREE.Vector3(50,1,20),trailing=new THREE.Vector3(-45,0,-24);
  const frame=matchFrame(ball,trailing,1.6);
  assert.ok(frame.distance<=51);assert.ok(frame.focus.distanceTo(ball)<7);
  for(const team of [0,1]){
    const event={team,y:353,z:13};
    const hit=goalBall(event,2),settled=goalBall(event,.25);
    assert.equal(hit.x,team?0:W);assert.equal(hit.z,13);
    assert.ok(Math.abs(settled.x-hit.x)>20&&Math.abs(settled.x-hit.x)<28);
    assert.equal(settled.y,353);assert.equal(settled.z,0);
  }
});

test('an official raises the card and lowers it on the next play',()=>{
  const ref={id:22,n:0,role:'REF',x:480,y:300,vx:0,vy:0,fx:1,fy:0,point:1,signalTime:1,card:true};
  const model=createPlayerModel(ref);
  updatePlayerModel(model,ref,0);
  assert.ok(model.userData.card.visible);
  assert.ok(model.userData.bones.upperArmL.rotation.z>2.8);
  updatePlayerModel(model,{...ref,signalTime:0},2000);
  assert.equal(model.userData.card.visible,false);
});

test('sideline lens is closer for dribbles and widens for aerial play',()=>{
  const ball=new THREE.Vector3(),frame=matchFrame(ball,ball,1.7);
  const pose=y=>sidelineCameraPose(frame,ball,1.7,y,new THREE.Vector3(),new THREE.Vector3());
  assert.ok(pose(0).position.y<broadcastCameraPose(frame).position.y);
  assert.ok(pose(5).position.z>pose(0).position.z);
});

test('3D slides stay grounded, kicks mirror both feet, and card reach animates cleanly',()=>{
  const base={id:4,n:5,team:0,x:500,y:340,fx:1,fy:0,vx:0,vy:0};
  const slideModel=createPlayerModel(base);
  updatePlayerModel(slideModel,{...base,vx:110,motion:'slide',motionTime:.26},100);
  assert.equal(slideModel.userData.rig.position.y,0);
  assert.ok(slideModel.userData.bones.hips.position.y<.6);
  updatePlayerModel(slideModel,{...base,motion:null,motionTime:0},900);
  assert.ok(Math.abs(slideModel.userData.bones.hips.position.y-.95)<.01);
  const rightModel=createPlayerModel(base),leftModel=createPlayerModel(base);
  updatePlayerModel(rightModel,{...base,motion:'kick',motionTime:.12,kickFoot:'R',kickSpin:.55},200);
  updatePlayerModel(leftModel,{...base,motion:'kick',motionTime:.12,kickFoot:'L',kickSpin:.55},200);
  assert.ok(Math.abs(rightModel.userData.limbs[0].leg.rotation.y)>Math.abs(leftModel.userData.limbs[0].leg.rotation.y));
  assert.ok(Math.abs(leftModel.userData.limbs[1].leg.rotation.y)>Math.abs(rightModel.userData.limbs[1].leg.rotation.y));
  const ref={id:22,n:0,role:'REF',x:480,y:300,vx:0,vy:0,fx:1,fy:0,point:1,signalTime:1.58,card:true};
  const refModel=createPlayerModel(ref);
  updatePlayerModel(refModel,ref,0);
  const drawZ=refModel.userData.bones.upperArmL.rotation.z;
  updatePlayerModel(refModel,{...ref,signalTime:1},400);
  assert.ok(refModel.userData.bones.upperArmL.rotation.z>drawZ);
  assert.ok(refModel.userData.bones.upperArmL.rotation.z>2.8);
});

test('3D curved shot preview, spinning ball wake, and turf spray particles update and expire cleanly',()=>{
  const world=createWorld(),g=createGame();g.phase='playing';
  assert.ok(world.scene.getObjectByName('pitchside-equipment')?.geometry?.attributes?.color);
  const taker=g.players[9];Object.assign(taker,{x:820,y:490,fx:1,fy:0});
  const preview=shotPreview(g,taker,-1,.7,true);
  updateAimCurve(world,preview);
  assert.equal(world.aimCurveDots.visible,true);assert.ok(world.aimCurveDots.count>=5);
  updateAimCurve(world,null);assert.equal(world.aimCurveDots.visible,false);assert.equal(world.aimCurveDots.count,0);
  updateBall(world,{x:600,y:340,z:12,vx:400,vy:60,vz:80,spin:-.45,finesse:true,owner:null},1/60,false,0);
  assert.equal(world.ballTrail.visible,true);assert.ok(world.ballTrail.count>0);
  updateBall(world,{x:600,y:340,z:0,vx:0,vy:0,vz:0,spin:0,owner:9},1/60,false,0);
  assert.equal(world.ballTrail.visible,false);
  sprayTurf(world,500,340,8,1,0);updateTurfSpray(world,.05);
  assert.equal(world.turfSpray.visible,true);assert.equal(world.turfSpray.count,8);
  for(let i=0;i<20;i++)updateTurfSpray(world,.05);
  assert.equal(world.turfSpray.visible,false);assert.equal(world.turfSpray.count,0);
});
