import Lean

open Lean Elab

private def encode (s : String) : String :=
  s.replace "\\" "\\\\" |>.replace "\n" "\\n" |>.replace "\r" "\\r" |>.replace "\t" "\\t"

private def writeInfo (out : IO.FS.Handle) (ctx : ContextInfo) (info : Info) : IO Unit := do
  let some range := info.range? | return
  if range.start >= range.stop || info.stx.isOfKind nullKind then return
  let data ← try
    match info with
    | .ofTermInfo ti =>
      if ti.expr.isSyntheticSorry then pure none else
      let type ← ti.runMetaM ctx do
        Meta.ppExpr (← instantiateMVars (← Meta.inferType ti.expr))
      pure (some ("term", type.pretty))
    | .ofTacticInfo ti =>
      if ti.elaborator == `Lean.Elab.Tactic.evalWithAnnotateState then pure none else
      let goals ← ({ ctx with mctx := ti.mctxAfter } : ContextInfo).ppGoals ti.goalsAfter
      pure (some ("tactic", goals.pretty))
    | _ => pure none
    catch _ => pure none -- Some backtracked terms no longer have enough context for printing.
  if let some (kind, contents) := data then
    if contents.utf8ByteSize <= 8192 then
      out.putStrLn s!"MYNE_HOVER\t{kind}\t{range.start.byteIdx}\t{range.stop.byteIdx}\t{encode contents}"

private def analyze (dir : System.FilePath) (mode : String) (cacheInputs : Bool) : IO UInt32 := do
  -- Loading imported parser and elaborator extensions requires the ordinary
  -- Lean frontend initializer setup, including when Init is the only import.
  unsafe Lean.enableInitializersExecution
  let original ← IO.FS.readFile (dir / "original")
  let input ← IO.FS.readFile (dir / "snapshot")
  let inputCtx := Parser.mkInputContext input original
  let opts := Elab.async.set {} false
  let (header, parserState, messages) ← Parser.parseHeader inputCtx
  let mainModule ← moduleNameOfFileName original none
  let (env, messages) ← processHeader header opts messages inputCtx (mainModule := mainModule)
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
    for mod in env.header.moduleNames do
      let obj := cwd / (← findOLean mod)
      out.putStrLn s!"MYNE_IMPORT\t{obj}"
      -- Lake can put a package's source and build tree in different directories.
      if obj.normalize.toString.startsWith (cwd.normalize.toString ++ System.FilePath.pathSeparator.toString)
          && !obj.components.contains "packages" then
        if let some src ← srcPath.findWithExt "lean" mod then
          out.putStrLn s!"MYNE_INPUT\t{cwd / src}"
  if mode != "deps" then
    for tree in state.commandState.infoState.trees do
      tree.visitM' (m := IO) (postNode := fun ctx info _ => writeInfo out ctx info)
  if mode != "hover" then
    let env := state.commandState.env
    -- map₂ contains this module's declarations; map₁ contains its imports.
    env.constants.map₂.forM fun name constant => do
      out.putStrLn s!"MYNE_DECL\t{name}"
      for dependency in constant.getUsedConstantsAsSet do
        out.putStrLn s!"MYNE_EDGE\t{name}\t{dependency}"
  out.flush
  return 0

-- Each request has its own source, module environment and output file. Only the
-- toolchain process is shared. EOF on the control pipe also handles a lost parent.
def main (args : List String) : IO UInt32 := do
  let [dir] := args | throw (IO.userError "expected worker directory")
  let control ← IO.getStdin
  let reply ← IO.getStdout
  let cwd ← IO.currentDir
  repeat
    let line ← control.getLine
    if line.isEmpty then break
    let request := (line.splitOn " ").getLast!
    let mode := if request.startsWith "both" then "both" else if request.startsWith "deps" then "deps" else "hover"
    let rc ← try
      IO.Process.setCurrentDir cwd
      let input := IO.FS.Stream.ofBuffer (← IO.mkRef {})
      IO.withStdin input <| IO.withStdout (← IO.getStderr) (analyze dir mode (!line.startsWith "no-cache "))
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
