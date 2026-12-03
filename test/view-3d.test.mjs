import test from 'node:test';
import assert from 'node:assert/strict';
import * as THREE from 'three';
import {createWorld,createPlayerModel,updatePlayerModel,updateBall,updateCrowd,fitWideCamera,followFrame} from '../src/view-3d.js';
import {W,H} from '../public/engine.js';

test('3D world has 22 articulated players, two goals and a grounded ball',()=>{
  const world=createWorld();assert.equal(world.players.size,22);
  assert.ok(world.scene.getObjectByName('goal-left'));assert.ok(world.scene.getObjectByName('goal-right'));
  assert.equal(world.ball.name,'match-ball');assert.ok(world.ball.position.y>0);world.ball.geometry.computeBoundingSphere();assert.ok(world.ball.geometry.boundingSphere.radius<=.31);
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
  assert.ok(Math.abs(world.ball.position.y-.31)<1e-6);
  assert.equal(world.ballShadow.position.y,.06);
  const groundScale=world.ballShadow.scale.x,groundOpacity=world.ballShadow.material.opacity;
  updateBall(world,{x:W/2+50,y:H/2-30,vx:0,vy:0,z:20});
  assert.equal(world.ball.position.x,5);assert.equal(world.ball.position.z,-3);
  assert.ok(Math.abs(world.ball.position.y-2.31)<1e-6);
  assert.equal(world.ballShadow.position.x,5);assert.equal(world.ballShadow.position.z,-3);assert.equal(world.ballShadow.position.y,.06);
  assert.ok(world.ballShadow.scale.x<groundScale);
  assert.ok(world.ballShadow.material.opacity<groundOpacity);
  const midScale=world.ballShadow.scale.x,midOpacity=world.ballShadow.material.opacity;
  updateBall(world,{x:W/2+50,y:H/2-30,vx:0,vy:0,z:50});
  assert.ok(Math.abs(world.ball.position.y-5.31)<1e-6);
  assert.ok(world.ballShadow.scale.x<midScale&&world.ballShadow.material.opacity<midOpacity);
  updateBall(world,{x:W/2,y:H/2,vx:0,vy:0});
  assert.ok(Math.abs(world.ball.position.y-.31)<1e-6);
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
  const hudRoots=new Set([world.selected,world.opponent,world.receiver,world.energy,world.charge,world.aim,world.ball,world.ballShadow]);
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
