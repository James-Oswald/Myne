import Lean
import Lake.Load.Manifest

open Lean Elab

private def encode (s : String) : String :=
  s.replace "\\" "\\\\" |>.replace "\n" "\\n" |>.replace "\r" "\\r" |>.replace "\t" "\\t"

-- Emit each constant's documentation once per file. An undocumented constant
-- can still belong to a captured group in another chapter of the document.
private structure HoverDocs where
  ids : NameMap (Nat × Option Nat) := {}
  locals : NameMap Nat := {}
  count : Nat := 0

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
private def hoverExpr (expr : Expr) (name? : Option Name) : MetaM String := do
  let e := (← instantiateMVars expr).consumeMData
  let some name := name? | return (← Meta.ppExpr e).pretty
  let name := privateToUserName name
  if !e.isApp then return name.toString
  let head (explicit : Bool) : Delab := do
    let id := mkIdent name
    if explicit then `(@$id) else `($id)
  try
    let fmt ← PrettyPrinter.ppExprWithInfos e
      (delab := delabAppCore e.getAppNumArgs head (unexpand := false))
    return fmt.fmt.pretty
  catch _ => return name.toString ++ " …"

-- Bound fields repeated across spans, keeping the head of even a very
-- large application. Proof states are stored once and need no such limit.
private def hoverField (s : String) : String :=
  let limit := 8192
  if s.utf8ByteSize <= limit then encode s else
    let stop := s.posLE ⟨limit - "…".utf8ByteSize⟩
    encode (s.extract s.startPos stop) ++ "…"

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

private def writeInfo (out : IO.FS.Handle) (env : Environment) (docs : IO.Ref HoverDocs)
    (ctx : ContextInfo) (info : Info) : IO Unit := do
  let some range := info.range? | return
  if range.start >= range.stop || info.stx.isOfKind nullKind then return
  let offsets := s!"{range.start.byteIdx}\t{range.stop.byteIdx}"
  match info with
  | .ofTermInfo ti =>
    if ti.expr.isSyntheticSorry then return
    let name? := termName? ctx ti
    -- Some backtracked terms no longer have enough context for printing.
    let (type, expr) ← try
      ti.runMetaM ctx do
        let type ← Meta.ppExpr (← instantiateMVars (← Meta.inferType ti.expr))
        let expr ← try hoverExpr ti.expr name? catch _ => pure ""
        return (type.pretty, expr)
    catch _ => return
    let (binder, id) ← if let some name := name? then do
        let (id, offset) ← docId out env docs ctx.fileMap name
        pure (offset == some range.start.byteIdx, id)
      else if let .fvar fvar := ti.expr.consumeMData then
        pure (ti.isBinder, ← localId out docs fvar)
      else pure (false, 0)
    -- In ⟨a, b⟩ Lean gives the generated constructor identifier the entire
    -- application's range. Use that identifier only as a fallback.
    let kind := if binder then "binder"
      else if ti.stx.isIdent && ti.expr.consumeMData.isConst &&
          (ti.stx.getHeadInfo matches .synthetic ..) then "head"
      else "term"
    out.putStrLn s!"MYNE_HOVER\t{kind}\t{offsets}\t{id}\t{hoverField type}\t{hoverField expr}"
  | .ofTacticInfo ti =>
    let some (mctx, goals) := proofStep? ti | return
    let state ← try ({ ctx with mctx } : ContextInfo).ppGoals goals catch _ => return
    out.putStrLn s!"MYNE_HOVER\ttactic\t{offsets}\t0\t{encode state.pretty.trimAscii.toString}"
  | _ => return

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

private def analyze (dir : System.FilePath) (mode : String) (cacheInputs : Bool)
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
    let docs ← IO.mkRef ({} : HoverDocs)
    out.putStrLn s!"MYNE_HOVER\tmodule\t{encode mainModule.toString}"
    for tree in state.commandState.infoState.trees do
      docs.modify fun d => { d with locals := {} }
      tree.visitM' (m := IO) (postNode := fun ctx info _ =>
        writeInfo out state.commandState.env docs ctx info)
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
      IO.withStdin input <| IO.withStdout (← IO.getStderr) (analyze dir mode (!line.startsWith "no-cache ") pinned last)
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
