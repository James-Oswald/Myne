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

// A chain that leaves a section and returns must not set its local ranks.
// Nodes 1 and 2 do form a local cycle; node 3 has only external prerequisites.
const api=vm.runInNewContext(fs.readFileSync(require.resolve('../assets/graph-layers.js'),'utf8')+
  ';({myneSectionLayers,myneSectionLayout})');
const groups=new Map([['A',{title:'A',members:nodes.slice(0,4)}],['B',{title:'B',members:nodes.slice(4)}]]);
const links=[[0,1],[1,2],[2,1],[2,4],[4,5],[5,3]].map(([from,to],index)=>({from,to,index}));
const parts=api.myneSectionLayers(groups,links);
for(const direction of ['lr','tb']){
  const plan=api.myneSectionLayout(parts,direction);
  assert.deepEqual(Array.from(plan.points,p=>p.rank),[0,1,1,0,0,1]);
  const axis=direction==='lr'?'x':'y';
  assert(plan.points[0][axis]<plan.points[1][axis]);
  assert.equal(plan.points[0][axis],plan.points[3][axis]);
  for(const [i,pt] of plan.points.entries()){
    const panel=plan.panels[pt.section];
    assert(pt.x-nodes[i].width/2>=panel.x && pt.x+nodes[i].width/2<=panel.x+panel.width);
    assert(pt.y-28>=panel.y && pt.y+28<=panel.y+panel.height);
  }
  const s=myneGraphSpace(nodes,layers,groups,links,plan);
  const cross=links[3].index*16;
  assert.equal(s.controls[2],s.controls[14]); // within section: same plane
  assert.notEqual(s.controls[cross+2],s.controls[cross+14]); // across sections
  s.turn(.6,.3);s.projectNodes();
  for(const n of nodes){
    const pt=plan.points[n.index],q=s.projectSectionPoint(pt.x,pt.y,pt.z);
    assert(Math.abs(q[0]-n.x)<.001&&Math.abs(q[1]-n.y)<.001);
  }
}
