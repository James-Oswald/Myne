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
    [1,'↔'],[2,'⇒ ⟹'],[5,'⊢ ⊬ ⊨ ⊭'],[6,'▻'],[7,'→'],[8,'∨'],[9,'∧'],
    [10,'= ≠ < > ≤ ≥ ∈ ∉ ⊆ ⊂ ⊇ ⊃ ∣'],[11,'+ - ∪'],[12,'* / × ∩'],[13,'^']
  ])for(const op of ops.split(' '))precedence.set(op,level);
  const operator=s=>precedence.has(s)||s==='¬'||/^\p{Sm}$/u.test(s);
  const atom=s=>/^(?:[\p{L}_][\p{L}\p{M}\p{N}_'.]*|\d+|[⊥⊤∅∞])$/u.test(s);
  const quantifier=s=>s==='∀'||s==='∃';
  const boundOp=s=>['∈','∉','<','≤','>','≥','⊆','⊂','≠'].includes(s);
  // Normalize the head only at the declared arity. A variable called And
  // or a partially applied operator is still an ordinary Lean term.
  const binary=new Map();
  for(const [op,words] of [
    ['→','Arrow Implies Imp impl'],['↔','Iff'],['∧','And conj'],['∨','Or disj'],
    ['⊢','Derives'],['⊨','Holds Models Entails'],['▻','extend'],
    ['=','Eq'],['≠','Ne'],['+','add Add'],['-','sub Sub'],['*','mul Mul'],
    ['/','div Div'],['^','pow Pow'],['≤','le'],['<','lt']
  ])for(const word of words.split(' '))binary.set(word,op);
  function head(name,arity){
    const short=name.split('.').pop();
    if(arity===2&&binary.has(short))return binary.get(short);
    if(arity===1&&(short==='Not'||short==='neg'))return '¬';
    return name;
  }
  const key=(name,args)=>head(name,args.length)+'('+args.join(',')+')';
  // A bounded universal assumes its guard. A bounded existential asserts it.
  function quantify(q,vars,body,guard){
    if(guard)body=key(q==='∀'?'→':'∧',[guard,body]);
    return vars.reduceRight((rest,v)=>key(q,[v,rest]),body);
  }

  // Only forward links, documentation and nested hovers on which all
  // occurrences agree. An application's local definition lives on its head.
  function record(index,name,el,source=el,shape=name){
    const {leanType,leanTypeHints,leanExpr,leanExprHints,leanDoc,leanDef}=el.dataset;
    const entry={leanType,leanTypeHints,leanExpr,leanExprHints,
      leanDoc:leanDoc||source.dataset.leanDoc,
      leanDef:leanDef||source.dataset.leanDef||(source.id?'#'+source.id:undefined)};
    if(!index.has(name)){index.set(name,{shape,data:entry});return;}
    const existing=index.get(name);
    if(!existing)return;
    if(existing.shape!==shape)existing.shape=name;
    const prev=existing.data;
    if(prev.leanType!==leanType){index.set(name,null);return;}
    if(prev.leanDef?.split('#').pop()!==entry.leanDef?.split('#').pop())delete prev.leanDef;
    for(const field of ['leanDoc','leanTypeHints','leanExpr','leanExprHints']){
      if(prev[field]!==entry[field])delete prev[field];
    }
    if(!prev.leanExpr)delete prev.leanExprHints;
  }

  function leanIndex(code){
    const index=new Map(), tokens=[], starts=new Map(), close=new Map(), opens=[];
    const calls=new Map(), relations=new Set(), connectives=new Set();
    let proof=false;
    for(const el of code.children){
      if(el.classList.contains('kw')){
        if(el.textContent==='by')proof=true;
        if(declaration.test(el.textContent))proof=false;
      }
      if(proof||!el.dataset.leanRange||el.dataset.leanType.startsWith('Lean.TSyntax '))continue;
      const [start,end]=el.dataset.leanRange.split(' ').map(Number);
      const text=el.textContent.trim();
      // Lean may put the opening binder delimiter in the quantifier span.
      const q=/^(∀|∃|forall)\s*(?:\(|\{\{?|⦃)?$/u.exec(text);
      const s=q?(q[1]==='∃'?'∃':'∀'):symbol(text);
      if(s==='(')opens.push(tokens.length);
      if(s===')'&&opens.length)close.set(opens.pop(),tokens.length);
      if(atom(s)){
        record(index,s,el);
        starts.set(start,tokens.length);
      }
      tokens.push({s,start,end,el});
    }

    // The operator's Lean range covers both operands. Prefix applications
    // have no visible operator span, so use the ranges emitted with the code.
    const roots=new Map(), shapes=new Map();
    function addRoot(i,end,app){
      const start=tokens[i].start;
      const inside=t=>t && start<=t.start && t.end<=end;
      let l=i,r=i;
      while(!app&&inside(tokens[l-1]))l--;
      while(inside(tokens[r+1]))r++;
      // In Lean's own “∀ x ∈ S, ...” the ∈ shares the quantifier's range.
      if(l<i&&quantifier(tokens[l].s))return;
      if(r>i && (app?tokens[r].end===end:l<i||tokens[i].s==='¬'||quantifier(tokens[i].s))){
        roots.set(l+':'+r,{i,l,r,app});
      }
    }
    for(const [i,t] of tokens.entries())if(operator(t.s))addRoot(i,t.end);
    if(code.dataset?.leanApps){
      const [file,...apps]=code.dataset.leanApps.split(' ').map(Number);
      for(let j=0;j<apps.length;j+=3){
        const i=starts.get(apps[j]);
        if(i===undefined)continue;
        const app=root.getElementById('lean-value-'+file+'-'+apps[j+2]);
        if(app)addRoot(i,apps[j+1],app);
      }
    }
    function leanQuantifier(i,r,depth){
      const {s,start,end,el}=tokens[i];
      // The comma (possibly “},” or “),”) belongs to this exact range.
      // Use binder anchors to skip type annotations and their punctuation.
      const vars=[];
      let sep=i+1;
      for(;sep<r;sep++){
        const t=tokens[sep];
        if(t.start===start&&t.end===end&&t.s.endsWith(','))break;
        if((sep===i+1||t.el.id)&&atom(t.s))vars.push(t.s);
      }
      if(!vars.length||sep===r)return null;
      let guard;
      if(i+2<sep&&boundOp(tokens[i+2].s)){
        const domain=shape(i+3,sep-1,depth+1);
        if(!domain||vars.length!==1)return null;
        guard=key(tokens[i+2].s,[vars[0],domain]);
      }
      const body=shape(sep+1,r,depth+1);
      if(!body)return null;
      const result=quantify(s,vars,body,guard);
      record(index,result,el);
      // A capture block can reuse the same names in unrelated declarations.
      // Once the whole quantifier matches, its range disambiguates those uses.
      const entry=index.get(result);
      if(entry){
        if(!entry.locals)entry.locals=new Map();
        for(let j=i+1;j<=r;j++){
          const t=tokens[j];
          if(atom(t.s))record(entry.locals,t.s,t.el);
        }
      }
      return result;
    }
    function shape(l,r,depth=0){
      if(l>r||depth>128)return null;
      if(l===r)return atom(tokens[l].s)?tokens[l].s:null;
      const id=l+':'+r;
      if(shapes.has(id))return shapes.get(id);
      const term=roots.get(id);
      let result=null;
      if(term&&quantifier(tokens[term.i].s)){
        result=leanQuantifier(term.i,r,depth);
      }else if(term){
        const {i,app}=term, {s,el}=tokens[i];
        const args=[];
        if(app){
          for(let j=l+1;j<=r;){
            const end=close.get(j)??j;
            if(end>r)return null;
            args.push(shape(j,end,depth+1));
            j=end+1;
          }
        }else{
          if(s!=='¬')args.push(shape(l,i-1,depth+1));
          args.push(shape(i+1,r,depth+1));
        }
        if(args.every(Boolean)){
          result=key(s,args);
          record(index,result,app||el,el);
          if(args.length===2)relations.add(s);
          if((s==='∧'||s==='∨')&&args.some(arg=>/^[⊨⊢⊭⊬]\(/u.test(arg)))connectives.add(s);
          if(app&&head(s,args.length)===s){
            const operands=args.join(',');
            if(!calls.has(operands))calls.set(operands,s);
            else if(calls.get(operands)!==s)calls.set(operands,null);
          }
          // Lean expands the outer notation in the expression field.
          // Expose the actual constructor name as well as its symbol.
          const [fn,arg]=(app||el).dataset.leanExpr?.split(/\s+/,2)??[];
          if(fn&&atom(fn)&&arg&&!operator(arg)){
            for(const name of new Set([fn,fn.split('.').pop()])){
              const alias=key(name,args);
              if(alias!==result)record(index,alias,app||el,el,result);
            }
          }
        }
      }else if(close.get(l)===r){
        result=shape(l+1,r-1,depth+1);
      }
      shapes.set(id,result);
      return result;
    }
    for(const {l,r} of roots.values())shape(l,r);
    return {index,calls,relations,connectives};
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
      let text=el.textContent.trim();
      // KaTeX draws \not\models as a slash overlay and a separate ⊨.
      if(text==='\ue020'&&el.closest('.vbox')){tokens.push({s:'',slash:true});continue;}
      if(text==='⊨'&&tokens.at(-1)?.slash){
        tokens.pop();
        text='⊭';
      }
      if(el.closest('.text,.vbox')){tokens.push({s:''});continue;}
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
    // KaTeX can split a single unstyled name like Arrow into A, rro, w.
    // Join adjacent glyphs only in the function position of a call.
    for(let i=1;i<tokens.length;i++){
      if(tokens[i].s!=='(')continue;
      let j=i-1;
      while(j>0&&tokens[j].el?.classList.contains('mathnormal')&&
            tokens[j-1].el?.classList.contains('mathnormal')&&
            tokens[j].el.previousElementSibling===tokens[j-1].el)j--;
      if(j<i-1){
        const pieces=tokens.splice(j,i-j);
        tokens.splice(j,0,{s:pieces.map(t=>t.s).join(''),el:pieces[0].el,
                           parts:pieces.map(t=>t.el)});
        i=j+1;
      }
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
  function match(tokens,{index,calls,relations,connectives}){
    function bind(i,shape,l=i,r=i,scope=index){
      const entry=scope.has(shape)?scope.get(shape):names.get(shape);
      if(!entry||tokens[i].implicit)return;
      for(const el of tokens[i].parts||[tokens[i].el]){
        el.classList.add('lean-math-hint');
        for(const [name,value] of Object.entries(entry.data))if(value)el.dataset[name]=value;
        ranges.set(el,{tokens,l,r});
      }
      if(entry.locals){
        for(let j=l+1;j<=r;j++){
          const {s,el}=tokens[j], prior=ranges.get(el);
          if(entry.locals.has(s)&&(!prior||prior.l===prior.r))bind(j,s,j,j,entry.locals);
        }
      }
      return entry.shape;
    }
    // Parse only the notation we recognize. Match each subtree independently,
    // so an unsupported connective doesn't discard its well-typed operands.
    let pos=0;
    function expression(min,depth=0,inCall=false){
      if(depth>128)return null;
      const l=pos, token=tokens[pos++];
      if(!token)return null;
      let result;
      if(token.s==='('){
        result=expression(0,depth+1);
        if(tokens[pos]?.s!==')')return null;
        pos++;
      }else if(quantifier(token.s)){
        const vars=[];
        while(atom(tokens[pos]?.s||'')){
          vars.push(tokens[pos].s);
          bind(pos,tokens[pos].s);
          pos++;
          if(!inCall&&tokens[pos]?.s===','&&tokens[pos+2]?.s===',')pos++;
        }
        if(!vars.length)return null;
        let guard;
        if(vars.length===1&&boundOp(tokens[pos]?.s)){
          const op=pos++;
          const domain=expression(precedence.get(tokens[op].s)+1,depth+1,true);
          if(!domain)return null;
          guard=key(tokens[op].s,[vars[0],domain]);
          bind(op,guard,l+1,pos-1);
        }
        if(tokens[pos]?.s!==',')return null;
        pos++;
        const body=expression(0,depth+1,inCall);
        if(!body)return null;
        result=quantify(token.s,vars,body,guard);
        bind(l,result,l,pos-1);
      }else if(token.s==='¬'){
        const arg=expression(precedence.get('='),depth+1,inCall);
        if(!arg)return null;
        result=key('¬',[arg]);
        bind(l,result,l,pos-1);
      }else if(atom(token.s)){
        result=token.s;
        if(tokens[pos]?.s==='('){
          const args=[];
          do {
            pos++;
            const arg=expression(0,depth+1,true);
            if(!arg)return null;
            args.push(arg);
          }while(tokens[pos]?.s===',');
          if(tokens[pos]?.s!==')')return null;
          pos++;
          // Accept a local abbreviation only when all the ordered arguments
          // identify one call and the short name has no meaning of its own.
          const fn=calls?.get(args.join(','));
          if(fn&&head(result,args.length)===result&&!index.has(result)&&!names.has(result)&&
             fn.length>result.length&&(fn.toLowerCase().startsWith(result.toLowerCase())||
               (args.length>1&&result.length===1)))result=fn;
          result=key(result,args);
          // Carry Lean's grouping into the enclosing expression even when
          // the displayed call used an alias for an infix operator.
          const matched=bind(l,result,l,pos-1);
          if(matched)result=matched;
          else bind(l,token.s);
        }else bind(l,result);
      }else return null;
      while(result && pos<tokens.length){
        const token=tokens[pos];
        const comma=token.s===','&&!inCall;
        const s=comma?'▻':token.s;
        // In "v ⊨ A ∧ Γ ⊢ A" conjunction joins two judgments. In
        // "Γ ⊢ A ∧ B" it is part of the object-language formula.
        let level=token.level??precedence.get(s);
        if(connectives?.has(s))level=s==='∧'?4:3;
        if(!level&&relations?.has(s)&&tokens[pos+1]?.s!=='(')level=precedence.get('=');
        if(!level||level<min)break;
        const op=pos++;
        const right=expression(level+('→↔∧∨^'.includes(s)?0:1),depth+1,inCall);
        // A comma can also punctuate two independent premises. Only use
        // context extension if Lean contains this exact pair of operands.
        if(comma&&(!right||!index.has(key(s,[result,right])))){pos=op;break;}
        if(!right)return null;
        result=key(s,[result,right]);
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
    match(mathTokens(formula),scopes.get(code)||{index:names});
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
