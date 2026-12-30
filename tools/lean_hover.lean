import Lean
import Lake.Load.Manifest

open Lean Elab

private def encode (s : String) : String :=
  s.replace "\\" "\\\\" |>.replace "\n" "\\n" |>.replace "\r" "\\r" |>.replace "\t" "\\t"

-- A source term and a nested copy may have different numbers of levels left.
private abbrev TermCache := Std.HashMap (Option Nat × ExprStructEq × Array (Name × ExprStructEq)) Nat

-- Emit each constant's documentation once per file. An undocumented constant
-- can still belong to a captured group in another chapter of the document.
private structure HoverDocs where
  ids : NameMap (Nat × Option Nat) := {}
  count : Nat := 0
  values : PHashMap String Nat := {}
  valueCount : Nat := 0

-- A constant's source position identifies its defining occurrence, even for
-- constructors and notation. Keep its module and name for imported uses.
private def docId (out : IO.FS.Stream) (env : Environment) (docs : IO.Ref HoverDocs)
    (map : FileMap) (name : Name) : IO (Nat × Option Nat) := do
  if let some entry := (← docs.get).ids.find? name then return entry
  let raw := (← findSimpleDocString? env name).getD ""
  let doc ← if raw.contains "lean-manual://" then rewriteManualLinks raw else pure raw
  let doc := doc.trimAscii
  let ranges := declRangeExt.find? env name <|> declRangeExt.find? (level := .server) env name
  let mut id := 0
  let mut offset := none
  if !doc.isEmpty || ranges.isSome then
    let mod := match env.getModuleIdxFor? name with
      | some idx => env.header.moduleNames[idx]!
      | none => env.mainModule
    let mut line := 0
    if let some r := ranges then
      line := r.selectionRange.pos.line
      if mod == env.mainModule then offset := some (map.ofPosition r.selectionRange.pos).byteIdx
    id := (← docs.get).count + 1
    out.putStrLn s!"MYNE_HOVER\tdoc\t{line}\t{encode mod.toString}\t{encode name.toString}\t{encode doc.toString}"
  docs.modify fun d => { d with ids := d.ids.insert name (id, offset), count := max id d.count }
  return (id, offset)

-- Notation elaborates to an application. Recursive references still appear
-- as auxiliary locals in the info tree, even after the definition is complete.
private def termName? (ctx : ContextInfo) (ti : TermInfo) : Option Name := do
  let fn := ti.expr.consumeMData.getAppFn.consumeMData
  if let .fvar id := fn then
    let localDecl ← ti.lctx.find? id
    guard localDecl.isAuxDecl
    if let some parent := ctx.parentDecl? then
      if localDecl.userName.isSuffixOf parent then return parent
    return ctx.currNamespace ++ localDecl.userName
  fn.constName?

-- Expand only the outer notation. Let Lean choose arguments and parentheses
-- as usual, so a nested term reads e.g. Formula.conj A (B ⋎ C).
open PrettyPrinter.Delaborator in
private def hoverExpr (expr : Expr) (name? : Option Name) : MetaM Widget.CodeWithInfos := do
  let e := (← instantiateMVars expr).consumeMData
  let some name := name? | return ← Widget.ppExprTagged e
  let name := privateToUserName name
  if !e.isApp then return .text name.toString
  let head (explicit : Bool) : Delab := do
    let id ← annotateTermInfo (mkIdent name)
    if explicit then `(@$id) else `($id)
  try
    Widget.ppExprTagged e
      (delab := delabAppCore e.getAppNumArgs head (unexpand := false))
  catch _ => return .text (name.toString ++ " …")

-- Bound fields repeated across spans, keeping the head of even a very
-- large application. Proof states are stored once and need no such limit.
private def hoverField (s : String) : String :=
  let limit := 8192
  if s.utf8ByteSize <= limit then encode s else
    let stop := s.posLE ⟨limit - "…".utf8ByteSize⟩
    encode (s.extract s.startPos stop) ++ "…"

-- Lean tags the subterms of pretty-printed code with their own local contexts.
-- The offsets here index DOM strings, independently of source-file byte ranges.
-- The command-local log keeps references as small integers. Only the ordered
-- replay below assigns file-wide IDs, so scheduling never changes the HTML.
private structure HoverText where
  text : String := ""
  size : Nat := 0
  ranges : Array (Nat × Nat × Nat) := #[]
  deriving Inhabited

private def HoverText.push (s : HoverText) (text : String) : HoverText :=
  { s with text := s.text ++ text, size := s.size + Lean.String.utf16Length text }

private def HoverText.tag (s : HoverText) (start id : Nat) : HoverText :=
  if id == 0 || start == s.size then s else
    { s with ranges := s.ranges.push (start, s.size, id) }

private inductive HoverRecord where
  | doc (name : Name)
  | binder
  | value (doc : Nat) (type expr : HoverText)
  | term (index value : Nat) (kind : String) (name? : Option Name)
  | tactic (index : Nat) (goals : HoverText)

private structure HoverWriter where
  maxDepth : Option Nat
  records : IO.Ref (Array HoverRecord)
  ids : IO.Ref (NameMap Nat)
  locals : IO.Ref (NameMap Nat)
  docCount : IO.Ref Nat
  valueCount : IO.Ref Nat
  treeTerms : IO.Ref TermCache
  targetTerms : IO.Ref TermCache

private def HoverWriter.doc (w : HoverWriter) (name : Name) (isLocal := false) : IO Nat := do
  let table := if isLocal then w.locals else w.ids
  if let some id := (← table.get).find? name then return id
  let id ← w.docCount.modifyGet fun n => (n + 1, n + 1)
  table.modify (·.insert name id)
  w.records.modify (·.push (if isLocal then .binder else .doc name))
  return id

private def HoverWriter.value (w : HoverWriter) (doc : Nat) (type expr : HoverText) : IO Nat := do
  w.records.modify (·.push (.value doc type expr))
  w.valueCount.modifyGet fun n => (n + 1, n + 1)

private def ranges (s : HoverText) (values : Array Nat) : String := Id.run do
  let mut text := ""
  for (start, stop, id) in s.ranges do
    text := text ++ s!" {start} {stop} {values[id]!}"
  return text

private abbrev CommandHovers := Array HoverRecord

private structure Target where
  ctx : ContextInfo
  info : Info
  range : Syntax.Range

-- Resolve docs and definition positions in the *current* environment. A
-- preceding edit can move the definition independently of its use.
private def emitHovers (out : IO.FS.Stream) (env : Environment) (docs : IO.Ref HoverDocs)
    (map : FileMap) (targets : Array Target) (part : CommandHovers) : IO Unit := do
  let mut docIds := #[0]
  let mut values := #[0]
  for record in part do
    match record with
    | .doc name =>
      docIds := docIds.push (← docId out env docs map name).1
    | .binder =>
      let id := (← docs.get).count + 1
      out.putStrLn "MYNE_HOVER\tlocal"
      docs.modify fun d => { d with count := id }
      docIds := docIds.push id
    | .value doc type expr =>
      let data := s!"{docIds[doc]!}\t{hoverField type.text}\t{hoverField expr.text}\t{ranges type values}\t{ranges expr values}"
      if let some id := (← docs.get).values.find? data then
        values := values.push id
      else
        let id := (← docs.get).valueCount + 1
        out.putStrLn s!"MYNE_HOVER\tvalue\t{data}"
        docs.modify fun d => { d with values := d.values.insert data id, valueCount := id }
        values := values.push id
    | .term index value kind name? =>
      let some ⟨_, _, r⟩ := targets[index]? | throw (IO.userError "invalid hover target")
      let start := r.start.byteIdx
      let ids := (← docs.get).ids
      let binder := name?.bind fun name => (ids.find? name).bind Prod.snd
      let kind := if binder == some start then "binder" else kind
      out.putStrLn s!"MYNE_HOVER\t{kind}\t{start}\t{r.stop.byteIdx}\t{values[value]!}"
    | .tactic index goals =>
      let some ⟨_, _, r⟩ := targets[index]? | throw (IO.userError "invalid hover target")
      out.putStrLn s!"MYNE_HOVER\ttactic\t{r.start.byteIdx}\t{r.stop.byteIdx}\t0\t{encode goals.text}\t{ranges goals values}"

-- Only tags with visible text of their own are hover targets. Children
-- of an application own its operands, while the application owns the operator.
private def ownsText : Widget.CodeWithInfos → Bool
  | .text s => !s.trimAscii.isEmpty
  | .append ts => ts.any fun t => match t with
    | .text s => !s.trimAscii.isEmpty
    | _ => false
  | .tag .. => false

private partial def renderCode (code : Widget.CodeWithInfos)
    (visit : ContextInfo → TermInfo → IO Nat) (s : HoverText := {}) : IO HoverText := do
  match code with
  | .text text => return s.push text
  | .append children => children.foldlM (fun acc child => renderCode child visit acc) s
  | .tag tag child =>
    let start := s.size
    let s ← renderCode child visit s
    if !ownsText child then return s
    let i := tag.info.val
    let ti ← match i.info with
      | .ofDelabTermInfo t => pure t.toTermInfo
      | .ofTermInfo t => pure t
      | _ => return s
    return s.tag start (← visit i.ctx ti)

private partial def HoverWriter.term (w : HoverWriter) (ctx : ContextInfo) (ti : TermInfo)
    (depth := 1) : IO Nat := do
  let e := ti.expr.consumeMData
  -- Delaboration can reuse a fresh local ID under different binders. Follow
  -- types transitively: for (a : α), the binder for α matters as well.
  let mut fv := collectFVars {} e
  let mut i := 0
  while h : i < fv.fvarIds.size do
    if let some d := ti.lctx.find? fv.fvarIds[i] then
      fv := collectFVars fv d.type
    i := i + 1
  let vars := fv.fvarIds.filterMap ti.lctx.find?
  let remaining := w.maxDepth.map (· - depth)
  let key := (remaining, ExprStructEq.mk e, vars.map fun d => (d.userName, ExprStructEq.mk d.type))
  -- Metavariables can be assigned differently at the next source position.
  -- Still visit each node only once within this term or proof state.
  let cache := if e.hasMVar || vars.any (·.type.hasMVar) then w.targetTerms else w.treeTerms
  if let some id := (← cache.get)[key]? then return id
  let name? := termName? ctx ti
  -- Some backtracked terms no longer have enough context for printing.
  let (type, expr) ← try
    ti.runMetaM ctx do
      let ty ← instantiateMVars (← Meta.inferType ti.expr)
      let type ← try Widget.ppExprTagged ty catch _ => pure (.text (← Meta.ppExpr ty).pretty)
      let expr ← try hoverExpr ti.expr name? catch _ => pure (.text "")
      return (type, expr)
  catch _ => return 0
  let doc ← if let some name := name? then
      w.doc name
    else if let .fvar id := e then w.doc id.name true
    else pure 0
  -- Mark the in-progress value to break cycles before visiting its children.
  cache.modify (·.insert key 0)
  -- Sorts ascend indefinitely, even when the user requests full recursion.
  let annotate := fun (code : Widget.CodeWithInfos) => do
    if remaining == some 0 || (e.isSort && e != mkSort .zero) then
      return ({ text := code.stripTags } : HoverText)
    renderCode code fun subCtx sub =>
      if sub.expr.consumeMData == e then pure 0 else w.term subCtx sub (depth + 1)
  let id ← w.value doc (← annotate type) (← annotate expr)
  cache.modify (·.insert key id)
  return id

private def HoverWriter.goals (w : HoverWriter) (ctx : ContextInfo)
    (goals : List MVarId) : IO HoverText := do
  if goals.isEmpty then return { text := "no goals" }
  let visit := fun c t => w.term c t
  let mut s : HoverText := {}
  for goal in goals do
    let g ← ctx.runMetaM {} (Widget.goalToInteractive goal)
    if s.size > 0 then s := s.push "\n"
    if let some name := g.userName? then s := s.push s!"case {name}\n"
    for hyp in g.hyps do
      -- The hypothesis name opens a tooltip. Its type inside that tooltip
      -- is one level deeper than the same type printed in the proof state.
      let type ← if w.maxDepth == some 1 then pure { text := hyp.type.stripTags }
        else renderCode hyp.type (fun c t => w.term c t 2)
      for name in hyp.names, fvar in hyp.fvarIds do
        let doc ← w.doc fvar.name true
        let id ← w.value doc type { text := name }
        s := ((s.push name).tag s.size id).push " "
      s ← renderCode hyp.type visit (s.push ": ")
      if let some val := hyp.val? then s ← renderCode val visit (s.push " := ")
      s := s.push "\n"
    s ← renderCode g.type visit (s.push g.goalPrefix)
  return s

-- Lean also records states on separators, individual intro binders and
-- enclosing tactic sequences. Only "by" needs the incoming proof state.
private def proofStep? (ti : TacticInfo) : Option (MetavarContext × List MVarId) := do
  if ti.stx.isOfKind `«by» then return (ti.mctxBefore, ti.goalsBefore)
  guard (!ti.stx.isAtom && !ti.stx.isIdent)
  guard (ti.elaborator != `Lean.Elab.Tactic.evalWithAnnotateState)
  match ti.stx.getKind with
  | `Lean.cdotTk | `Lean.Parser.Term.hole | `Lean.Parser.Term.byTactic
  | `Lean.Parser.Tactic.tacticSeq | `Lean.Parser.Tactic.tacticSeq1Indented => none
  | _ => some (ti.mctxAfter, ti.goalsAfter)

private def hoverRange? (info : Info) : Option Syntax.Range := do
  match info with
  | .ofTermInfo ti => guard (!ti.expr.isSyntheticSorry)
  | .ofTacticInfo ti => guard (proofStep? ti).isSome
  | _ => none
  let range ← info.range?
  guard (range.start < range.stop && !info.stx.isOfKind nullKind)
  return range

private def writeInfo (w : HoverWriter) (ctx : ContextInfo) (info : Info)
    (index : Nat) : IO Unit := do
  match info with
  | .ofTermInfo ti =>
    let id ← w.term ctx ti
    if id == 0 then return
    let name? := termName? ctx ti
    let binder := name?.isNone && ti.isBinder && ti.expr.consumeMData.isFVar
    -- In ⟨a, b⟩ Lean gives the generated constructor identifier the entire
    -- application's range. Use that identifier only as a fallback.
    let kind := if binder then "binder"
      else if ti.stx.isOfKind ``Lean.Parser.Term.app &&
          (ti.stx.getHeadInfo matches .original ..) then "app"
      else if ti.stx.isIdent && ti.expr.consumeMData.isConst &&
          (ti.stx.getHeadInfo matches .synthetic ..) then "head"
      else "term"
    w.records.modify (·.push (.term index id kind name?))
  | .ofTacticInfo ti =>
    let some (mctx, goals) := proofStep? ti | return
    let ctx := { ctx with mctx }
    let state ← try w.goals ctx goals catch _ =>
      try pure { text := (← ctx.ppGoals goals).pretty.trimAscii.toString } catch _ => return
    w.records.modify (·.push (.tactic index state))
  | _ => return

-- A changed tactic can shift every subsequent source position. Permit reuse
-- past a change only when it is confined to a theorem proof. Changes to
-- notation, options, imports, definitions etc. invalidate the remaining file.
private def proofRange? (cmd : Syntax) : Option Syntax.Range := do
  let decl := cmd[1]
  -- Mathlib and Batteries parse lemma with the same grouped arguments.
  guard ((cmd.isOfKind ``Parser.Command.declaration && decl.isOfKind ``Parser.Command.theorem) ||
    cmd.isOfKind `lemma || cmd.isOfKind `Batteries.Tactic.Lemma.lemmaCmd)
  guard (decl[3].isOfKind ``Parser.Command.declValSimple)
  decl[3][1].getRange?

private def changedProof? (old new : IncrementalState) : Option Nat := do
  guard (old.commands.size == new.commands.size)
  let a := old.inputCtx.inputString
  let b := new.inputCtx.inputString
  let first := a.firstDiffPos b
  for x in old.commands, y in new.commands, i in [:old.commands.size] do
    let some r := proofRange? x | continue
    if r.start ≤ first && first ≤ r.stop then
      let s ← proofRange? y
      guard (s.start == r.start && first ≤ s.stop)
      guard (String.Pos.Raw.extract a r.stop a.rawEndPos ==
             String.Pos.Raw.extract b s.stop b.rawEndPos)
      -- Even an opaque theorem can have an inferred part of its signature.
      old.commandState.env.constants.map₂.forM fun name info => do
        -- Tactic-generated auxiliary proofs can come and go.
        if name.isInternal && (declRangeExt.find? old.commandState.env name).isNone then return
        let other ← new.commandState.env.find? name
        guard (Expr.equal info.type other.type)
      return i
  none

-- Compare the inputs to pretty-printing, including goal-local assignments.
-- Never reuse a later command solely because its source text is unchanged.
private structure LocalInput where
  id : FVarId
  name : Name
  kind : LocalDeclKind
  binder : BinderInfo
  type : ExprStructEq
  value : Option ExprStructEq
  deriving BEq

private def resolved (mctx : MetavarContext) (e : Expr) : ExprStructEq :=
  ⟨(instantiateMVarsCore mctx e).1⟩

private def localInputs (mctx : MetavarContext) (lctx : LocalContext) : Array LocalInput :=
  lctx.foldl (init := #[]) fun acc d => acc.push
    ⟨d.fvarId, d.userName, d.kind, d.binderInfo, resolved mctx d.type, (d.value? true).map (resolved mctx)⟩

private inductive TargetInput where
  | term (raw expr : ExprStructEq) (locals : Array LocalInput) (binder : Bool) (head : Option Name)
  | tactic (goals : List (Name × ExprStructEq × Array LocalInput))
  deriving BEq

private structure HoverInput where
  kind : Name
  original : Bool
  synthetic : Bool
  options : Options
  ns : Name
  opens : List OpenDecl
  parent : Option Name
  target : TargetInput
  deriving BEq

private def input? (target : Target) : Option HoverInput := do
  let ⟨ctx, info, _⟩ := target
  let val ← match info with
    | .ofTermInfo ti =>
      pure <| TargetInput.term ⟨ti.expr⟩ (resolved ctx.mctx ti.expr)
        (localInputs ctx.mctx ti.lctx) ti.isBinder (termName? ctx ti)
    | .ofTacticInfo ti =>
      let (mctx, ids) ← proofStep? ti
      let goals ← ids.mapM fun id => do
        let g ← mctx.findDecl? id
        return (g.userName, resolved mctx g.type, localInputs mctx g.lctx)
      pure <| TargetInput.tactic goals
    | _ => none
  let head := info.stx.getHeadInfo
  return ⟨info.stx.getKind, head matches .original .., head matches .synthetic ..,
    ctx.options, ctx.currNamespace, ctx.openDecls, ctx.parentDecl?, val⟩

private def sameInputs (a b : Array Target) : Bool := Id.run do
  if a.size != b.size then return false
  for x in a, y in b do
    let some input := input? x | return false
    if some input != input? y then return false
  return true

-- Use fresh source ranges even on a cache hit. Section variables can point
-- outside the declaration, so a single byte delta is insufficient.
private def targetsOf (blocks : Array Syntax.Range) (tree : InfoTree) : IO (Array Target) := do
  let targets ← IO.mkRef #[]
  tree.visitM' (m := IO) (postNode := fun ctx info _ => do
    let some r := hoverRange? info | return
    -- The source blocks are sorted and disjoint. Filter before pretty-printing
    -- terms or proof states, including in files that also contain an appendix.
    let some block := blocks.binSearch r (fun a b => a.stop <= b.start) | return
    unless block.includes r do return
    targets.modify (·.push (⟨ctx, info, r⟩ : Target)))
  targets.get

-- The ID map is persistent. Retaining its root at each command lets an
-- unchanged prefix resume exactly where the previous serialization left off.
private structure SavedCommand where
  records : CommandHovers
  bytes : ByteArray
  docs : HoverDocs

private structure SavedFile where
  state : IncrementalState
  mode : String
  header : String
  blocks : Array Syntax.Range
  commands : Array SavedCommand

private def renderTree (targets : Array Target) (maxDepth : Option Nat) (tick : IO Unit) :
    IO CommandHovers := do
  let w : HoverWriter := ⟨maxDepth, ← IO.mkRef #[], ← IO.mkRef {}, ← IO.mkRef {}, ← IO.mkRef 0,
    ← IO.mkRef 0, ← IO.mkRef {}, ← IO.mkRef {}⟩
  for target in targets, index in [:targets.size] do
    w.targetTerms.set {}
    writeInfo w target.ctx target.info index
    tick
  w.records.get

private def renderMissing (targets : Array (Array Target)) (jobs : Array Nat)
    (parts : Array CommandHovers) (parallel : Bool) (maxDepth : Option Nat) (tick : IO Unit) :
    IO (Array CommandHovers) := do
  let mut parts := parts
  -- The C scheduler grants this worker the second slot only for a
  -- single-file batch. Each task owns its term caches and its output.
  let next ← Std.Mutex.new 0
  let run := do
    let mut results := #[]
    repeat
      let j ← next.atomically (m := IO) (modifyGet fun n => (n, n + 1))
      let some i := jobs[j]? | break
      let part ← renderTree targets[i]! maxDepth tick
      results := results.push (i, part)
    pure results
  if parallel && jobs.size > 1 then
    let extra ← IO.asTask run
    let primary ← try run finally discard (IO.wait extra)
    for (i, part) in primary do parts := parts.set! i part
    for (i, part) in (← IO.ofExcept extra.get) do parts := parts.set! i part
  else
    for (i, part) in (← run) do parts := parts.set! i part
  return parts

private def writeHovers (out : IO.FS.Handle) (reply : IO.FS.Stream)
    (state : IncrementalState) (blocks : Array Syntax.Range) (prev : Option SavedFile)
    (watch parallel : Bool) (maxDepth : Option Nat) :
    IO (Array SavedCommand) := do
  let trees := state.commandState.infoState.trees.toArray
  let old := prev.map (·.state.commandState.infoState.trees.toArray) |>.getD #[]
  let proof := prev.bind fun p => do
    guard (old.size == trees.size && trees.size == state.commands.size)
    changedProof? p.state state
  let oldBlocks := prev.map (·.blocks) |>.getD #[]
  let sameBlocks := blocks == oldBlocks
  let targets ← trees.mapM (targetsOf blocks)
  let mut parts := #[]
  let mut jobs := #[]
  let mut total := 0
  let mut reused := 0
  let mut unchanged := 0
  for i in [:trees.size] do
    let count := targets[i]!.size
    if let some before := old[i]? then
      if let some prior := prev.bind (·.commands[i]?) then
        let hit ← if unsafe ptrEq before trees[i]! then do
            -- An include can move into an appendix without changing Lean's tree.
            let same ← if sameBlocks then pure true else do
              let previous ← targetsOf oldBlocks before
              pure (previous.map (·.range) == targets[i]!.map (·.range))
            if same && i == unchanged && proof.any (i < ·) then unchanged := i + 1
            pure same
          else if proof.any (· < i) then sameInputs targets[i]! <$> targetsOf oldBlocks before
          else pure false
        if hit then
          reused := reused + count
          parts := parts.push prior.records
          continue
    parts := parts.push #[]
    if count > 0 then
      jobs := jobs.push i
      total := total + count
  if reused > 0 then
    reply.putStrLn s!"MYNE_REUSED\t{reused}"
    reply.flush
  let report := fun (done : Nat) => do
    reply.putStrLn s!"MYNE_HOVERS\t{done}\t{total}"
    reply.flush
  if total > 0 then report 0
  let progress ← Std.Mutex.new (0, ← IO.monoMsNow)
  let tick := progress.atomically (m := IO) do
    let (n, last) ← get
    let now ← IO.monoMsNow
    if n + 1 < total && now - last >= 200 then
      report (n + 1)
      set (n + 1, now)
    else
      set (n + 1, last)
  parts ← renderMissing targets jobs parts parallel maxDepth tick
  let docs ← IO.mkRef ({} : HoverDocs)
  let mut encoded := #[]
  for part in parts, inputs in targets, i in [:parts.size] do
    if i < unchanged then
      if let some saved := prev.bind (·.commands[i]?) then
        out.write saved.bytes
        docs.set saved.docs
        encoded := encoded.push saved
        continue
    if watch then
      let buffer ← IO.mkRef {}
      emitHovers (.ofBuffer buffer) state.commandState.env docs state.inputCtx.fileMap inputs part
      let bytes := (← buffer.get).data
      out.write bytes
      encoded := encoded.push (⟨part, bytes, ← docs.get⟩ : SavedCommand)
    else
      emitHovers (.ofHandle out) state.commandState.env docs state.inputCtx.fileMap inputs part
  if total > 0 then report total
  return encoded

-- The executable and manifest are tracked separately. Only Git checkouts pinned
-- by Lake are immutable here; path dependencies still contribute actual files.
private def pinnedRoots (cwd : System.FilePath) : IO (Array String) := do
  let prefixOf := fun (p : System.FilePath) =>
    p.normalize.toString ++ System.FilePath.pathSeparator.toString
  let mut roots := #[prefixOf (← getLibDir (← getBuildDir))]
  let some manifest ← (Lake.Manifest.load? (cwd / "lake-manifest.json") <|> pure none)
    | return roots
  let some packages := manifest.packagesDir? | return roots
  for entry in manifest.packages do
    if let .git _ _ _ subDir := entry.src then
      let checkout := cwd / packages / entry.name.toString (escape := false)
      let package := subDir.map (checkout / ·) |>.getD checkout
      roots := roots.push (prefixOf (package / ".lake/build/lib/lean"))
  return roots

private structure ImportedHeader where
  imports : Array Import
  isModule : Bool
  env : Environment

private def loadHeader (header : HeaderSyntax) (opts : Options) (messages : MessageLog)
    (inputCtx : Parser.InputContext) (mainModule : Name) (cacheInputs : Bool)
    (last : IO.Ref (Option ImportedHeader)) : IO (Environment × MessageLog) := do
  -- Reuse only the environment before any source commands ran. A different
  -- import order, modifier, or module visibility requires a fresh environment.
  if cacheInputs then
    if let some prev ← last.get then
      if prev.isModule == header.isModule && prev.imports == header.imports then
        let env := prev.env.setMainModule mainModule
        -- Older Lean releases don't expose the per-file header checks. Use
        -- their ordinary frontend rather than dropping a diagnostic on a hit.
        let checked : IO (Environment × MessageLog) := by
          first
          | exact pure (env, checkModuleNamePortability mainModule inputCtx header.startPos
              (checkDeprecatedImports env header.imports opts inputCtx header.startPos messages
                (headerStx? := header)))
          | exact processHeader header opts messages inputCtx (mainModule := mainModule)
        return ← checked
  last.set none
  let (env, msgs) ← processHeader header opts messages inputCtx (mainModule := mainModule)
  if cacheInputs && !msgs.hasErrors then
    last.set (some ⟨header.imports, header.isModule, env⟩)
  return (env, msgs)

private def analyze (saved : IO.Ref (Option SavedFile)) (watch parallel : Bool)
    (dir : System.FilePath) (reply : IO.FS.Stream) (mode : String) (cacheInputs : Bool)
    (lines : List (Nat × Nat)) (maxDepth : Option Nat)
    (pinned : Array String) (last : IO.Ref (Option ImportedHeader)) : IO UInt32 := do
  -- Loading imported parser and elaborator extensions requires the ordinary
  -- Lean frontend initializer setup, including when Init is the only import.
  unsafe Lean.enableInitializersExecution
  let original ← IO.FS.readFile (dir / "original")
  let input ← IO.FS.readFile (dir / "snapshot")
  let inputCtx := Parser.mkInputContext input original
  let opts := Elab.inServer.set (Elab.async.set {} false) (mode != "deps")
  let (header, parserState, messages) ← Parser.parseHeader inputCtx
  -- Use Lake's source roots so the module name matches imported references.
  -- Standalone files and book roots may live outside every library.
  let srcPath ← getSrcSearchPath
  let mainModule ← (← searchModuleNameOfFileName original srcPath).getDM
    (moduleNameOfFileName original none)
  let (env, messages) ← loadHeader header opts messages inputCtx mainModule cacheInputs last
  if messages.hasErrors then
    for message in messages.toList do
      IO.eprint (← message.toString)
    return 1
  let headerText := String.Pos.Raw.extract inputCtx.inputString 0 parserState.pos
  let prev := (← saved.get).filter fun p =>
    watch && cacheInputs && p.mode == mode && p.state.inputCtx.fileName == original &&
    p.header == headerText
  saved.set none
  let state ← IO.processCommandsIncrementally inputCtx parserState (Command.mkState env messages opts)
    (prev.map (·.state))
  let messages := state.commandState.messages
  if messages.hasErrors then
    for message in messages.toList do
      IO.eprint (← message.toString)
    return 1
  let out ← IO.FS.Handle.mk (dir / "records") .write
  if cacheInputs then
    let cwd ← IO.currentDir
    out.putStrLn s!"MYNE_INPUT\t{← IO.appPath}"
    -- Lean resolves modules with the same root name from the same search path
    -- entry. Classify each pinned namespace once, even for a large import closure.
    let mut pinnedNames : NameSet := {}
    for mod in env.header.moduleNames do
      if pinnedNames.contains mod.getRoot then continue
      let obj := cwd / (← findOLean mod)
      let path := obj.normalize
      if pinned.any (fun root => path.toString.startsWith root) && !path.components.contains ".." then
        pinnedNames := pinnedNames.insert mod.getRoot
        continue
      out.putStrLn s!"MYNE_IMPORT\t{obj}"
      -- Lake can put a package's source and build tree in different directories.
      if let some src ← srcPath.findModuleWithExt "lean" mod then
        out.putStrLn s!"MYNE_INPUT\t{cwd / src}"
  let mut hovers := #[]
  let blocks := lines.toArray.map fun (first, last) =>
    (⟨inputCtx.fileMap.lineStart first, inputCtx.fileMap.lineStart (last + 1)⟩ : Syntax.Range)
  let blocks := blocks.qsort (fun a b => a.start < b.start)
  -- Main-text hovers can refer to declarations in a dependencies-only file.
  out.putStrLn s!"MYNE_MODULE\t{encode mainModule.toString}"
  if mode != "deps" then
    hovers ← writeHovers out reply state blocks prev watch parallel maxDepth
  if mode != "hover" then
    let env := state.commandState.env
    -- map₂ contains this module's declarations; map₁ contains its imports.
    env.constants.map₂.forM fun name constant => do
      out.putStrLn s!"MYNE_DECL\t{name}"
      for dependency in constant.getUsedConstantsAsSet do
        out.putStrLn s!"MYNE_EDGE\t{name}\t{dependency}"
  out.flush
  if watch && cacheInputs then saved.set (some ⟨state, mode, headerText, blocks, hovers⟩)
  return 0

-- Only the primary watch worker retains one file and its command snapshots.
-- EOF on the control pipe also handles a lost parent.
def main (args : List String) : IO UInt32 := do
  let [dir, depth] := args | throw (IO.userError "expected worker directory and hover depth")
  let maxDepth := depth.toNat?  -- -1 selects full recursion.
  let control ← IO.getStdin
  let reply ← IO.getStdout
  let cwd ← IO.currentDir
  let pinned ← pinnedRoots cwd
  let last ← IO.mkRef none
  let saved ← IO.mkRef none
  repeat
    let line ← control.getLine
    if line.isEmpty then break
    let fields := line.splitOn " "
    let lines := fields.filterMap fun field => do
      let [first, last] := field.splitOn "-" | none
      return (← first.toNat?, ← last.toNat?)
    let request := fields.getLast!
    let mode := if request.startsWith "both" then "both" else if request.startsWith "deps" then "deps" else "hover"
    let rc ← try
      IO.Process.setCurrentDir cwd
      let input := IO.FS.Stream.ofBuffer (← IO.mkRef {})
      IO.withStdin input <| IO.withStdout (← IO.getStderr)
        (analyze saved (fields.contains "watch") (fields.contains "parallel")
          dir reply mode (!fields.contains "no-cache") lines maxDepth pinned last)
    catch e =>
      IO.eprintln e
      pure 1
    reply.putStrLn (if rc == 0 then "MYNE_OK" else "MYNE_ERROR")
    reply.flush
  -- Watch mode is often terminated by a signal; the control pipe then closes
  -- even when the parent does not get to run its normal cleanup.
  for file in ["original", "snapshot", "records", "analysis.lean"] do
    try IO.FS.removeFile (System.FilePath.mk dir / file) catch _ => pure ()
  try IO.FS.removeDir dir catch _ => pure ()
  return 0
