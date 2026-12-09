// Check the fallback geometry, which must match the GPU billboard projection.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const {myneGraphSpace} = vm.runInNewContext(
  fs.readFileSync(require.resolve('../assets/graph-space.js'),'utf8')+';({myneGraphSpace})');
const nodes = Array.from({length:6},(_,index)=>({index,width:150+index*15,height:56}));
const layers = [[nodes[0],nodes[1]],[nodes[2],nodes[3],nodes[4]],[nodes[5]]];
const sections = new Map([['first',{members:nodes.slice(0,3)}],['second',{members:nodes.slice(3)}]]);
const edges = [[0,2],[1,2],[2,3],[3,2],[2,5],[3,5],[4,5]].map(([from,to],index)=>({from,to,index}));
const scene = myneGraphSpace(nodes,layers,sections,edges);
function snapshot(){
  scene.projectNodes();
  return nodes.map(n=>[n.x,n.y,n.spaceScale]);
}
scene.chooseAngle(1.6);
const initial=snapshot(), world=scene.controls.slice();
for(const [yaw,pitch] of [[0,0],[.6,.3],[Math.PI/2,-.2],[Math.PI,1.4]]){
  scene.turn(yaw,pitch);snapshot();
  for(const edge of edges){
    const c=new Float32Array(8);
    scene.projectEdge(edge,c,0);
    assert(c.every(Number.isFinite));
    for(const [id,k,j] of [[edge.from,0,2],[edge.to,6,4]]){
      const n=nodes[id], dx=c[k]-n.x,dy=c[k+1]-n.y;
      const boundary=Math.max(Math.abs(dx)/(n.width/2),Math.abs(dy)/28);
      assert(Math.abs(boundary-n.spaceScale)<.0001,'curve ends on the projected label border');
      assert(dx*(c[j]-c[k])+dy*(c[j+1]-c[k+1])>0,'control handle is outside the label');
    }
  }
}
assert.notDeepEqual(snapshot(),initial);
scene.chooseAngle(1.6);
assert.deepEqual(snapshot(),initial);
assert.deepEqual(scene.controls,world);
