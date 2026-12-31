document.addEventListener('DOMContentLoaded',()=>{
  const mathOptions={delimiters:[{left:'$$',right:'$$',display:true},{left:'\\[',right:'\\]',display:true},{left:'$',right:'$',display:false},{left:'\\(',right:'\\)',display:false}],throwOnError:false};
  const hasHints=document.querySelector('.lean-hint')||document.querySelector('[data-lean-goal-hints]');
  let mathHints;
  const dependencyGraph=document.querySelector('.dependency-graph');
  const mac=/Mac|iPhone|iPad|iPod/i.test(globalThis.navigator?.userAgentData?.platform||globalThis.navigator?.platform);
  const modified=event=>mac?event.metaKey:event.ctrlKey;
  const opensDefinition=event=>!event.defaultPrevented&&!event.shiftKey&&!event.altKey&&
    (event.type==='keydown'||event.button===0)&&(event.type==='dblclick'||modified(event));
  const shortcutLabel=mac?'Command-click':'Ctrl-click';
  // Lean emits children before parents. Walk backwards to give each piece
  // of text its innermost hint and the range of the whole selected term.
  const renderTerms=(container,text,hints)=>{
    if(!hints){
      container.textContent=text;
      return;
    }
    const data=hints.split(' ').map(Number);
    const ranges=[], pieces=[];
    let pos=text.length;
    const emit=start=>{
      if(start>=pos)return;
      const piece=text.slice(start,pos);
      pos=start;
      const range=ranges.at(-1);
      const value=range&&piece.trim()&&document.getElementById('lean-value-'+data[0]+'-'+range.id);
      if(!value){
        pieces.push(piece);
        return;
      }
      const span=document.createElement('span');
      span.className='lean-hint';
      span.tabIndex=0;
      span.textContent=piece;
      Object.assign(span.dataset,value.dataset);
      span.dataset.leanRange=range.start+' '+range.end;
      pieces.push(span);
    };
    for(let i=data.length-3;i>0;i-=3){
      const start=data[i],end=data[i+1];
      if(end>text.length||start>=end)continue; // A field may end in an ellipsis.
      while(ranges.length&&ranges.at(-1).start>=end){
        emit(ranges.at(-1).start);
        ranges.pop();
      }
      emit(end);
      ranges.push({start,end,id:data[i+2]});
    }
    while(ranges.length){
      emit(ranges.at(-1).start);
      ranges.pop();
    }
    emit(0);
    for(let i=pieces.length-1;i>=0;i--)container.append(pieces[i]);
  };
  let dismissWithin=()=>{};
  if(document.querySelector('.lean-step')){
    let stateId=0;
    document.addEventListener('click',event=>{
      const step=event.target.closest?.('.lean-step');
      if(!step)return;
      // Keep comments and same-line tactics together. Only the selected
      // step on this line changes, so other lines can stay open for comparison.
      let end=step;
      while(end.nextSibling&&!end.nextSibling.classList?.contains('lean-state')&&
            !end.nextSibling.textContent.includes('\n'))end=end.nextSibling;
      const previous=end.nextSibling;
      if(previous?.classList?.contains('lean-state')){
        const owner=previous.step;
        owner.setAttribute('aria-expanded','false');
        owner.removeAttribute('aria-controls');
        owner.title='Show proof state';
        dismissWithin(previous);
        previous.remove();
        if(owner===step)return;
      }
      const state=document.createElement('span');
      state.className='lean-state';
      state.id='lean-state-'+(++stateId);
      state.step=step;
      const goals=document.createElement('span');
      renderTerms(goals,step.dataset.leanGoals,step.dataset.leanGoalHints);
      state.append(goals);
      end.after(state);
      step.setAttribute('aria-controls',state.id);
      step.setAttribute('aria-expanded','true');
      step.title='Hide proof state';
    });
  }
  if(hasHints||dependencyGraph){
    const updateModifier=event=>{
      document.documentElement.classList.toggle('lean-modifier',modified(event));
    };
    document.addEventListener('keydown',updateModifier);
    document.addEventListener('keyup',updateModifier);
    document.addEventListener('pointerover',updateModifier);
    window.addEventListener('blur',()=>document.documentElement.classList.remove('lean-modifier'));
  }
  if(hasHints){
    const stack=[];
    let timer, restoring=false;
    const hint=el=>el instanceof Element?el.closest('.lean-hint,.lean-math-hint'):null;
    const depthOf=el=>stack.findIndex(entry=>entry.box.contains(el))+1;
    const makeBox=depth=>{
      const box=document.createElement('div');
      box.id='myne-lean-tooltip'+(depth?'-'+depth:'');
      box.className='lean-tooltip';
      box.setAttribute('role','tooltip');
      box.hidden=true;
      document.body.append(box);
      return box;
    };
    const root=makeBox(0);
    // Source terms use byte ranges and printed terms use DOM string offsets.
    // Siblings within one field always share the same coordinate system.
    const underline=target=>{
      const math=mathHints?.get(target);
      if(math){
        const lines=myneUnderlineMath(math);
        return ()=>lines.forEach(line=>line.remove());
      }
      const [start,end]=target.dataset.leanRange.split(' ').map(Number);
      const inside=el=>{
        if(el?.classList.contains('lean-step'))return true;
        if(!el?.dataset.leanRange)return false;
        const [a,b]=el.dataset.leanRange.split(' ').map(Number);
        return start<=a&&b<=end;
      };
      let first=target, last=target;
      while(inside(first.previousElementSibling))first=first.previousElementSibling;
      while(inside(last.nextElementSibling))last=last.nextElementSibling;
      if(window.CSS?.highlights&&window.Highlight){
        const range=document.createRange();
        range.setStartBefore(first);
        range.setEndAfter(last);
        const highlights=CSS.highlights;
        if(!highlights.has('myne-term'))highlights.set('myne-term',new Highlight());
        const terms=highlights.get('myne-term');
        terms.add(range);
        return ()=>terms.delete(range);
      }
      const marked=[];
      for(let el=first;el;el=el.nextElementSibling){
        marked.push(el);
        el.classList.add('lean-active');
        if(el===last)break;
      }
      return ()=>marked.forEach(el=>el.classList.remove('lean-active'));
    };
    const closeTo=depth=>{
      clearTimeout(timer);
      while(stack.length>depth){
        const {target,box,clear}=stack.pop();
        clear();
        target.removeAttribute('aria-describedby');
        if(box===root)box.hidden=true;
        else box.remove();
      }
    };
    dismissWithin=element=>{
      if(stack.length&&element.contains(stack[0].target))closeTo(0);
    };
    const place=()=>{
      const edge=8;
      let top=Infinity,bottom=0;
      for(const [i,{target,box}] of stack.entries()){
        const anchor=target.getBoundingClientRect();
        if(anchor.bottom<0||anchor.top>window.innerHeight||!target.getClientRects().length){
          closeTo(i);
          return;
        }
        // Prefer the outside of the entire open column. On small screens
        // overlap earlier boxes only as needed to keep the trigger visible.
        const width=box.offsetWidth, height=box.offsetHeight;
        const maxX=window.innerWidth-width-edge, maxY=window.innerHeight-height-edge;
        let x=anchor.left, y=anchor.top-height-edge;
        if(y<edge)y=anchor.bottom+edge;
        if(i){
          const parent=stack[i-1].box.getBoundingClientRect();
          const above=parent.top-height-edge, below=parent.bottom+edge;
          if(above>=edge&&parent.top<=top+1)y=above;
          else if(below<=maxY&&parent.bottom>=bottom-1)y=below;
          else if(parent.right+edge<=maxX){x=parent.right+edge;y=anchor.top;}
          else if(parent.left-width-edge>=edge){x=parent.left-width-edge;y=anchor.top;}
        }
        box.style.left=Math.max(edge,Math.min(x,maxX))+'px';
        y=Math.max(edge,Math.min(y,maxY));
        box.style.top=y+'px';
        top=Math.min(top,y);
        bottom=Math.max(bottom,y+height);
      }
    };
    const show=target=>{
      clearTimeout(timer);
      const depth=depthOf(target);
      if(stack[depth]?.target===target)return;
      closeTo(depth);
      const box=depth?makeBox(depth):root;
      stack.push({target,box,clear:underline(target)});
      box.replaceChildren();
      box.scrollTop=0;
      const signature=document.createElement('dl');
      const field=(label,value,hints)=>{
        const title=document.createElement('dt');
        title.textContent=label;
        const text=document.createElement('dd');
        renderTerms(text,value,hints);
        signature.append(title,text);
        return text;
      };
      const data=target.dataset;
      if(data.leanExpr){
        field('Expression',data.leanExpr,data.leanExprHints).className='lean-expression';
      }
      field('Type',data.leanType,data.leanTypeHints);
      box.append(signature);
      const template=data.leanDoc&&document.getElementById(data.leanDoc);
      if(template?.content){
        const doc=document.createElement('div');
        doc.className='lean-hover-doc';
        doc.append(template.content.cloneNode(true));
        box.append(doc);
        if(window.renderMathInElement&&!doc.querySelector('.lean-plain-doc'))renderMathInElement(doc,mathOptions);
      }
      if(data.leanDef){
        const shortcut=document.createElement('div');
        shortcut.className='lean-shortcut';
        shortcut.textContent='Double-click or '+shortcutLabel+' to go to definition';
        box.append(shortcut);
      }
      target.setAttribute('aria-describedby',box.id);
      box.hidden=false;
      place();
    };
    const goToDefinition=event=>{
      if(!opensDefinition(event))return;
      const destination=hint(event.target)?.dataset.leanDef;
      if(!destination)return;
      event.preventDefault();
      if(event.type==='dblclick')window.getSelection()?.removeAllRanges();
      closeTo(0);
      window.location.assign(destination);
    };
    document.addEventListener('click',event=>{
      if(depthOf(event.target)&&event.target.closest('a'))closeTo(0);
      else goToDefinition(event);
    });
    document.addEventListener('dblclick',goToDefinition);
    document.addEventListener('pointerover',event=>{
      const target=hint(event.target);
      const depth=depthOf(event.target);
      if(!depth&&!target)return;
      clearTimeout(timer);
      if(target&&hint(event.relatedTarget)!==target){
        // Cross a sibling or the gap between boxes without replacing
        // the branch before the pointer reaches the next box.
        if(stack[depth]&&stack[depth].target!==target)timer=setTimeout(()=>show(target),130);
        else show(target);
      }
    });
    document.addEventListener('pointerout',event=>{
      if(!stack.length)return;
      const depth=depthOf(event.target);
      const target=hint(event.target);
      if(!depth&&!target)return;
      if(hint(event.relatedTarget)===target&&target)return;
      clearTimeout(timer);
      const next=depthOf(event.relatedTarget);
      if(next>depth)return;
      timer=setTimeout(()=>{
        const focus=document.activeElement;
        const pinned=stack.findIndex(entry=>entry.target===focus)+1;
        closeTo(Math.max(next,pinned,depthOf(focus)));
      },220);
    });
    document.addEventListener('focusin',event=>{
      if(restoring)return;
      const target=hint(event.target);
      if(target&&!target.matches(':target'))show(target);
      else closeTo(depthOf(event.target));
    });
    document.addEventListener('focusout',event=>{
      if(!restoring&&!event.relatedTarget)closeTo(0);
    });
    const returnFocus=target=>{
      restoring=true;
      target.focus({preventScroll:true});
      restoring=false;
    };
    const stops=box=>{
      const expression=box.querySelector('.lean-expression');
      const scrollable=expression&&expression.scrollHeight>expression.clientHeight;
      const items=box.querySelectorAll('.lean-hint, a[href]');
      if(scrollable)expression.tabIndex=0;
      return {first:scrollable?expression:items[0],last:items.length?items[items.length-1]:expression};
    };
    document.addEventListener('keydown',event=>{
      if(event.key==='Enter')goToDefinition(event);
      if(!stack.length)return;
      const {target,box}=stack.at(-1);
      if(event.key==='Escape'){
        if(box.contains(event.target))returnFocus(target);
        closeTo(stack.length-1);
      }else if(event.key==='Tab'){
        if(!event.shiftKey&&event.target===target){
          const {first}=stops(box);
          if(first){
            event.preventDefault();
            first.focus();
            return;
          }
        }
        // Boxes live at the end of the document. Resume source order
        // after the last child, even when it is itself a hover target.
        let from=event.target;
        for(let i=stack.length-1;i>=0;i--){
          const entry=stack[i];
          const {first,last}=stops(entry.box);
          if(event.shiftKey&&from===first){
            event.preventDefault();
            returnFocus(entry.target);
            closeTo(i+1);
            return;
          }
          if(!event.shiftKey&&from===last)from=entry.target;
        }
        if(from!==event.target)returnFocus(from);
      }
    });
    document.addEventListener('scroll',place,true);
    window.addEventListener('resize',place);
  }
  const proofVisibilityToggle=document.querySelector('.proof-visibility-toggle');
  if(proofVisibilityToggle){
    const root=document.documentElement;
    const initial=root.dataset.hideProofs==='true';
    // Keep the reader's choice between sections, scoped to this book and build default.
    const key='myne-hide-proofs:'+new URL('.',document.baseURI).href+':'+initial;
    const summaries=document.querySelectorAll('.lean-proof-summary');
    const showStatementsOnly=hidden=>{
      root.dataset.hideProofs=String(hidden);
      summaries.forEach(summary=>{
        // Keep the placeholder selectable without adding text to expanded source.
        summary.textContent=hidden?summary.dataset.text:'';
        if(hidden)dismissWithin(summary.nextElementSibling);
      });
      proofVisibilityToggle.setAttribute('aria-pressed',String(hidden));
      proofVisibilityToggle.textContent=hidden?'Show proofs':'Hide proofs';
    };
    let hidden=initial;
    try{hidden=(sessionStorage.getItem(key)??String(initial))==='true'}catch(_){}
    showStatementsOnly(hidden);
    proofVisibilityToggle.addEventListener('click',()=>{
      const next=root.dataset.hideProofs!=='true';
      showStatementsOnly(next);
      try{sessionStorage.setItem(key,String(next))}catch(_){}
    });
  }
  const codeVisibilityToggle=document.querySelector('.code-visibility-toggle');
  if(codeVisibilityToggle){
    const applyLeanCodeVisibility=hidden=>{
      if(hidden)document.documentElement.dataset.hideLean='true';
      else delete document.documentElement.dataset.hideLean;
      document.querySelectorAll('.lean-code').forEach(block=>{
        if(hidden)dismissWithin(block);
        block.hidden=hidden;
      });
      if(proofVisibilityToggle)proofVisibilityToggle.disabled=hidden;
      codeVisibilityToggle.setAttribute('aria-pressed',String(hidden));
      codeVisibilityToggle.textContent=hidden?'Show Lean code':'Hide Lean code';
    };
    let hidden=document.documentElement.dataset.hideLean==='true';
    try{hidden=localStorage.getItem('myne-hide-lean')==='true'}catch(_){}
    applyLeanCodeVisibility(hidden);
    codeVisibilityToggle.addEventListener('click',()=>{
      const next=document.documentElement.dataset.hideLean!=='true';
      applyLeanCodeVisibility(next);
      try{localStorage.setItem('myne-hide-lean',String(next))}catch(_){}
    });
  }
  if(dependencyGraph)mathOptions.ignoredClasses=['dependency-scroll']; // SVG text cannot contain KaTeX HTML.
  if(window.renderMathInElement)renderMathInElement(document.body,mathOptions);
  const sidebarToggle=document.querySelector('.sidebar-toggle');
  if(sidebarToggle){
    const sidebar=document.getElementById('sidebar');
    const narrow=matchMedia('(max-width: 1100px)');
    const key='myne-sidebar:'+sidebar.querySelector('.nav-title').href;
    const groups=[...sidebar.querySelectorAll('details')];
    const groupId=group=>group.querySelector('summary a').getAttribute('href');
    let saved;
    try{saved=JSON.parse(sessionStorage.getItem(key))}catch(_){}
    // The generated page already opens its own branch, including on deep links.
    if(Array.isArray(saved?.open)){
      for(const group of groups)if(saved.open.includes(groupId(group)))group.open=true;
    }
    let desktopOpen=saved?.desktopOpen!==false;
    let scrollTop=saved?.scrollTop||0;
    const showSidebar=visible=>{
      if(!sidebar.hidden)scrollTop=sidebar.scrollTop;
      sidebar.hidden=!visible;
      sidebarToggle.setAttribute('aria-expanded',String(visible));
      if(!visible)return;
      sidebar.scrollTop=scrollTop;
      const active=sidebar.querySelector('[aria-current="page"]');
      if(active?.getClientRects().length){
        const box=sidebar.getBoundingClientRect(), row=active.getBoundingClientRect();
        if(row.top<box.top)sidebar.scrollTop+=row.top-box.top;
        else if(row.bottom>box.bottom)sidebar.scrollTop+=row.bottom-box.bottom;
      }
    };
    sidebar.hidden=true;
    sidebarToggle.hidden=false;
    // Header actions can wrap. Place the panel before restoring the current row.
    const header=sidebarToggle.closest('header');
    const placeSidebar=()=>{sidebar.style.top=header.offsetHeight+'px';};
    placeSidebar();
    new ResizeObserver(placeSidebar).observe(header);
    showSidebar(!narrow.matches&&desktopOpen);
    sidebarToggle.addEventListener('click',()=>{
      if(!narrow.matches)desktopOpen=sidebar.hidden;
      showSidebar(sidebar.hidden);
    });
    narrow.addEventListener('change',()=>showSidebar(!narrow.matches&&desktopOpen));
    document.addEventListener('click',event=>{
      if(narrow.matches&&!sidebar.hidden&&!sidebar.contains(event.target)&&!sidebarToggle.contains(event.target))
        showSidebar(false);
    });
    document.addEventListener('keydown',event=>{
      if(event.key==='Escape'&&narrow.matches&&!sidebar.hidden){
        showSidebar(false);
        sidebarToggle.focus();
      }
    });
    window.addEventListener('pagehide',()=>{
      const open=groups.filter(group=>group.open).map(groupId);
      if(!sidebar.hidden)scrollTop=sidebar.scrollTop;
      try{sessionStorage.setItem(key,JSON.stringify({open,desktopOpen,scrollTop}))}catch(_){}
    });
  }
  if(hasHints&&window.renderMathInElement)mathHints=window.myneMathHovers?.(document);
  const referenceNotes=[...document.querySelectorAll('.reference-sidenote')];
  if(referenceNotes.length){
    const mobileNotes=new Map([...document.querySelectorAll('.mobile-notes .reference-note')]
      .map(note=>[note.dataset.noteId,note]));
    const repeatDistance=480; // Minimum vertical distance in CSS pixels between shown notes for one reference.
    const updateReferenceNotes=()=>{
      referenceNotes.forEach(note=>{
        note.hidden=false;
        const mobile=mobileNotes.get(note.dataset.noteId);
        if(mobile)mobile.hidden=false;
      });
      const lastShown=new Map();
      referenceNotes.forEach(note=>{
        const anchor=document.getElementById(note.dataset.citeAnchor);
        if(!anchor)return;
        const top=anchor.getBoundingClientRect().top+window.scrollY;
        const previous=lastShown.get(note.dataset.refNumber);
        const show=previous===undefined||top-previous>=repeatDistance;
        note.hidden=!show;
        const mobile=mobileNotes.get(note.dataset.noteId);
        if(mobile)mobile.hidden=!show;
        if(show)lastShown.set(note.dataset.refNumber,top);
      });
    };
    updateReferenceNotes();
    proofVisibilityToggle?.addEventListener('click',updateReferenceNotes);
    codeVisibilityToggle?.addEventListener('click',updateReferenceNotes);
    if(document.fonts)document.fonts.ready.then(updateReferenceNotes);
    window.addEventListener('load',updateReferenceNotes,{once:true});
    let resizePending=false;
    window.addEventListener('resize',()=>{
      if(resizePending)return;
      resizePending=true;
      requestAnimationFrame(()=>{resizePending=false;updateReferenceNotes();});
    });
  }
  const themeToggle=document.querySelector('.theme-toggle');
  if(themeToggle){
    const applyTheme=theme=>{
      document.documentElement.dataset.theme=theme;
      const dark=theme==='dark';
      themeToggle.setAttribute('aria-checked',String(dark));
    };
    applyTheme(document.documentElement.dataset.theme||'light');
    themeToggle.addEventListener('click',()=>{
      const theme=document.documentElement.dataset.theme==='dark'?'light':'dark';
      applyTheme(theme);
      try{localStorage.setItem('myne-theme',theme)}catch(_){}
    });
  }
  if(dependencyGraph){
    const shortcut=document.querySelector('.graph-shortcut');
    if(shortcut)shortcut.textContent=shortcutLabel;
    const nodeElements=[...dependencyGraph.querySelectorAll('.dependency-node')];
    const edgeElements=[...dependencyGraph.querySelectorAll('.dependency-edge')];
    const toolbar=document.querySelector('.dependency-toolbar');
    const nodes=nodeElements.map((element,index)=>({
      element,index,width:Number(element.dataset.width),height:56,rank:0,order:0,x:0,y:0
    }));
    const labels=nodes.map(node=>node.element.querySelector('.dependency-name'));
    // Measure all labels before resizing any of them to avoid a reflow per node.
    const lengths=labels.map(label=>label.getComputedTextLength());
    for(const node of nodes){
      const label=labels[node.index],link=node.element.parentElement;
      link.setAttribute('aria-label',`Select ${label.textContent}. Double-click or ${shortcutLabel} to open its declaration. Press Escape to clear selection.`);
      if(lengths[node.index]>node.width-24){
        label.setAttribute('textLength',node.width-24);
        label.setAttribute('lengthAdjust','spacingAndGlyphs');
      }
    }
    const edgeLayer=dependencyGraph.querySelector('.dependency-edges');
    const pairs=document.getElementById('dependency-pairs');
    const edges=edgeElements.map((element,index)=>({
      element,index,from:Number(element.dataset.from),to:Number(element.dataset.to)
    }));
    if(pairs){
      const ids=JSON.parse(pairs.textContent);
      for(let i=0;i<ids.length;i+=2)edges.push({index:i/2,from:ids[i],to:ids[i+1]});
    }
    const layoutSelect=toolbar.querySelector('[data-graph-action=layout]');
    const requestedLayout=new URLSearchParams(location.search).get('layout');
    let layoutMode=Array.from(layoutSelect.options).some(o=>o.value===requestedLayout)?requestedLayout:'layered';
    const spatial=(mode=layoutMode)=>mode==='3d'||mode==='section-layers-3d';
    layoutSelect.value=layoutMode;
    let space=null, orbitFrame=0;
    const curves=new Float32Array(edges.length*8);
    const inEdges=nodes.map(()=>[]),incident=nodes.map(()=>[]);
    for(const edge of edges){
      inEdges[edge.to].push(edge);
      incident[edge.from].push(edge);incident[edge.to].push(edge);
    }
    function svgCurve(edge) {
      const k=edge.index*8;
      if(spatial()&&space)space.projectEdge(edge,curves,k);
      return 'M '+curves[k]+' '+curves[k+1]+' C '+curves.subarray(k+2,k+8).join(' ');
    }
    function makePath(edge,highlight){
      const path=document.createElementNS(dependencyGraph.namespaceURI,'path');
      path.setAttribute('class',highlight?'dependency-edge is-highlighted':'dependency-edge');
      path.setAttribute('marker-end',highlight?'url(#dep-arrow-highlight)':'url(#dep-arrow)');
      if(edge.cross)path.classList.add('cross-section');
      path.dataset.from=edge.from;path.dataset.to=edge.to;path.setAttribute('d',svgCurve(edge));
      return path;
    }
    let gpu=null;
    function useSvg(){
      gpu=null;dependencyGraph.dataset.renderer='svg';
      for(const edge of edges)if(!edge.element){edge.element=makePath(edge,false);edgeLayer.append(edge.element);}
    }
    const highlightedEdges=document.createElementNS('http://www.w3.org/2000/svg','g');
    highlightedEdges.setAttribute('class','dependency-highlighted-edges');
    highlightedEdges.setAttribute('pointer-events','none');
    dependencyGraph.append(highlightedEdges);
    const highlightedArrow=dependencyGraph.querySelector('#dep-arrow').cloneNode(true);
    highlightedArrow.id='dep-arrow-highlight';
    highlightedArrow.querySelector('path').setAttribute('class','dependency-arrow-highlight');
    dependencyGraph.querySelector('defs').append(highlightedArrow);
    const tooltip=document.querySelector('.dependency-tooltip');
    let selectedAnchor=null;
    let activeNode=null;
    const clearHover=()=>{
      if(activeNode){
        activeNode.element.parentElement.classList.remove('is-active');
        for(const edge of inEdges[activeNode.index]){
          nodes[edge.from].element.parentElement.classList.remove('is-dependency');
          edge.highlight=null;
        }
        highlightedEdges.replaceChildren();activeNode=null;
      }
      if(tooltip){tooltip.hidden=true;tooltip.replaceChildren();}
    };
    const showHover=(anchor,event)=>{
      const active=nodes[Number(anchor.querySelector('.dependency-node')?.dataset.index)];
      if(!active||active===activeNode)return;
      clearHover();activeNode=active;
      active.element.parentElement.classList.add('is-active');
      for(const edge of inEdges[active.index]){
        edge.highlight=makePath(edge,true);
        highlightedEdges.append(edge.highlight);
        nodes[edge.from].element.parentElement.classList.add('is-dependency');
      }
      if(!tooltip)return;
      const addField=(label,value,math=false)=>{
        if(!value)return;
        const section=document.createElement('div');section.className='dependency-tooltip-field';
        const heading=document.createElement('strong');heading.textContent=label;section.append(heading);
        const content=document.createElement('div');content.textContent=math&&!/[\\$]/.test(value)?`$$${value}$$`:value;
        section.append(content);tooltip.append(section);
      };
      addField('@name',anchor.dataset.docName);
      if(anchor.dataset.leanName!==anchor.dataset.docName)addField('Lean name',anchor.dataset.leanName);
      addField('@NL',anchor.dataset.docNl);
      addField('@formula',anchor.dataset.docFormula,true);
      if(!tooltip.childElementCount){tooltip.hidden=true;return;}
      tooltip.hidden=false;
      if(window.renderMathInElement)renderMathInElement(tooltip,{delimiters:[{left:'$$',right:'$$',display:true},{left:'$',right:'$',display:false}],throwOnError:false});
      positionTooltip(event);
    };
    const positionTooltip=event=>{
      if(!tooltip||tooltip.hidden||!event)return;
      const gap=14,rect=tooltip.getBoundingClientRect();
      const left=Math.min(event.clientX+gap,window.innerWidth-rect.width-10);
      const top=Math.min(event.clientY+gap,window.innerHeight-rect.height-10);
      tooltip.style.left=`${Math.max(10,left)}px`;tooltip.style.top=`${Math.max(10,top)}px`;
    };
    dependencyGraph.addEventListener('pointerover',event=>{
      const anchor=event.target.closest('.dependency-link');
      if(anchor&&!selectedAnchor)showHover(anchor,event);
    });
    dependencyGraph.addEventListener('pointermove',event=>{if(!selectedAnchor&&!tooltip?.hidden)positionTooltip(event);});
    dependencyGraph.addEventListener('pointerout',event=>{
      const anchor=event.target.closest('.dependency-link');
      if(anchor&&!selectedAnchor&&!anchor.contains(event.relatedTarget))clearHover();
    });
    dependencyGraph.addEventListener('focusin',event=>{
      const anchor=event.target.closest('.dependency-link');if(anchor&&!selectedAnchor)showHover(anchor);
    });
    dependencyGraph.addEventListener('focusout',event=>{
      if(event.target.closest('.dependency-link')&&!selectedAnchor)clearHover();
    });
    dependencyGraph.addEventListener('contextmenu',event=>{
      event.preventDefault();
      selectedAnchor=null;
      clearHover();
    });

    const layers=myneDependencyLayers(nodes,edges);
    layers.forEach((layer,rank)=>layer.forEach(n=>{n.rank=rank;}));
    // Document pages carry the section titles assigned by the generator.
    const sections=new Map();
    for(const node of nodes){
      const anchor=node.element.parentElement;
      const key=anchor.dataset.sectionId||anchor.getAttribute('href').split('#')[0];
      if(!sections.has(key))sections.set(key,{title:anchor.dataset.section||key,members:[]});
      node.section=sections.get(key);node.section.members.push(node);
    }
    for(const e of edges){
      e.cross=nodes[e.from].section!==nodes[e.to].section;
      if(e.cross)e.element?.classList.add('cross-section');
    }
    const svgNS='http://www.w3.org/2000/svg';
    const panelLayer=document.createElementNS(svgNS,'g');
    panelLayer.setAttribute('class','dependency-panel-layer');
    dependencyGraph.insertBefore(panelLayer,dependencyGraph.querySelector('.dependency-edges'));
    if(pairs && window.myneGraphEdges)gpu=window.myneGraphEdges(dependencyGraph,curves,useSvg,Uint8Array.from(edges,e=>+e.cross));
    if(!gpu)useSvg();
    let direction='lr',layoutWidth=0,layoutHeight=0;
    const nodeLayer=dependencyGraph.querySelector('.dependency-nodes');
    function orderLinks(sorted){
      let next=nodeLayer.firstElementChild;
      const focus=document.activeElement;
      for(const node of sorted){
        const link=node.element.parentElement;
        if(link===next)next=next.nextElementSibling;
        else if(nodeLayer.moveBefore)nodeLayer.moveBefore(link,next);
        else nodeLayer.insertBefore(link,next);
      }
      if(focus && nodeLayer.contains(focus) && document.activeElement!==focus)focus.focus({preventScroll:true});
    }
    let localLayers,sectionPlan,planDirection,spacePlan;
    let sectionFrames=[];
    function makePanel(title,index){
      const group=document.createElementNS(svgNS,'g');
      group.setAttribute('class','dependency-section-panel');
      group.style.setProperty('--panel-hue',String(index*137.508%360));
      const heading=document.createElementNS(svgNS,'foreignObject');
      heading.setAttribute('height',40);
      const label=document.createElement('div');label.className='dependency-section-title';
      label.textContent=title;heading.append(label);
      if(window.renderMathInElement)renderMathInElement(label,{delimiters:[{left:'$',right:'$',display:false}],throwOnError:false});
      const tooltip=document.createElementNS(svgNS,'title');tooltip.textContent=title;
      group.append(tooltip,heading);panelLayer.append(group);
      return {group,heading};
    }
    function drawSectionFrames(is3d){
      for(const {p,outline,heading} of sectionFrames){
        const project=is3d?(x,y)=>space.projectSectionPoint(x,y,p.z):(x,y)=>[x,y,1];
        outline.setAttribute('points',p.outline.map(([x,y])=>{
          const [a,b]=project(x,y);return a+','+b;
        }).join(' '));
        const [x,y,k]=project(p.x+12,p.y);
        heading.setAttribute('transform',`translate(${x} ${y}) scale(${k})`);
      }
    }
    function projectScene(){
      space.projectNodes();
      drawSectionFrames(true);
      for(const n of nodes)n.element.setAttribute('transform',`translate(${n.x} ${n.y}) scale(${n.spaceScale})`);
      orderLinks([...nodes].sort((a,b)=>a.spaceScale-b.spaceScale||a.index-b.index));
      // Dense graphs rotate their resident edge buffer in the vertex shader.
      // Only highlighted SVG paths (or the full SVG fallback) need CPU projection.
      const visiblePaths=gpu?(activeNode?inEdges[activeNode.index]:[]):edges;
      for(const edge of visiblePaths){
        const path=svgCurve(edge);
        edge.element?.setAttribute('d',path);edge.highlight?.setAttribute('d',path);
      }
    }
    const autoButton=toolbar.querySelector('[data-graph-action=auto-rotate]');
    let autoRotate=false, lastOrbitTime=0;
    function drawOrbit(now){
      orbitFrame=0;
      if(autoRotate){
        // One revolution per 30 seconds, independent of display refresh rate.
        const seconds=Math.min(100,Math.max(0,now-lastOrbitTime))/1000;
        space.turn(space.yaw+seconds*Math.PI/15,space.pitch);
        lastOrbitTime=now;
      }
      const pivot=selectedAnchor && nodes[Number(selectedAnchor.querySelector('.dependency-node').dataset.index)];
      const x=pivot?.x,y=pivot?.y;
      projectScene();
      if(pivot){view.x+=pivot.x-x;view.y+=pivot.y-y;setView();}
      gpu?.drawNow();
      if(autoRotate)orbitFrame=requestAnimationFrame(drawOrbit);
    }
    function setAutoRotate(enabled){
      if(enabled===autoRotate)return;
      autoRotate=enabled;
      autoButton.textContent=enabled?'Pause rotation':'Auto-rotate';
      if(enabled){
        lastOrbitTime=performance.now();
        if(!orbitFrame)orbitFrame=requestAnimationFrame(drawOrbit);
      }else{
        cancelAnimationFrame(orbitFrame);orbitFrame=0;
      }
    }
    document.addEventListener('visibilitychange',()=>{if(document.hidden)setAutoRotate(false);});
    function orbit(yaw,pitch){
      setAutoRotate(false);
      space.turn(yaw,pitch);
      if(!orbitFrame)orbitFrame=requestAnimationFrame(drawOrbit);
    }
    const layout=()=>{
      setAutoRotate(false);
      cancelAnimationFrame(orbitFrame);orbitFrame=0;
      panelLayer.replaceChildren();sectionFrames=[];
      const is3d=spatial();
      toolbar.querySelector('.graph-orbit-controls').hidden=!is3d;
      toolbar.querySelector('[data-graph-action=direction]').hidden=is3d;
      if(!is3d && spatial(dependencyGraph.dataset.layout))orderLinks(nodes);
      dependencyGraph.dataset.layout=layoutMode;
      const grouped=layoutMode==='section-layers'||layoutMode==='section-layers-3d';
      if(grouped){
        if(!localLayers)localLayers=myneSectionLayers(sections,edges);
        if(planDirection!==direction){
          sectionPlan=myneSectionLayout(localLayers,direction,dependencyGraph.clientWidth/Math.max(1,dependencyGraph.clientHeight)||1.6);planDirection=direction;
        }
        sectionFrames=sectionPlan.panels.map((p,i)=>{
          const {group,heading}=makePanel(p.title,i);
          const outline=document.createElementNS(svgNS,'polygon');
          group.insertBefore(outline,heading);
          heading.setAttribute('width',p.width-24);heading.setAttribute('height',80);
          group.classList.add('layered-section');
          return {p,outline,heading};
        });
      }
      if(is3d){
        const plan=grouped?sectionPlan:null;
        if(!space||spacePlan!==plan){
          spacePlan=plan;
          space=myneGraphSpace(nodes,layers,sections,edges,plan);
          space.chooseAngle(dependencyGraph.clientWidth/Math.max(1,dependencyGraph.clientHeight));
        }
        gpu?.setSpace(space);gpu?.style();projectScene();gpu?.schedule();
        layoutWidth=layoutHeight=2*space.radius;
        return;
      }
      gpu?.setSpace(null);
      const margin=80;
      if(grouped){
        for(const n of nodes){
          const p=sectionPlan.points[n.index];
          n.x=p.x;n.y=p.y;n.order=p.order;
        }
        layoutWidth=sectionPlan.width;layoutHeight=sectionPlan.height;
        drawSectionFrames(false);
      }else if(layoutMode==='sections'){
        const panels=[...sections.values()].map(section=>{
          const members=[...section.members].sort((a,b)=>a.rank-b.rank||a.index-b.index);
          const columns=Math.min(5,Math.max(1,Math.ceil(Math.sqrt(members.length*1.4))));
          const cellWidth=Math.max(...members.map(node=>node.width))+48;
          const rows=Math.ceil(members.length/columns);
          return {...section,members,columns,cellWidth,width:columns*cellWidth+48,height:rows*100+88};
        });
        const targetWidth=Math.max(...panels.map((panel,i)=>i%2===0?panel.width+(panels[i+1]?.width||0)+64:0));
        let x=margin,y=margin,rowHeight=0;
        panels.forEach((panel,index)=>{
          if(x>margin&&x+panel.width>margin+targetWidth){x=margin;y+=rowHeight+64;rowHeight=0;}
          const {group,heading}=makePanel(panel.title,index);
          const rect=document.createElementNS(svgNS,'rect');
          for(const [key,value] of Object.entries({x,y,width:panel.width,height:panel.height,rx:16}))rect.setAttribute(key,value);
          group.insertBefore(rect,heading);
          for(const [key,value] of Object.entries({x:x+24,y:y+12,width:panel.width-48}))heading.setAttribute(key,value);
          panel.members.forEach((node,i)=>{
            const col=direction==='lr'?i%panel.columns:Math.floor(i/Math.ceil(panel.members.length/panel.columns));
            const row=direction==='lr'?Math.floor(i/panel.columns):i%Math.ceil(panel.members.length/panel.columns);
            node.x=x+24+panel.cellWidth*(col+0.5);node.y=y+88+row*100;
            node.order=i;
          });
          x+=panel.width+64;rowHeight=Math.max(rowHeight,panel.height);
        });
        layoutWidth=Math.max(...panels.map((p,i)=>Number(panelLayer.children[i].querySelector('rect').getAttribute('x'))+p.width))+margin;
        layoutHeight=y+rowHeight+margin;
      }else{
        const layerGap=direction==='lr'?430:150,rowGap=direction==='lr'?116:360;
        const maxLayer=Math.max(0,layers.length-1),maxRows=Math.max(0,...layers.map(layer=>layer.length-1));
        layoutWidth=margin*2+320+(direction==='lr'?maxLayer*layerGap:maxRows*rowGap);
        layoutHeight=margin*2+80+(direction==='lr'?maxRows*rowGap:maxLayer*layerGap);
        for(let rank=0;rank<layers.length;rank++)layers[rank].forEach((node,i)=>{
          node.order=i;
          node.x=margin+160+(direction==='lr'?rank*layerGap:i*rowGap);
          node.y=margin+28+(direction==='lr'?i*rowGap:rank*layerGap);
        });
      }
      for(const node of nodes)node.element.setAttribute('transform',`translate(${node.x} ${node.y})`);
      updateEdges();
    };
    const updateEdges=(changed)=>{
      for(const edge of changed||edges){
        const from=nodes[edge.from],to=nodes[edge.to];
        let x1,y1,x2,y2,ax,ay,bx,by;
        const local=layoutMode==='section-layers'?sectionPlan.points:null;
        if(layoutMode==='sections'||(local&&local[edge.from].section!==local[edge.to].section)){
          // Panel grids contain edges in every direction; enter the facing node border.
          const dx=to.x-from.x,dy=to.y-from.y;
          if(Math.abs(dx)>Math.abs(dy)*1.3){
            const side=dx>=0?1:-1;
            x1=from.x+side*from.width/2;y1=from.y;
            x2=to.x-side*to.width/2;y2=to.y;
            const mid=(x1+x2)/2;
            ax=mid;ay=y1;bx=mid;by=y2;
          }else{
            const side=dy>=0?1:-1;
            x1=from.x;y1=from.y+side*from.height/2;
            x2=to.x;y2=to.y-side*to.height/2;
            const mid=(y1+y2)/2;
            ax=x1;ay=mid;bx=x2;by=mid;
          }
        }else if(local?local[edge.from].rank===local[edge.to].rank:from.rank===to.rank){
          const side=from.order<=to.order?1:-1;
          if(direction==='lr'){
            x1=from.x;y1=from.y+side*from.height/2;
            x2=to.x;y2=to.y-side*to.height/2;
            const bend=Math.max(50,Math.abs(y2-y1)*0.6);
            ax=x1-bend;ay=y1;bx=x2-bend;by=y2;
          }else{
            x1=from.x+side*from.width/2;y1=from.y;
            x2=to.x-side*to.width/2;y2=to.y;
            const bend=Math.max(50,Math.abs(x2-x1)*0.6);
            ax=x1;ay=y1-bend;bx=x2;by=y2-bend;
          }
        }else if(direction==='lr'){
          x1=from.x+from.width/2;y1=from.y;x2=to.x-to.width/2;y2=to.y;
          const mid=(x1+x2)/2;ax=mid;ay=y1;bx=mid;by=y2;
        }else{
          x1=from.x;y1=from.y+from.height/2;x2=to.x;y2=to.y-to.height/2;
          const mid=(y1+y2)/2;ax=x1;ay=mid;bx=x2;by=mid;
        }
        curves.set([x1,y1,ax,ay,bx,by,x2,y2],edge.index*8);
        if(edge.element||edge.highlight){
          const path=svgCurve(edge);
          edge.element?.setAttribute('d',path);edge.highlight?.setAttribute('d',path);
        }
      }
      gpu?.upload(changed);
    };
    layout();
    let view={x:0,y:0,width:layoutWidth,height:layoutHeight},viewCustomized=false;
    const setView=()=>{
      dependencyGraph.setAttribute('viewBox',`${view.x} ${view.y} ${view.width} ${view.height}`);
      gpu?.schedule();
      // Arrowheads use screen pixels, matching the non-scaling edge strokes.
      const matrix=dependencyGraph.getScreenCTM();
      const scale=matrix?Math.hypot(matrix.a,matrix.b):1;
      if(sectionFrames.length && scale>0)panelLayer.style.setProperty('--section-title-size',Math.min(60,Math.max(17,13/scale))+'px');
      if(scale>0)for(const [id,pixels] of [['dep-arrow',9],['dep-arrow-highlight',12]]){
        const marker=dependencyGraph.querySelector('#'+id);
        marker.setAttribute('markerWidth',pixels/scale);
        marker.setAttribute('markerHeight',pixels/scale);
      }
    };
    const fitGraph=()=>{
      if(!dependencyGraph.clientWidth||!dependencyGraph.clientHeight)return;
      const padding=60;
      let left=20,right=layoutWidth-20,top=20,bottom=layoutHeight-20;
      if(layoutMode!=='sections'){
        left=top=Infinity;right=bottom=-Infinity;
        for(const n of nodes){
          const k=spatial()?n.spaceScale:1;
          left=Math.min(left,n.x-n.width*k/2);right=Math.max(right,n.x+n.width*k/2);
          top=Math.min(top,n.y-n.height*k/2);bottom=Math.max(bottom,n.y+n.height*k/2);
        }
        for(const {outline,heading} of sectionFrames){
          const box=outline.getBBox(),matrix=heading.transform.baseVal.getItem(0).matrix;
          left=Math.min(left,box.x,matrix.e);top=Math.min(top,box.y,matrix.f);
          right=Math.max(right,box.x+box.width,matrix.e+matrix.a*heading.width.baseVal.value);
          bottom=Math.max(bottom,box.y+box.height,matrix.f+matrix.d*heading.height.baseVal.value);
        }
        if(spatial()){
          // A cubic lies inside the bounds of its control polygon.
          const control=new Float32Array(8);
          for(const e of edges){space.projectEdge(e,control,0);
            for(let i=0;i<8;i+=2){left=Math.min(left,control[i]);right=Math.max(right,control[i]);
              top=Math.min(top,control[i+1]);bottom=Math.max(bottom,control[i+1]);}
          }
        }
        left-=padding;right+=padding;top-=padding;bottom+=padding;
      }
      const centerX=(left+right)/2,centerY=(top+bottom)/2;
      let width=right-left,height=bottom-top;
      const aspect=dependencyGraph.clientWidth/dependencyGraph.clientHeight;
      if(width/height<aspect)width=height*aspect;
      else height=width/aspect;
      view={x:centerX-width/2,y:centerY-height/2,width,height};viewCustomized=false;setView();
    };
    const zoomAt=(factor,x=view.x+view.width/2,y=view.y+view.height/2)=>{
      const width=Math.max(60,Math.min(Math.max(layoutWidth,layoutHeight)*4,view.width*factor));
      const height=width*view.height/view.width;
      const ratio=width/view.width;
      view={x:x-(x-view.x)*ratio,y:y-(y-view.y)*ratio,width,height};viewCustomized=true;setView();
    };
    fitGraph();
    if(window.ResizeObserver){
      new ResizeObserver(()=>{if(!viewCustomized)fitGraph();else setView();}).observe(dependencyGraph);
    }
    toolbar?.addEventListener('click',event=>{
      const action=event.target.closest('button')?.dataset.graphAction;
      if(action==='zoom-in')zoomAt(0.8);
      if(action==='zoom-out')zoomAt(1.25);
      if(action==='fit')fitGraph();
      if(action==='reset'){
        if(spatial())space.chooseAngle(dependencyGraph.clientWidth/Math.max(1,dependencyGraph.clientHeight));
        layout();fitGraph();
      }
      if(spatial()){
        if(action==='auto-rotate')setAutoRotate(!autoRotate);
        const step=Math.PI/12;
        if(action==='left'||action==='right')orbit(space.yaw+(action==='left'?-step:step),space.pitch);
        if(action==='up'||action==='down')orbit(space.yaw,space.pitch+(action==='up'?-step:step));
      }
      if(action==='direction'){
        direction=direction==='lr'?'tb':'lr';
        event.target.closest('button').textContent=direction==='lr'?'Top to bottom':'Left to right';
        layout();fitGraph();
      }
    });
    layoutSelect.addEventListener('change',event=>{
      layoutMode=event.target.value;
      layout();fitGraph();
    });
    dependencyGraph.addEventListener('wheel',event=>{
      event.preventDefault();
      const point=dependencyGraph.createSVGPoint();point.x=event.clientX;point.y=event.clientY;
      const graphPoint=point.matrixTransform(dependencyGraph.getScreenCTM().inverse());
      zoomAt(event.deltaY<0?0.9:1.1,graphPoint.x,graphPoint.y);
    },{passive:false});
    const graphPoint=(clientX,clientY,matrix)=>{
      const point=dependencyGraph.createSVGPoint();point.x=clientX;point.y=clientY;
      return point.matrixTransform(matrix);
    };
    let drag=null,suppressPointerClick=false;
    dependencyGraph.addEventListener('dragstart',event=>event.preventDefault());
    dependencyGraph.addEventListener('pointerdown',event=>{
      if(event.button!==0||drag)return;
      const matrix=dependencyGraph.getScreenCTM()?.inverse();
      if(!matrix)return;
      const nodeElement=event.target.closest('.dependency-node');
      const node=nodeElement?nodes[Number(nodeElement.dataset.index)]:null;
      drag={pointerId:event.pointerId,node,anchor:nodeElement?.parentElement,
        matrix,start:graphPoint(event.clientX,event.clientY,matrix),
        clientX:event.clientX,clientY:event.clientY,nodeX:node?.x,nodeY:node?.y,
        orbit:spatial()&&!event.shiftKey,yaw:space?.yaw,pitch:space?.pitch,
        viewX:view.x,viewY:view.y,moved:false};
      suppressPointerClick=false;
      // Capture only once a drag starts, so ordinary clicks retain their link target.
    });
    dependencyGraph.addEventListener('pointermove',event=>{
      if(!drag||event.pointerId!==drag.pointerId)return;
      if(Math.hypot(event.clientX-drag.clientX,event.clientY-drag.clientY)>4)drag.moved=true;
      if(!drag.moved)return;
      setAutoRotate(false);
      if(!dependencyGraph.hasPointerCapture(event.pointerId))dependencyGraph.setPointerCapture(event.pointerId);
      viewCustomized=true;
      const point=graphPoint(event.clientX,event.clientY,drag.matrix);
      const dx=point.x-drag.start.x,dy=point.y-drag.start.y;
      if(drag.orbit){
        orbit(drag.yaw+(event.clientX-drag.clientX)*.008,drag.pitch+(event.clientY-drag.clientY)*.008);
      }else if(drag.node&&!spatial()){
        drag.anchor.dataset.dragging='1';
        drag.node.x=drag.nodeX+dx;drag.node.y=drag.nodeY+dy;
        drag.node.element.setAttribute('transform',`translate(${drag.node.x} ${drag.node.y})`);
        updateEdges(incident[drag.node.index]);
      }else{
        dependencyGraph.dataset.panning='1';
        view.x=drag.viewX-dx;view.y=drag.viewY-dy;setView();
      }
    });
    const endDrag=(event,cancelled)=>{
      if(!drag||event.pointerId!==drag.pointerId)return;
      const {anchor,moved}=drag;
      if(anchor)delete anchor.dataset.dragging;
      delete dependencyGraph.dataset.panning;
      suppressPointerClick=moved&&!cancelled;
      drag=null;
      if(dependencyGraph.hasPointerCapture(event.pointerId))dependencyGraph.releasePointerCapture(event.pointerId);
      if(anchor&&!moved&&!cancelled&&!modified(event)){selectedAnchor=anchor;showHover(anchor,event);}
    };
    dependencyGraph.addEventListener('pointerup',event=>endDrag(event,false));
    dependencyGraph.addEventListener('pointercancel',event=>endDrag(event,true));
    const activateNode=event=>{
      if(event.detail>0&&suppressPointerClick){event.preventDefault();event.stopPropagation();return;}
      const anchor=event.target.closest('.dependency-link');
      if(!anchor)return;
      if(opensDefinition(event)){
        event.preventDefault();
        window.location.assign(anchor.getAttribute('href'));
      }else if(event.type==='click'&&event.detail>0){
        // Keep native keyboard activation of declaration links.
        event.preventDefault();
        selectedAnchor=anchor;
        showHover(anchor,event);
      }
    };
    dependencyGraph.addEventListener('click',activateNode,true);
    dependencyGraph.addEventListener('dblclick',activateNode,true);
    document.addEventListener('keydown',event=>{
      if(event.key==='Escape'){selectedAnchor=null;clearHover();}
    });
  }
  if(document.body.dataset.live==='1'){
    let prior=null;
    setInterval(async()=>{try{const now=await (await fetch('/__myne_epoch',{cache:'no-store'})).text();if(prior!==null&&now!==prior)location.reload();prior=now}catch(_){}},1000);
  }
});
