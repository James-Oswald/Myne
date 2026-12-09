// Render every cubic and every arrowhead from the same control points as SVG.
// Control points stay on the GPU across camera moves. Both passes are instanced.
window.myneGraphEdges = function(svg, curves, onLoss) {
  const canvas=document.createElement('canvas');
  const gl=canvas.getContext('webgl2',{alpha:true,antialias:true,depth:false,stencil:false});
  if(!gl)return null;
  const vert=`#version 300 es
    layout(location=0) in vec4 ab;
    layout(location=1) in vec4 cd;
    uniform vec2 viewport, origin;
    uniform float scale, widthPx, arrowPx;
    uniform int arrow, segments;
    void main() {
      float t=arrow==1?1.:float(gl_VertexID/2)/float(segments), u=1.-t;
      vec2 a=ab.xy,b=ab.zw,c=cd.xy,d=cd.zw;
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
    uniform vec4 color;
    out vec4 pixel;
    void main(){pixel=vec4(color.rgb*color.a,color.a);}`;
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
  for(const key of ['viewport','origin','scale','widthPx','arrowPx','arrow','segments','color'])
    uniforms[key]=gl.getUniformLocation(program,key);
  const buffer=gl.createBuffer();
  gl.bindBuffer(gl.ARRAY_BUFFER,buffer);
  gl.bufferData(gl.ARRAY_BUFFER,curves.byteLength,gl.DYNAMIC_DRAW);
  if(gl.getError()!==gl.NO_ERROR){gl.deleteBuffer(buffer);gl.deleteProgram(program);return null;}
  for(let loc=0;loc<2;loc++){
    gl.enableVertexAttribArray(loc);gl.vertexAttribPointer(loc,4,gl.FLOAT,false,32,loc*16);
    gl.vertexAttribDivisor(loc,1);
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
  canvas.addEventListener('webglcontextlost',()=>{
    lost=true;cancelAnimationFrame(frame);theme.disconnect();
    svg.insertBefore(pane,svg.querySelector('.dependency-edges'));
    canvas.remove();back.remove();probe.remove();onLoss();
  });
  return {
    schedule,
    upload(changed){
      if(!changed){gl.bufferSubData(gl.ARRAY_BUFFER,0,curves);style();}
      else for(const edge of changed)gl.bufferSubData(gl.ARRAY_BUFFER,edge.index*32,curves,edge.index*8,8);
      schedule();
    }
  };
};
