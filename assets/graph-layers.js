// Rank either the whole graph or a section's induced subgraph. Local working
// indices keep a cycle or a long prerequisite chain in another section from
// influencing the ranks here.
function myneDependencyLayers(members, edges) {
  const count=members.length;
  if(!count)return [];
  const nodes=members.map((member,index)=>({member,index}));
  const local=new Map(nodes.map(n=>[n.member.index,n.index]));
  const outgoing=nodes.map(()=>[]),incoming=nodes.map(()=>[]);
  for(const e of edges){
    const from=local.get(e.from),to=local.get(e.to);
    outgoing[from].push(to);incoming[to].push(from);
  }
  // Tarjan SCCs condense accidental cycles into single DAG layers.
  let nextIndex=0;
  const indices=Array(count).fill(-1),low=Array(count).fill(0),stack=[],onStack=Array(count).fill(false),components=[];
  const visit=v=>{
    indices[v]=low[v]=nextIndex++;stack.push(v);onStack[v]=true;
    for(const w of outgoing[v]){
      if(indices[w]===-1){visit(w);low[v]=Math.min(low[v],low[w]);}
      else if(onStack[w])low[v]=Math.min(low[v],indices[w]);
    }
    if(low[v]===indices[v]){
      const component=[];let w;
      do{w=stack.pop();onStack[w]=false;component.push(w);}while(w!==v);
      components.push(component);
    }
  };
  for(let i=0;i<count;i++)if(indices[i]===-1)visit(i);
  const componentOf=Array(count);
  components.forEach((component,id)=>component.forEach(node=>componentOf[node]=id));
  const dag=components.map(()=>new Set()),degree=components.map(()=>0);
  for(let i=0;i<count;i++)for(const to of outgoing[i]){
    const a=componentOf[i],b=componentOf[to];
    if(a!==b&&!dag[a].has(b)){dag[a].add(b);degree[b]++;}
  }
  const queue=[];
  degree.forEach((n,i)=>{if(!n)queue.push(i);});
  const rank=Array(components.length).fill(0);
  for(let q=0;q<queue.length;q++){
    const c=queue[q];
    for(const d of dag[c]){rank[d]=Math.max(rank[d],rank[c]+1);if(--degree[d]===0)queue.push(d);}
  }
  nodes.forEach(node=>node.rank=rank[componentOf[node.index]]);
  const layers=[];
  for(const node of nodes)(layers[node.rank]||(layers[node.rank]=[])).push(node);
  for(const layer of layers)layer.sort((a,b)=>a.index-b.index);
  const orderNodes=()=>layers.forEach(layer=>layer.forEach((node,index)=>node.order=index));
  orderNodes();
  // Sugiyama-style alternating barycenter sweeps reduce edge crossings.
  for(let sweep=0;sweep<6;sweep++){
    const forward=sweep%2===0;
    const start=forward?1:layers.length-2,end=forward?layers.length:-1,step=forward?1:-1;
    for(let r=start;r!==end;r+=step){
      const adjacent=forward?r-1:r+1;
      const neighbors=forward?incoming:outgoing;
      for(const node of layers[r]){
        let sum=0,n=0;
        for(const i of neighbors[node.index])if(nodes[i].rank===adjacent){sum+=nodes[i].order;n++;}
        node.bary=n?sum/n:node.order;
      }
      layers[r].sort((a,b)=>a.bary-b.bary||a.index-b.index);
      layers[r].forEach((node,i)=>{node.order=i;});
    }
  }
  return layers.map(layer=>layer.map(n=>n.member));
}

function myneSectionLayers(sections,edges){
  const parts=Array.from(sections.values(),s=>({title:s.title,members:s.members,edges:[]}));
  const owner=[];
  for(const p of parts)for(const n of p.members)owner[n.index]=p;
  for(const e of edges)if(owner[e.from]===owner[e.to])owner[e.from].edges.push(e);
  return parts.map(p=>({title:p.title,layers:myneDependencyLayers(p.members,p.edges)}));
}

// Each rank gets a column (or row) just large enough for its labels. The two
// sides of the outline follow the changing breadth of successive ranks.
function myneSectionLayout(parts,direction,aspect=1.6){
  const horizontal=direction==='lr', points=[];
  const panels=parts.map(({title,layers},section)=>{
    const strips=[],positions=[];
    let advance=0,breadth=0;
    for(const [rank,layer] of layers.entries()){
      const thickness=Math.max(...layer.map(n=>horizontal?n.width:n.height));
      const sizes=layer.map(n=>horizontal?n.height:n.width);
      const span=sizes.reduce((sum,w)=>sum+w,0)+48*(layer.length-1);
      const axis=advance+thickness/2;
      let cross=-span/2;
      layer.forEach((n,i)=>{
        const center=cross+sizes[i]/2;
        positions.push({id:n.index,rank,order:i,section,x:horizontal?axis:center,y:horizontal?center:axis});
        cross+=sizes[i]+48;
      });
      strips.push({start:advance-24,end:advance+thickness+24,half:span/2+24});
      advance+=thickness+100;breadth=Math.max(breadth,span);
    }
    advance-=100;
    const outline=[];
    for(const s of strips)outline.push([s.start,-s.half],[s.end,-s.half]);
    for(const s of [...strips].reverse())outline.push([s.end,s.half],[s.start,s.half]);
    const dx=24+(horizontal?0:breadth/2),dy=104+(horizontal?breadth/2:0);
    for(const p of positions){p.x+=dx;p.y+=dy;}
    return {title,positions,outline:outline.map(([a,b])=>[(horizontal?a:b)+dx,(horizontal?b:a)+dy]),
      width:Math.max(230,(horizontal?advance:breadth)+48),height:(horizontal?breadth:advance)+128};
  });
  // Shelf packing in document order. Choose a wrap width that makes good
  // use of the graph viewport without stretching any section.
  const gap=150, widest=Math.max(...panels.map(p=>p.width));
  const ideal=Math.sqrt(panels.reduce((sum,p)=>sum+(p.width+gap)*(p.height+gap),0)*aspect);
  let target=widest,best=Infinity;
  for(const factor of [.8,1,1.25,1.5,2]){
    const limit=Math.max(widest,ideal*factor);
    let x=0,y=0,row=0,w=0;
    for(const p of panels){
      if(x&&x+p.width>limit){x=0;y+=row+gap;row=0;}
      w=Math.max(w,x+p.width);x+=p.width+gap;row=Math.max(row,p.height);
    }
    const size=Math.max(w/aspect,y+row);
    if(size<best){best=size;target=limit;}
  }
  let x=0,y=0,row=0,width=0;
  panels.forEach((p,i)=>{
    if(x && x+p.width>target){x=0;y+=row+gap;row=0;}
    p.x=x;p.y=y;p.z=(i-(panels.length-1)/2)*Math.min(600,4500/Math.max(1,panels.length-1));
    for(const point of p.positions){
      point.x+=x;point.y+=y;point.z=p.z;points[point.id]=point;
    }
    p.outline=p.outline.map(([a,b])=>[a+x,b+y]);
    width=Math.max(width,x+p.width);x+=p.width+gap;row=Math.max(row,p.height);
  });
  return {panels,points,width,height:y+row};
}
