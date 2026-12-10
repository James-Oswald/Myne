// World coordinates for the 3D layout. The GPU and SVG fallback use the same
// camera basis, cubic controls, and intersections with the upright node labels.
function myneGraphSpace(nodes, layers, sections, edges, grouped=null) {
  const xyz = new Float32Array(nodes.length * 3);
  const controls = new Float32Array(edges.length * 16);
  const sectionOf = new Int32Array(nodes.length);
  let group = 0;
  for (const {members} of sections.values()) {
    for (const n of members) sectionOf[n.index] = group;
    group++;
  }
  let radius = 200;
  const sectionGap = Math.min(460, 4500 / Math.max(1, group - 1));
  if(grouped){
    for(const n of nodes){
      const p=grouped.points[n.index];
      xyz.set([p.x-grouped.width/2,p.y-grouped.height/2,p.z],3*n.index);
    }
    for(const p of grouped.panels){
      for(const x of [p.x,p.x+p.width])for(const y of [p.y,p.y+p.height]){
        radius=Math.max(radius,Math.hypot(x-grouped.width/2,y-grouped.height/2,p.z));
      }
    }
  }else{
    for (let rank = 0; rank < layers.length; rank++) {
      const layer = layers[rank];
      layer.forEach((n, i) => {
        const x = (rank - (layers.length - 1) / 2) * 345;
        const y = (i - (layer.length - 1) / 2) * 168;
        // Stagger successive nodes even in a single-section document.
        const z = (sectionOf[n.index] - (group - 1) / 2) * sectionGap
          + (((i + 2 * rank) % 5) - 2) * 105;
        xyz.set([x, y, z], n.index * 3);
        radius = Math.max(radius, Math.hypot(x, y, z));
      });
    }
  }
  const outgoing = nodes.map(() => []), incoming = nodes.map(() => []);
  for (const e of edges) { outgoing[e.from].push(e); incoming[e.to].push(e); }
  // Fan the two ends independently. Opposite edges in a cycle also get
  // different control points, so their arrows can be inspected separately.
  for (const [lists, peer, offset, sign] of [[outgoing,'to',4,1],[incoming,'from',8,-1]]) {
    lists.forEach((links, id) => {
      links.sort((a,b) => xyz[3*a[peer]+2]-xyz[3*b[peer]+2] || xyz[3*a[peer]+1]-xyz[3*b[peer]+1]);
      const [x,y,z] = xyz.subarray(3*id,3*id+3);
      links.forEach((e,i) => {
        const k = e.index * 16, j = 3 * e[peer];
        const lane = links.length === 1 ? 0 : 2*i/(links.length-1)-1;
        const spread = Math.min(420, 45 * links.length);
        controls.set([x,y,z,nodes[id].width/2],k+(sign===1?0:12));
        controls.set([x + (xyz[j]-x)*.36 + (xyz[j]===x?sign*120:0),
          y+(xyz[j+1]-y)*.16 + lane*spread*.28,
          z+(xyz[j+2]-z)*.20 + lane*spread + sign*65, 0], k+offset);
      });
    });
  }

  const distance = 3*(radius+640), camera = new Float32Array(9);
  let yaw = 0, pitch = 0;
  function turn(horizontal, vertical) {
    yaw = horizontal; pitch = Math.max(-1.48,Math.min(1.48,vertical));
    const c=Math.cos(yaw),s=Math.sin(yaw),v=Math.cos(pitch),u=Math.sin(pitch);
    camera.set([c,0,s, s*u,v,-c*u, -s*v,u,c*v]);
  }
  function project(data,k,out,j) {
    const x=data[k], y=data[k+1], z=data[k+2];
    const depth=camera[6]*x+camera[7]*y+camera[8]*z;
    const scale=distance/(distance-depth);
    out[j]=(camera[0]*x+camera[2]*z)*scale;
    out[j+1]=(camera[3]*x+camera[4]*y+camera[5]*z)*scale;
    out[j+2]=scale;
  }
  const points = new Float32Array(12);
  function projectSectionPoint(x,y,z){
    project([x-grouped.width/2,y-grouped.height/2,z],0,points,0);
    return [points[0],points[1],points[2]];
  }
  function projectNodes() {
    for(const n of nodes) {
      project(xyz,3*n.index,points,0);
      n.x=points[0];n.y=points[1];n.spaceScale=points[2];
    }
  }
  function projectEdge(e,out,k) {
    const offset=16*e.index;
    for(let i=0;i<4;i++)project(controls,offset+4*i,points,3*i);
    for(const [p,q,w] of [[0,3,0],[9,6,12]]){
      const dx=points[q]-points[p],dy=points[q+1]-points[p+1];
      const t=points[p+2]/Math.max(Math.abs(dx)/controls[offset+w+3],Math.abs(dy)/28,1e-6);
      points[p]+=t*dx;points[p+1]+=t*dy;
      // At nearly edge-on angles the handle can project inside the label.
      // Keep it outside so the arrow still enters the destination border.
      if(t>=1){points[q]=points[p]+dx;points[q+1]=points[p+1]+dy;}
    }
    for(let i=0;i<4;i++){out[k+2*i]=points[3*i];out[k+2*i+1]=points[3*i+1];}
  }
  // Prefer angles where similarly directed edges do not occupy the same
  // screen space. Sample only for this score; rendering always uses all edges.
  function chooseAngle(aspect) {
    // Open the section planes nearly face-on so their layers and titles stay
    // legible. The user can orbit farther to inspect links between planes.
    if(grouped){turn(.28,-.22);return;}
    let best=Infinity, bestYaw=.55, bestPitch=.35;
    const bins=new Uint16Array(80*80*8);
    for(const y of [.42,-.48,.82,-.88,1.12])for(const p of [.32,-.42,.65]){
      turn(y,p);projectNodes();bins.fill(0);
      let x0=Infinity,x1=-Infinity,y0=Infinity,y1=-Infinity;
      for(const n of nodes){x0=Math.min(x0,n.x);x1=Math.max(x1,n.x);y0=Math.min(y0,n.y);y1=Math.max(y1,n.y);}
      const w=78*Math.min(1,aspect),h=78*Math.min(1,1/aspect);
      const unit=Math.min(w/Math.max(1,x1-x0),h/Math.max(1,y1-y0));
      let score=0;
      for(let i=0;i<edges.length;i+=Math.max(1,Math.ceil(edges.length/1200))){
        const a=nodes[edges[i].from],b=nodes[edges[i].to];
        const dx=b.x-a.x,dy=b.y-a.y;
        const angle=(Math.round(Math.atan2(dy,dx)*8/Math.PI)+16)%8;
        for(let step=1;step<=12;step++){
          const col=Math.floor((a.x+dx*step/13-x0)*unit);
          const row=Math.floor((a.y+dy*step/13-y0)*unit);
          score+=bins[(row*80+col)*8+angle]++;
        }
      }
      if(score<best){best=score;bestYaw=y;bestPitch=p;}
    }
    turn(bestYaw,bestPitch);
  }
  return {controls,camera,distance,radius:radius+640,turn,chooseAngle,projectNodes,projectEdge,projectSectionPoint,
    get yaw(){return yaw;},get pitch(){return pitch;}};
}
