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

def main (args : List String) : IO UInt32 := do
  let [snapshot, original, destination, deps] := args
    | throw (IO.userError "expected source snapshot, original filename, destination and dependency mode")
  -- Loading imported parser and elaborator extensions requires the ordinary
  -- Lean frontend initializer setup, including when Init is the only import.
  unsafe Lean.enableInitializersExecution
  let input ← IO.FS.readFile snapshot
  let inputCtx := Parser.mkInputContext input original
  let opts := Elab.async.set {} false
  let (header, parserState, messages) ← Parser.parseHeader inputCtx
  let mainModule ← moduleNameOfFileName original none
  let (env, messages) ← processHeader header opts messages inputCtx (mainModule := mainModule)
  let state ← IO.processCommands inputCtx parserState (Command.mkState env messages opts)
  let messages := state.commandState.messages
  if messages.hasErrors then
    for message in messages.toList do
      IO.eprint (← message.toString)
    return 1
  let out ← IO.FS.Handle.mk destination .write
  for tree in state.commandState.infoState.trees do
    tree.visitM' (m := IO) (postNode := fun ctx info _ => writeInfo out ctx info)
  if deps == "deps" then
    let env := state.commandState.env
    for (name, constant) in env.constants do
      if !env.isImportedConst name then
        out.putStrLn s!"MYNE_DECL\t{name}"
        for dependency in constant.getUsedConstantsAsSet do
          out.putStrLn s!"MYNE_EDGE\t{name}\t{dependency}"
  return 0
