/--
@name Conjunction commutes
@nl If $P$ and $Q$ hold, so do $Q$ and $P$.
@formula P \land Q \to Q \land P
@proof Take the right conjunct first,
then the left.
-/
theorem swapAnd (P Q : Prop) :
    P ∧ Q → Q ∧ P := by
  intro h
  constructor
  · exact h.right
  · exact h.left
