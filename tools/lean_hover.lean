import Lean
import Lake.Load.Manifest

open Lean Elab

private def encode (s : String) : String :=
  s.replace "\\" "\\\\" |>.replace "\n" "\\n" |>.replace "\r" "\\r" |>.replace "\t" "\\t"

private abbrev TermCache := Std.HashMap (ExprStructEq × Array (Name × ExprStructEq)) Nat

-- Emit each constant's documentation once per file. An undocumented constant
-- can still belong to a captured group in another chapter of the document.
private structure HoverDocs where
  ids : NameMap (Nat × Option Nat) := {}
  locals : NameMap Nat := {}
  count : Nat := 0
  values : Std.HashMap String Nat := {}

-- A constant's source position identifies its defining occurrence, even for
-- constructors and notation. Keep its module and name for imported uses.
private def docId (out : IO.FS.Handle) (env : Environment) (docs : IO.Ref HoverDocs)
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

-- Local variables are identified by Lean, never by their printed spelling.
private def localId (out : IO.FS.Handle) (docs : IO.Ref HoverDocs) (fvar : FVarId) : IO Nat := do
  if let some id := (← docs.get).locals.find? fvar.name then return id
  let id := (← docs.get).count + 1
  out.putStrLn "MYNE_HOVER\tlocal"
  docs.modify fun d => { d with locals := d.locals.insert fvar.name id, count := id }
  return id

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
private structure HoverText where
  text : String := ""
  size : Nat := 0
  ranges : String := ""
  deriving Inhabited

private def HoverText.push (s : HoverText) (text : String) : HoverText :=
  { s with text := s.text ++ text, size := s.size + Lean.String.utf16Length text }

private def HoverText.tag (s : HoverText) (start id : Nat) : HoverText :=
  if id == 0 || start == s.size then s else
    { s with ranges := s.ranges ++ s!" {start} {s.size} {id}" }

private structure HoverWriter where
  out : IO.FS.Handle
  env : Environment
  docs : IO.Ref HoverDocs
  map : FileMap
  treeTerms : IO.Ref TermCache
  targetTerms : IO.Ref TermCache

-- Write a value once, after its children. The same local or constant can
-- occur many times across successive goals, types and expressions.
private def HoverWriter.value (w : HoverWriter) (doc : Nat) (type expr : HoverText) : IO Nat := do
  let data := s!"{doc}\t{hoverField type.text}\t{hoverField expr.text}\t{type.ranges}\t{expr.ranges}"
  if let some id := (← w.docs.get).values[data]? then return id
  let id := (← w.docs.get).values.size + 1
  w.out.putStrLn s!"MYNE_HOVER\tvalue\t{data}"
  w.docs.modify fun d => { d with values := d.values.insert data id }
  return id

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
    (depth := 0) : IO Nat := do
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
  let key := (ExprStructEq.mk e, vars.map fun d => (d.userName, ExprStructEq.mk d.type))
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
      Prod.fst <$> docId w.out w.env w.docs w.map name
    else if let .fvar id := e then localId w.out w.docs id
    else pure 0
  -- Mark the in-progress value to break cycles before visiting its children.
  cache.modify (·.insert key 0)
  -- Sorts ascend indefinitely. Avoid re-entering the expression being
  -- described, and bound expansion of pathological custom delaborators.
  let annotate := fun (code : Widget.CodeWithInfos) => do
    if (e.isSort && e != mkSort .zero) || depth >= 16 then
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
      let type ← renderCode hyp.type visit
      for name in hyp.names, fvar in hyp.fvarIds do
        let doc ← localId w.out w.docs fvar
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
    (range : Syntax.Range) : IO Unit := do
  let offsets := s!"{range.start.byteIdx}\t{range.stop.byteIdx}"
  match info with
  | .ofTermInfo ti =>
    let id ← w.term ctx ti
    if id == 0 then return
    let ids := (← w.docs.get).ids
    let binder := match termName? ctx ti with
      | some name => (ids.find? name).bind Prod.snd == some range.start.byteIdx
      | none => ti.isBinder && ti.expr.consumeMData.isFVar
    -- In ⟨a, b⟩ Lean gives the generated constructor identifier the entire
    -- application's range. Use that identifier only as a fallback.
    let kind := if binder then "binder"
      else if ti.stx.isOfKind ``Lean.Parser.Term.app &&
          (ti.stx.getHeadInfo matches .original ..) then "app"
      else if ti.stx.isIdent && ti.expr.consumeMData.isConst &&
          (ti.stx.getHeadInfo matches .synthetic ..) then "head"
      else "term"
    w.out.putStrLn s!"MYNE_HOVER\t{kind}\t{offsets}\t{id}"
  | .ofTacticInfo ti =>
    let some (mctx, goals) := proofStep? ti | return
    let ctx := { ctx with mctx }
    let state ← try w.goals ctx goals catch _ =>
      try pure { text := (← ctx.ppGoals goals).pretty.trimAscii.toString } catch _ => return
    w.out.putStrLn s!"MYNE_HOVER\ttactic\t{offsets}\t0\t{encode state.text}\t{state.ranges}"
  | _ => return

-- Count source terms and proof steps in the already elaborated trees. Recursive
-- tooltip values share work and have no predictable total of their own.
private def writeHovers (out : IO.FS.Handle) (reply : IO.FS.Stream) (state : Command.State) : IO Unit := do
  let trees := state.infoState.trees
  let total := trees.foldl (init := 0) fun n tree =>
    tree.foldInfo (fun _ info n => if (hoverRange? info).isSome then n + 1 else n) n
  if total == 0 then return
  let report := fun (done : Nat) => do
    reply.putStrLn s!"MYNE_HOVERS\t{done}\t{total}"
    reply.flush
  report 0
  let docs ← IO.mkRef ({} : HoverDocs)
  let completed ← IO.mkRef 0
  let lastUpdate ← IO.mkRef (← IO.monoMsNow)
  for tree in trees do
    docs.modify fun d => { d with locals := {} }
    let treeTerms ← IO.mkRef ({} : TermCache)
    tree.visitM' (m := IO) (postNode := fun ctx info _ => do
      let some range := hoverRange? info | return
      let w := ⟨out, state.env, docs, ctx.fileMap, treeTerms, ← IO.mkRef {}⟩
      writeInfo w ctx info range
      let done ← completed.modifyGet fun n => (n + 1, n + 1)
      let now ← IO.monoMsNow
      if done < total && now - (← lastUpdate.get) >= 200 then
        report done
        lastUpdate.set now)
  report total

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

private def analyze (dir : System.FilePath) (reply : IO.FS.Stream) (mode : String) (cacheInputs : Bool)
    (pinned : Array String) (last : IO.Ref (Option ImportedHeader)) : IO UInt32 := do
  -- Loading imported parser and elaborator extensions requires the ordinary
  -- Lean frontend initializer setup, including when Init is the only import.
  unsafe Lean.enableInitializersExecution
  let original ← IO.FS.readFile (dir / "original")
  let input ← IO.FS.readFile (dir / "snapshot")
  let inputCtx := Parser.mkInputContext input original
  let opts := Elab.inServer.set (Elab.async.set {} false) (mode != "deps")
  let (header, parserState, messages) ← Parser.parseHeader inputCtx
  let mainModule ← moduleNameOfFileName original none
  let (env, messages) ← loadHeader header opts messages inputCtx mainModule cacheInputs last
  if messages.hasErrors then
    for message in messages.toList do
      IO.eprint (← message.toString)
    return 1
  let state ← IO.processCommands inputCtx parserState (Command.mkState env messages opts)
  let messages := state.commandState.messages
  if messages.hasErrors then
    for message in messages.toList do
      IO.eprint (← message.toString)
    return 1
  let out ← IO.FS.Handle.mk (dir / "records") .write
  if cacheInputs then
    let cwd ← IO.currentDir
    let srcPath ← getSrcSearchPath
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
  if mode != "deps" then
    out.putStrLn s!"MYNE_HOVER\tmodule\t{encode mainModule.toString}"
    writeHovers out reply state.commandState
  if mode != "hover" then
    let env := state.commandState.env
    -- map₂ contains this module's declarations; map₁ contains its imports.
    env.constants.map₂.forM fun name constant => do
      out.putStrLn s!"MYNE_DECL\t{name}"
      for dependency in constant.getUsedConstantsAsSet do
        out.putStrLn s!"MYNE_EDGE\t{name}\t{dependency}"
  out.flush
  return 0

-- Each request has a fresh command state. Keep at most one import environment.
-- EOF on the control pipe also handles a lost parent.
def main (args : List String) : IO UInt32 := do
  let [dir] := args | throw (IO.userError "expected worker directory")
  let control ← IO.getStdin
  let reply ← IO.getStdout
  let cwd ← IO.currentDir
  let pinned ← pinnedRoots cwd
  let last ← IO.mkRef none
  repeat
    let line ← control.getLine
    if line.isEmpty then break
    let request := (line.splitOn " ").getLast!
    let mode := if request.startsWith "both" then "both" else if request.startsWith "deps" then "deps" else "hover"
    let rc ← try
      IO.Process.setCurrentDir cwd
      let input := IO.FS.Stream.ofBuffer (← IO.mkRef {})
      IO.withStdin input <| IO.withStdout (← IO.getStderr)
        (analyze dir reply mode (!line.startsWith "no-cache ") pinned last)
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
