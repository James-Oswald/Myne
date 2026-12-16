// Match the visible KaTeX atoms to elaborated terms in the same declaration.
// KaTeX has already resolved TeX commands, fonts and aliases at this point.
function myneMathHovers(root){
  const aliases=new Map([
    ['->','→'],['⟶','→'],['⇒','→'],['⟹','→'],['<->','↔'],['⇔','↔'],['⟺','↔'],
    ['⋏','∧'],['/\\','∧'],['⋎','∨'],['\\/','∨'],['∼','¬'],['−','-'],['⋅','*'],
    ['<=','≤'],['>=','≥'],['!=','≠'],
    ['ℕ','Nat'],['ℤ','Int'],['ℚ','Rat'],['ℝ','Real'],['ℂ','Complex']
  ]);
  const symbol=s=>aliases.get(s)||s.replace(/[₀-₉]+$/u,digits=>
    '_'+[...digits].map(d=>d.charCodeAt(0)-0x2080).join(''));
  const declaration=/^(theorem|lemma|def|abbrev|inductive|instance|structure|class)$/;
  const precedence=new Map();
  for(const [level,ops] of [
    [1,'↔'],[2,'⇒ ⟹'],[3,'⊢ ⊨ ⊭'],[4,'→'],[5,'∨'],[6,'∧'],
    [7,'= ≠ < > ≤ ≥ ∈ ∉ ⊆ ⊂ ⊇ ⊃ ∣'],[8,'+ - ∪'],[9,'* / × ∩'],[10,'^']
  ])for(const op of ops.split(' '))precedence.set(op,level);
  const operator=s=>precedence.has(s)||s==='¬';
  const atom=s=>/^(?:[\p{L}_][\p{L}\p{M}\p{N}_'.]*|\d+|[⊥⊤∅∞])$/u.test(s);
  const key=(op,left,right)=>op+'('+left+','+right+')';

  // Multiple uses can share a type without denoting the same declaration.
  // Only forward a link or doc when all occurrences agree on it.
  function record(index,name,el){
    const {leanType:type,leanDoc:doc,leanDef}=el.dataset;
    const def=leanDef||(el.id?'#'+el.id:undefined);
    if(!index.has(name)){index.set(name,{type,doc,def});return;}
    const prev=index.get(name);
    if(!prev)return;
    if(prev.type!==type){index.set(name,null);return;}
    if(prev.doc!==doc)prev.doc=undefined;
    if(prev.def?.split('#').pop()!==def?.split('#').pop())prev.def=undefined;
  }

  function leanIndex(code){
    const index=new Map(), tokens=[];
    let proof=false;
    for(const el of code.children){
      if(el.classList.contains('kw')){
        if(el.textContent==='by')proof=true;
        if(declaration.test(el.textContent))proof=false;
      }
      if(proof||!el.dataset.leanRange||el.dataset.leanType.startsWith('Lean.TSyntax '))continue;
      const [start,end]=el.dataset.leanRange.split(' ').map(Number);
      const s=symbol(el.textContent.trim());
      tokens.push({s,start,end,el});
      if(atom(s))record(index,s,el);
    }

    // Recover the grouping *Lean* chose, including user-defined precedences.
    // The operator's range contains the ranges of both of its operands.
    const roots=new Map();
    for(let i=0;i<tokens.length;i++){
      const {s,start,end}=tokens[i];
      if(!operator(s))continue;
      const inside=t=>t && start<=t.start && t.end<=end;
      let l=i,r=i;
      while(inside(tokens[l-1]))l--;
      while(inside(tokens[r+1]))r++;
      if(r>i && (l<i || s==='¬'))roots.set(l+':'+r,{i,l,r});
    }
    const shapes=new Map();
    function shape(l,r,depth=0){
      if(l>r||depth>128)return null;
      if(l===r)return atom(tokens[l].s)?tokens[l].s:null;
      const id=l+':'+r;
      if(shapes.has(id))return shapes.get(id);
      const i=roots.get(id)?.i;
      let result=null;
      if(i!==undefined){
        const {s,el}=tokens[i];
        const left=s==='¬'?'':shape(l,i-1,depth+1), right=shape(i+1,r,depth+1);
        if(left!==null&&right!==null){
          result=key(s,left,right);
          record(index,result,el);
        }
      }else if(tokens[l].s==='('&&tokens[r].s===')'){
        result=shape(l+1,r-1,depth+1);
      }else if(atom(tokens[l].s)&&(l+1===r||tokens[l+1].s==='(')){
        // A simple Lean application f x is conventionally written f(x).
        const arg=shape(l+1,r,depth+1);
        if(arg)result=key('@',tokens[l].s,arg);
      }
      shapes.set(id,result);
      return result;
    }
    for(const {l,r} of roots.values())shape(l,r);
    return index;
  }

  // Read one visual run at a time. In particular a fraction's numerator
  // must never become part of an expression in its denominator.
  function mathTokens(formula){
    const tokens=[];
    let row=null;
    for(const el of formula.querySelectorAll('span')){
      if(el.childElementCount||!el.textContent.trim()||el.classList.contains('vlist-s'))continue;
      if(el.closest('.msupsub'))continue;
      const container=el.closest('.vlist > span');
      if(container!==row){tokens.push({s:''});row=container;}
      if(el.closest('.text,.vbox')){tokens.push({s:''});continue;}
      let text=el.textContent.trim();
      const script=el.nextElementSibling;
      if(script?.classList.contains('msupsub')){
        const parts=script.querySelectorAll('.vlist > span > .sizing');
        if(parts.length===1&&atom(parts[0].textContent)){
          const part=parts[0];
          if(script.querySelector('.vlist-t2')){
            tokens.push({s:text+'_'+part.textContent,el:el.parentElement});
          }else{
            // Superscripts have no visible caret to attach a tooltip to.
            tokens.push({s:symbol(text),el},{s:'^',el:script,implicit:true},
                        {s:symbol(part.textContent),el:part});
          }
          continue;
        }
        tokens.push({s:symbol(text),el},{s:''});
        continue;
      }
      if(el.classList.contains('mathbb'))text=({N:'ℕ',Z:'ℤ',Q:'ℚ',R:'ℝ',C:'ℂ'})[text]||text;
      // KaTeX combines adjacent delimiters, e.g. both opens in ((A → B) → A).
      if(/^[()]+$/.test(text)){
        for(let offset=0;offset<text.length;offset++)tokens.push({s:text[offset],el,offset});
      }else tokens.push({s:symbol(text),el,level:precedence.get(text)});
    }
    return tokens;
  }

  const ranges=new WeakMap(), names=new Map();
  // Only unambiguous named declarations are visible in standalone prose.
  // Binders and compound expressions stay local to their declaration box.
  for(const el of root.querySelectorAll('.lean-code .kw + .lean-hint[id]')){
    if(!declaration.test(el.previousElementSibling.textContent)||el.previousSibling?.textContent.trim())continue;
    const name=symbol(el.textContent.trim());
    if(names.has(name))names.set(name,null);
    else record(names,name,el);
  }
  function match(tokens,index){
    function bind(i,shape,l=i,r=i){
      const entry=index.has(shape)?index.get(shape):names.get(shape);
      if(!entry||tokens[i].implicit)return;
      const el=tokens[i].el;
      el.classList.add('lean-math-hint');
      el.dataset.leanType=entry.type;
      if(entry.doc)el.dataset.leanDoc=entry.doc;
      if(entry.def)el.dataset.leanDef=entry.def;
      ranges.set(el,{tokens,l,r});
    }
    // Parse only the notation we recognize. Match each subtree independently,
    // so an unsupported connective doesn't discard its well-typed operands.
    let pos=0;
    function expression(min,depth=0){
      if(depth>128)return null;
      const l=pos, token=tokens[pos++];
      if(!token)return null;
      let result;
      if(token.s==='('){
        result=expression(0,depth+1);
        if(tokens[pos]?.s!==')')return null;
        pos++;
      }else if(token.s==='¬'){
        const arg=expression(7,depth+1);
        if(!arg)return null;
        result=key('¬','',arg);
        bind(l,result,l,pos-1);
      }else if(atom(token.s)){
        result=token.s;
        bind(l,result);
        if(tokens[pos]?.s==='('){
          const arg=expression(11,depth+1);
          if(!arg)return null;
          result=key('@',result,arg);
        }
      }else return null;
      while(result && pos<tokens.length){
        const {s,level=precedence.get(s)}=tokens[pos];
        if(!level||level<min)break;
        const op=pos++;
        const right=expression(level+('→↔∧∨^'.includes(s)?0:1),depth+1);
        if(!right)return null;
        result=key(s,result,right);
        bind(op,result,l,pos-1);
      }
      return result;
    }
    while(pos<tokens.length)expression(0);
  }
  const scopes=new Map();
  for(const formula of root.querySelectorAll('.math .katex-html')){
    const block=formula.closest('.lean-block');
    const code=block?.querySelector('.lean-code > code');
    if(code&&!scopes.has(code))scopes.set(code,leanIndex(code));
    match(mathTokens(formula),scopes.get(code)||names);
  }
  return ranges;
}

// KaTeX inserts empty spacing spans between glyphs and may wrap at a .base
// boundary. Anchor one continuous underline in each affected base so that it
// follows horizontal scrolling and line wrapping without changing layout.
function myneUnderlineMath({tokens,l,r}){
  const groups=new Map();
  for(let i=l;i<=r;i++){
    const {el,offset}=tokens[i];
    const base=el.closest('.base');
    if(!base)continue;
    let rect;
    if(offset!==undefined){
      const range=document.createRange();
      range.setStart(el.firstChild,offset);
      range.setEnd(el.firstChild,offset+1);
      rect=range.getBoundingClientRect();
    }else rect=el.getBoundingClientRect();
    const group=groups.get(base);
    if(group){
      group.right=Math.max(group.right,rect.right);
      group.bottom=Math.max(group.bottom,rect.bottom);
    }else groups.set(base,{left:rect.left,right:rect.right,bottom:rect.bottom});
  }
  const lines=[];
  const first=tokens[l].el.closest('.base'),last=tokens[r].el.closest('.base');
  // Align the segments even when glyphs have slightly different descents.
  const bottoms=[...groups.values()].map(group=>group.bottom);
  for(const [base,group] of groups){
    const box=base.getBoundingClientRect();
    const line=document.createElement('span');
    line.className='lean-math-line';
    line.style.left=(base===first?group.left-box.left:0)+'px';
    line.style.right=(base===last?box.right-group.right:0)+'px';
    const bottom=Math.max(...bottoms.filter(y=>Math.abs(y-group.bottom)<4));
    line.style.top=(bottom-box.top)+'px';
    base.append(line);
    lines.push(line);
  }
  return lines;
}
