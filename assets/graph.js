// Render every cubic and every arrowhead from the same control points as SVG.
// Control points stay on the GPU across camera moves. Both passes are instanced.
window.myneGraphEdges = function(svg, curves, onLoss, crossSections) {
  const canvas=document.createElement('canvas');
  const gl=canvas.getContext('webgl2',{alpha:true,antialias:true,depth:false,stencil:false});
  if(!gl)return null;
  const vert=`#version 300 es
    layout(location=0) in vec4 ab;
    layout(location=1) in vec4 cd;
    layout(location=2) in vec4 ctrl2;
    layout(location=3) in vec4 target;
    layout(location=4) in float crossSection;
    flat out mediump float externalEdge;
    uniform vec3 rightAxis, downAxis, nearAxis;
    uniform float distance3d;
    uniform int spatial;
    uniform vec2 viewport, origin;
    uniform float scale, widthPx, arrowPx;
    uniform int arrow, segments;
    vec3 projectPoint(vec3 p){
      float k=distance3d/(distance3d-dot(p,nearAxis));
      return vec3(dot(p,rightAxis)*k,dot(p,downAxis)*k,k);
    }
    vec2 border(vec3 p,inout vec2 control,float halfWidth){
      vec2 delta=control-p.xy;
      float t=p.z/max(max(abs(delta.x)/halfWidth,abs(delta.y)/28.),1e-6);
      vec2 tip=p.xy+delta*t;
      if(t>=1.)control=tip+delta;
      return tip;
    }
    void main() {
      float t=arrow==1?1.:float(gl_VertexID/2)/float(segments), u=1.-t;
      vec2 a=ab.xy,b=ab.zw,c=cd.xy,d=cd.zw;
      if(spatial==1){
        vec3 src=projectPoint(ab.xyz),dst=projectPoint(target.xyz);
        b=projectPoint(cd.xyz).xy;c=projectPoint(ctrl2.xyz).xy;
        a=border(src,b,ab.w);d=border(dst,c,target.w);
      }
      externalEdge=crossSection;
      vec2 pos=u*u*u*a+3.*u*u*t*b+3.*u*t*t*c+t*t*t*d;
      vec2 dir=u*u*(b-a)+2.*u*t*(c-b)+t*t*(d-c);
      if(length(dir)<0.00001)dir=d-a;
      dir/=max(length(dir),0.00001);
      vec2 normal=vec2(-dir.y,dir.x);
      vec2 px=(pos-origin)*scale;
      if(arrow==1){
        if(gl_VertexID!=0)px+=arrowPx*(-dir+normal*(gl_VertexID==1?.5:-.5));
      }else px+=normal*widthPx*(gl_VertexID%2==0?.5:-.5);
      gl_Position=vec4((px/viewport*2.-1.)*vec2(1.,-1.),0.,1.);
    }`;
  const frag=`#version 300 es
    precision mediump float;
    flat in mediump float externalEdge;
    uniform float crossFade;
    uniform vec4 color;
    out vec4 pixel;
    void main(){pixel=vec4(color.rgb*color.a,color.a)*mix(1.,crossFade,externalEdge);}`;
  const program=gl.createProgram();
  for(const [type,source] of [[gl.VERTEX_SHADER,vert],[gl.FRAGMENT_SHADER,frag]]){
    const shader=gl.createShader(type);
    gl.shaderSource(shader,source);gl.compileShader(shader);
    gl.attachShader(program,shader);gl.deleteShader(shader);
  }
  gl.linkProgram(program);
  if(!gl.getProgramParameter(program,gl.LINK_STATUS)){gl.deleteProgram(program);return null;}
  gl.useProgram(program);
  const uniforms={};
  for(const key of ['viewport','origin','scale','widthPx','arrowPx','arrow','segments','color','crossFade','spatial','distance3d','rightAxis','downAxis','nearAxis'])
    uniforms[key]=gl.getUniformLocation(program,key);
  const flat=gl.createVertexArray();
  gl.bindVertexArray(flat);
  const buffer=gl.createBuffer();
  gl.bindBuffer(gl.ARRAY_BUFFER,buffer);
  gl.bufferData(gl.ARRAY_BUFFER,curves.byteLength,gl.DYNAMIC_DRAW);
  if(gl.getError()!==gl.NO_ERROR){gl.deleteBuffer(buffer);gl.deleteProgram(program);return null;}
  for(let loc=0;loc<2;loc++){
    gl.enableVertexAttribArray(loc);gl.vertexAttribPointer(loc,4,gl.FLOAT,false,32,loc*16);
    gl.vertexAttribDivisor(loc,1);
  }
  const groups=gl.createBuffer();
  gl.bindBuffer(gl.ARRAY_BUFFER,groups);gl.bufferData(gl.ARRAY_BUFFER,crossSections,gl.STATIC_DRAW);
  function bindGroups(){
    gl.bindBuffer(gl.ARRAY_BUFFER,groups);
    gl.enableVertexAttribArray(4);gl.vertexAttribPointer(4,1,gl.UNSIGNED_BYTE,false,1,0);gl.vertexAttribDivisor(4,1);
  }
  bindGroups();
  let scene=null, spatialArray=null, spatialBuffer=null;
  function setSpace(next){
    if(next===scene)return;
    scene=next;
    if(spatialArray){gl.deleteVertexArray(spatialArray);gl.deleteBuffer(spatialBuffer);spatialArray=null;}
    if(!scene)return;
    spatialArray=gl.createVertexArray();spatialBuffer=gl.createBuffer();
    gl.bindVertexArray(spatialArray);gl.bindBuffer(gl.ARRAY_BUFFER,spatialBuffer);
    gl.bufferData(gl.ARRAY_BUFFER,scene.controls,gl.STATIC_DRAW);
    if(gl.getError()!==gl.NO_ERROR){fallback();return;}
    for(let loc=0;loc<4;loc++){
      gl.enableVertexAttribArray(loc);gl.vertexAttribPointer(loc,4,gl.FLOAT,false,64,loc*16);
      gl.vertexAttribDivisor(loc,1);
    }
    bindGroups();
  }
  gl.enable(gl.BLEND);gl.blendFunc(gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
  canvas.className='dependency-gpu';canvas.setAttribute('aria-hidden','true');
  const back=document.createElementNS(svg.namespaceURI,'svg');
  back.setAttribute('class','dependency-backdrop');back.setAttribute('aria-hidden','true');
  const pane=svg.querySelector('.dependency-panel-layer');
  svg.before(back,canvas);back.append(pane);
  svg.dataset.renderer='webgl2';

  // Read the actual stylesheet, including user themes, without a visible path.
  const probe=document.createElementNS(svg.namespaceURI,'path');
  probe.setAttribute('class','dependency-edge');svg.querySelector('defs').append(probe);
  const sampler=document.createElement('canvas').getContext('2d');
  function rgba(color,opacity) {
    sampler.clearRect(0,0,1,1);sampler.fillStyle=color;sampler.fillRect(0,0,1,1);
    const [r,g,b,a]=sampler.getImageData(0,0,1,1).data;
    return [r/255,g/255,b/255,opacity*a/255];
  }
  let lineColor,arrowColor,lineWidth;
  function style() {
    const line=getComputedStyle(probe);
    lineWidth=parseFloat(line.strokeWidth);
    gl.uniform1f(uniforms.crossFade,Number(line.getPropertyValue('--cross-fade').trim()||1));
    lineColor=rgba(line.stroke,Number(line.opacity)*Number(line.strokeOpacity));
    // The SVG marker is part of the edge and inherits its overall opacity.
    arrowColor=rgba(getComputedStyle(svg.querySelector('.dependency-arrow')).fill,Number(line.opacity));
  }
  style();
  let frame=0, lost=false;
  function draw() {
    frame=0;
    const w=svg.clientWidth,h=svg.clientHeight,v=svg.viewBox.baseVal;
    if(lost||!w||!h||!v.width||!v.height)return;
    const ratio=window.devicePixelRatio||1;
    const dw=Math.round(w*ratio),dh=Math.round(h*ratio);
    if(canvas.width!==dw)canvas.width=dw;
    if(canvas.height!==dh)canvas.height=dh;
    gl.viewport(0,0,gl.drawingBufferWidth,gl.drawingBufferHeight);
    gl.clear(gl.COLOR_BUFFER_BIT);
    const scale=Math.min(w/v.width,h/v.height);
    gl.bindVertexArray(scene?spatialArray:flat);
    gl.uniform1i(uniforms.spatial,scene?1:0);
    if(scene){
      const c=scene.camera;
      gl.uniform3f(uniforms.rightAxis,c[0],c[1],c[2]);
      gl.uniform3f(uniforms.downAxis,c[3],c[4],c[5]);
      gl.uniform3f(uniforms.nearAxis,c[6],c[7],c[8]);
      gl.uniform1f(uniforms.distance3d,scene.distance);
    }
    gl.uniform2f(uniforms.origin,v.x-(w/scale-v.width)/2,v.y-(h/scale-v.height)/2);
    gl.uniform2f(uniforms.viewport,w,h);gl.uniform1f(uniforms.scale,scale);
    gl.uniform1f(uniforms.widthPx,lineWidth);gl.uniform1f(uniforms.arrowPx,9);
    // Increase curve resolution as the user zooms in.
    const segments=Math.max(24,Math.min(192,Math.ceil(48*Math.sqrt(scale))));
    gl.uniform1i(uniforms.segments,segments);
    gl.uniform1i(uniforms.arrow,0);gl.uniform4fv(uniforms.color,lineColor);
    gl.drawArraysInstanced(gl.TRIANGLE_STRIP,0,(segments+1)*2,curves.length/8);
    gl.uniform1i(uniforms.arrow,1);gl.uniform4fv(uniforms.color,arrowColor);
    gl.drawArraysInstanced(gl.TRIANGLES,0,3,curves.length/8);
  }
  function schedule(){
    back.setAttribute('viewBox',svg.getAttribute('viewBox'));
    if(!frame&&!lost)frame=requestAnimationFrame(draw);
  }
  const theme=new MutationObserver(()=>{style();schedule();});
  theme.observe(document.documentElement,{attributes:true,attributeFilter:['data-theme','class','style']});
  function fallback(){
    if(lost)return;
    lost=true;cancelAnimationFrame(frame);theme.disconnect();
    svg.insertBefore(pane,svg.querySelector('.dependency-edges'));
    canvas.remove();back.remove();probe.remove();onLoss();
  }
  canvas.addEventListener('webglcontextlost',fallback);
  return {
    setSpace,style,schedule,
    drawNow(){cancelAnimationFrame(frame);draw();},
    upload(changed){
      gl.bindBuffer(gl.ARRAY_BUFFER,buffer);
      if(!changed){gl.bufferSubData(gl.ARRAY_BUFFER,0,curves);style();}
      else for(const edge of changed)gl.bufferSubData(gl.ARRAY_BUFFER,edge.index*32,curves,edge.index*8,8);
      schedule();
    }
  };
};
