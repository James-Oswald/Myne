/-!
## Formulas and truth

We distinguish a formula from a claim about its truth.
We write $A \to B$ for an object-language
formula and $P \Rightarrow Q$ for an implication about formulas.
-/

namespace Propositional

/-!
@capture block
@name Formulas
@nl For every natural number $i$ there is a distinct atom $p_i$.
The following grammar generates all finite formulas.
@formula
$$A,B ::= p_i \mid \bot \mid (A \land B) \mid (A \lor B)
  \mid (A \to B)$$
-/
inductive Formula where
  | atom : Nat → Formula
  | bot : Formula
  | conj : Formula → Formula → Formula
  | disj : Formula → Formula → Formula
  | impl : Formula → Formula → Formula

open Formula
scoped notation "⊥" => Formula.bot
scoped infixr:55 " ⋏ " => Formula.conj
scoped infixr:53 " ⋎ " => Formula.disj
scoped infixr:51 " ⟶ " => Formula.impl
--myne:end

/--
@name Negation
@nl To refute a formula is to derive absurdity from it.
@formula $$\neg A := A \to \bot$$
-/
def neg (A : Formula) : Formula := A ⟶ ⊥
scoped prefix:60 "∼" => neg

/-!
@capture block
@name Contexts
@nl A context is a set of formulas. The empty context contains
no assumptions. Inclusion means that every assumption in the
first context also belongs to the second.
@formula
$$\begin{aligned}
\Gamma &\in \mathcal P(\mathrm{Form}) \\
A &\notin \varnothing \\
\Gamma \subseteq \Delta &\iff \forall A \in \Gamma,\ A \in \Delta
\end{aligned}$$
-/
abbrev Context := Formula → Prop

scoped instance : Membership Formula Context where
  mem Γ A := Γ A

scoped instance : EmptyCollection Context where
  emptyCollection _ := False

scoped instance : HasSubset Context where
  Subset Γ Δ := ∀ {A}, A ∈ Γ → A ∈ Δ
--myne:end

/--
@name Extending a context
@nl A comma adds one assumption. Order and multiplicity play no role.
@formula $$\Gamma,A := \Gamma \cup \{A\}$$
-/
def extend (Γ : Context) (A : Formula) : Context :=
  λ B => B = A ∨ B ∈ Γ
scoped infixl:48 " ▻ " => extend

/--
@name Valuation
@nl A valuation assigns a truth value to each atom. We represent
truth values by propositions and reason classically about them.
@formula $$v : \mathbb N \longrightarrow \{0,1\}$$
-/
abbrev Valuation := Nat → Prop

/--
@name Truth at a valuation
@nl The truth of a compound formula depends only on the truth
of its immediate constituents. In particular, $v \models \neg A$
exactly when $v \not\models A$.
@formula
$$\begin{aligned}
v \models p_i &\iff v(i)=1 \\
v \models \bot &\iff \mathrm{False} \\
v \models (A \land B) &\iff v \models A \text{ and } v \models B \\
v \models (A \lor B) &\iff v \models A \text{ or } v \models B \\
v \models (A \to B) &\iff (v \models A \Rightarrow v \models B)
\end{aligned}$$
-/
def Holds (v : Valuation) : Formula → Prop
  | atom i => v i
  | ⊥ => False
  | A ⋏ B => Holds v A ∧ Holds v B
  | A ⋎ B => Holds v A ∨ Holds v B
  | A ⟶ B => Holds v A → Holds v B
scoped infix:40 " ⊨ " => Holds

/--
@name Model of a context
@nl A valuation models a context when it makes every assumption true.
@formula $$v \models \Gamma \iff \forall A \in \Gamma,\ v \models A$$
-/
def Models (v : Valuation) (Γ : Context) : Prop :=
  ∀ {A}, A ∈ Γ → v ⊨ A
scoped infix:40 " ⊨ " => Models

/--
@name Semantic consequence
@nl An entailment fails precisely when there is a countermodel,
a valuation making every assumption true and the conclusion false.
@formula
$$\Gamma \models A \iff
\forall v,\ (v \models \Gamma \Rightarrow v \models A)$$
-/
def Entails (Γ : Context) (A : Formula) : Prop :=
  ∀ v, v ⊨ Γ → v ⊨ A
scoped infix:40 " ⊨ " => Entails
scoped notation:40 x:41 " ⊭ " y:41 => ¬ (x ⊨ y)

/-!
## Natural deduction

Read a rule from its premises above the line to its conclusion
below. The context records the open assumptions at that point.
An assumption introduced in a premise disappears when the rule
discharges it. The last rule, reductio ad absurdum, makes this
calculus classical.
-/

/--
@name Derivability
@label def:derives
@nl Write $\Gamma \vdash A$ when there is a finite tree of the
following rules with conclusion $A$ and open assumptions in $\Gamma$.
@formula
$$\begin{gathered}
\frac{A \in \Gamma}{\Gamma \vdash A}\;\mathrm{Ax}
\qquad
\frac{\Gamma \vdash \bot}{\Gamma \vdash A}\;\bot E \\[1em]
\frac{\Gamma \vdash A \quad \Gamma \vdash B}
     {\Gamma \vdash A \land B}\;\land I \\[1em]
\frac{\Gamma \vdash A \land B}{\Gamma \vdash A}\;\land E_1
\qquad
\frac{\Gamma \vdash A \land B}{\Gamma \vdash B}\;\land E_2 \\[1em]
\frac{\Gamma \vdash A}{\Gamma \vdash A \lor B}\;\lor I_1
\qquad
\frac{\Gamma \vdash B}{\Gamma \vdash A \lor B}\;\lor I_2 \\[1em]
\frac{\Gamma \vdash A \lor B \quad
      \Gamma,A \vdash C \quad \Gamma,B \vdash C}
     {\Gamma \vdash C}\;\lor E \\[1em]
\frac{\Gamma,A \vdash B}{\Gamma \vdash A \to B}\;{\to}I
\qquad
\frac{\Gamma \vdash A \to B \quad \Gamma \vdash A}
     {\Gamma \vdash B}\;{\to}E \\[1em]
\frac{\Gamma,\neg A \vdash \bot}{\Gamma \vdash A}\;\mathrm{RAA}
\end{gathered}$$
-/
inductive Derives : Context → Formula → Prop where
  | hyp : A ∈ Γ → Derives Γ A
  | botE : Derives Γ ⊥ → Derives Γ A
  | andI : Derives Γ A → Derives Γ B → Derives Γ (A ⋏ B)
  | andL : Derives Γ (A ⋏ B) → Derives Γ A
  | andR : Derives Γ (A ⋏ B) → Derives Γ B
  | orL : Derives Γ A → Derives Γ (A ⋎ B)
  | orR : Derives Γ B → Derives Γ (A ⋎ B)
  | orE : Derives Γ (A ⋎ B) →
      Derives (Γ ▻ A) C → Derives (Γ ▻ B) C → Derives Γ C
  | impI : Derives (Γ ▻ A) B → Derives Γ (A ⟶ B)
  | impE : Derives Γ (A ⟶ B) → Derives Γ A → Derives Γ B
  | raa : Derives (Γ ▻ ∼A) ⊥ → Derives Γ A
scoped infix:40 " ⊢ " => Derives
scoped notation:40 Γ:41 " ⊬ " A:41 => ¬ (Γ ⊢ A)

open Derives
variable {Γ Δ : Context} {A B : Formula} {v : Valuation}

/--
@name A first derivation
@nl Swap the two conjuncts under a temporary assumption, then
discharge it. The two branches use the very same hypothesis.
@formula
$$\frac{
  \dfrac{
    \dfrac{\Gamma,A\land B \vdash A\land B}{\Gamma,A\land B \vdash B}
    \qquad
    \dfrac{\Gamma,A\land B \vdash A\land B}{\Gamma,A\land B \vdash A}
  }{\Gamma,A\land B \vdash B\land A}
}{\Gamma \vdash (A\land B) \to (B\land A)}$$
@proof Apply conjunction elimination twice, then conjunction
introduction and implication introduction.
-/
theorem swapConj : Γ ⊢ (A ⋏ B) ⟶ (B ⋏ A) := by
  have h : Γ ▻ (A ⋏ B) ⊢ A ⋏ B := hyp (.inl rfl)
  exact impI (andI (andR h) (andL h))

/-!
## Soundness

Discharging a hypothesis changes the context. The next lemma
explains its semantic effect.
-/

namespace Utils

/--
@name Extending a model
@type lemma
@nl If $A$ already holds, the same valuation satisfies the
enlarged context.
@formula $$v \models \Gamma,\quad v \models A
  \quad\Longrightarrow\quad v \models (\Gamma,A)$$
@proof Each assumption is either $A$ itself or a member of $\Gamma$.
-/
theorem extendModel (h : v ⊨ Γ) (a : v ⊨ A) :
    v ⊨ (Γ ▻ A) := by
  rintro B (rfl | b)
  · exact a
  · exact h b

end Utils
open Utils

/--
@name Soundness
@label thm:soundness
@nl Every derivation preserves truth in every model of its assumptions.
@formula $$\Gamma \vdash A \quad\Longrightarrow\quad \Gamma \models A$$
@proof Induct on the last rule of the derivation.
For implication introduction, suppose the antecedent holds.
The extended context still has the given model, so the induction
hypothesis gives the consequent. For disjunction elimination,
a true disjunct selects a branch. For reductio, if $A$ were false,
the extended context would make $\bot$ true. The other rules
follow directly from the truth clauses.
-/
theorem soundness (d : Γ ⊢ A) : Γ ⊨ A := by
  induction d with
  | hyp h => exact λ _ m => m h
  | botE _ ih => exact λ v m => False.elim (ih v m)
  | andI _ _ l r => exact λ v m => ⟨l v m, r v m⟩
  | andL _ ih => exact λ v m => (ih v m).1
  | andR _ ih => exact λ v m => (ih v m).2
  | orL _ ih => exact λ v m => Or.inl (ih v m)
  | orR _ ih => exact λ v m => Or.inr (ih v m)
  | orE _ _ _ h l r =>
    intro v m
    cases h v m with
    | inl a => exact l v (extendModel m a)
    | inr b => exact r v (extendModel m b)
  | impI _ ih => exact λ v m a => ih v (extendModel m a)
  | impE _ _ f x => exact λ v m => f v m (x v m)
  | @raa Γ A _ ih =>
    exact λ v m => Classical.byContradiction
      (λ na => ih v (extendModel (A := ∼A) m na))

/-!
## Deciding the atoms

For the converse we build a model of a consistent context.
We will choose the truth of $p_0,p_1,\ldots$ in that order.
Two facts make this possible. Earlier proofs remain available
after adding assumptions, and at least one choice at each step
preserves consistency.
-/

namespace Utils

/--
@name Weakening
@type lemma
@nl A proof remains valid if more assumptions become available.
@formula
$$\Gamma \subseteq \Delta,\quad \Gamma \vdash A
\quad\Longrightarrow\quad \Delta \vdash A$$
@proof Induct on the derivation. In each premise that opens an
assumption $B$, use $\Gamma,B \subseteq \Delta,B$.
-/
theorem weaken (d : Γ ⊢ A) (h : Γ ⊆ Δ) :
    Δ ⊢ A := by
  induction d generalizing Δ with
  | hyp a => exact hyp (h a)
  | botE _ ih => exact botE (ih h)
  | andI _ _ l r => exact andI (l h) (r h)
  | andL _ ih => exact andL (ih h)
  | andR _ ih => exact andR (ih h)
  | orL _ ih => exact orL (ih h)
  | orR _ ih => exact orR (ih h)
  | orE _ _ _ f l r =>
    exact orE (f h) (l (Or.imp_right h)) (r (Or.imp_right h))
  | impI _ ih => exact impI (ih (Or.imp_right h))
  | impE _ _ f x => exact impE (f h) (x h)
  | raa _ ih => exact raa (ih (Or.imp_right h))

/--
@name One extra assumption
@type lemma
@nl In particular, a proof can be reused inside a subproof.
@formula $$\Gamma \vdash A \quad\Longrightarrow\quad \Gamma,B \vdash A$$
@proof Apply weakening to the inclusion $\Gamma \subseteq \Gamma,B$.
-/
theorem liftProof (d : Γ ⊢ A) : Γ ▻ B ⊢ A :=
  weaken d (λ h => .inr h)

/--
@name Consistency
@nl A context is consistent if no derivation from it ends in absurdity.
@formula $$\mathrm{Con}(\Gamma) \iff \Gamma \nvdash \bot$$
-/
def Consistent (Γ : Context) : Prop := Γ ⊬ ⊥

/--
@name A consistent choice
@type lemma
@nl If adjoining $A$ leads to absurdity, we can safely add its negation.
@formula
$$\mathrm{Con}(\Gamma) \ \land\ \Gamma,A \vdash \bot
\quad\Longrightarrow\quad \mathrm{Con}(\Gamma,\neg A)$$
@proof If both extensions proved absurdity, implication introduction
would give $\neg A$ and reductio would give $A$ in the original context.
Applying the former to the latter contradicts consistency.
-/
theorem chooseNegative (h : Consistent Γ)
    (bad : ¬ Consistent (Γ ▻ A)) : Consistent (Γ ▻ ∼A) := by
  have d : Γ ▻ A ⊢ ⊥ := Classical.byContradiction bad
  exact λ e => h (impE (impI d) (raa e))

open Classical

/--
@name The chain of contexts
@nl Let $S_n$ denote stage $n$ starting from $\Gamma$.
Try the positive literal first. This is a classical construction,
since the test for consistency need not be computable.
@formula
$$\begin{aligned}
S_0 &= \Gamma \\
S_{n+1} &=
\begin{cases}
S_n,p_n & \text{if } \mathrm{Con}(S_n,p_n),\\
S_n,\neg p_n & \text{otherwise.}
\end{cases}
\end{aligned}$$
-/
noncomputable def stage (Γ : Context) : Nat → Context
  | 0 => Γ
  | n + 1 =>
    let Δ := stage Γ n
    if Consistent (Δ ▻ atom n) then Δ ▻ atom n else Δ ▻ ∼atom n

/--
@name Persistence of assumptions
@type lemma
@nl A formula once added remains available at all later stages.
@formula $$m \le n \quad\Longrightarrow\quad S_m \subseteq S_n$$
@proof Each step is a context extension. Iterate the inclusion.
-/
theorem persists {m n : Nat} (le : m ≤ n) :
    stage Γ m ⊆ stage Γ n := by
  intro C h
  induction le with
  | refl => exact h
  | step _ ih =>
    simp only [stage]
    split <;> exact .inr ih

/--
@name Consistency at every stage
@type lemma
@nl Every finite stage inherits consistency from the initial context.
@formula
$$\mathrm{Con}(\Gamma) \quad\Longrightarrow\quad
\forall n,\ \mathrm{Con}(S_n)$$
@proof Induct on $n$. The initial stage is $\Gamma$. At a successor,
either the positive choice passed the consistency test or the
consistent choice lemma applies.
-/
theorem stageConsistent (h : Consistent Γ) (n : Nat) :
    Consistent (stage Γ n) := by
  induction n with
  | zero => exact h
  | succ n ih =>
    simp only [stage]
    split
    · assumption
    · exact chooseNegative ih (by assumption)

/--
@name The canonical valuation
@nl The value of $p_i$ records the choice made at stage $i+1$.
@formula $$v_\Gamma(i)=1 \iff \mathrm{Con}(S_i,p_i)$$
-/
def assignment (Γ : Context) : Valuation :=
  λ i => Consistent (stage Γ i ▻ atom i)

/-!
## The truth lemma

A formula can mention only finitely many atoms. For instance,
$p_2 \to (p_0 \lor p_2)$ has its truth fixed by stage $3$.
This observation lets us work directly with finite stages even
when the original context is infinite.
-/

/--
@name Atom bound
@nl The bound $b(A)$ is the least number strictly greater than
every atom index in $A$. A formula without atoms has bound zero.
Here $\circ$ ranges over $\land$, $\lor$ and $\to$.
@formula
$$\begin{aligned}
b(\bot)&=0, \qquad b(p_i)=i+1,\\
b(A \circ B)&=\max\{b(A),b(B)\}
\end{aligned}$$
-/
def bound : Formula → Nat
  | atom i => i + 1
  | ⊥ => 0
  | A ⋏ B | A ⋎ B | A ⟶ B => max (bound A) (bound B)

/--
@name Agreement
@nl A context agrees with a valuation on a formula if it proves
the formula when true and proves its negation when false.
@formula
$$\begin{aligned}
D(\Delta,v,A) \iff {}&
(v \models A \ \land\ \Delta \vdash A)\\
&{}\lor (v \not\models A \ \land\ \Delta \vdash \neg A).
\end{aligned}$$
-/
def Agrees (Δ : Context) (v : Valuation) (A : Formula) : Prop :=
  (v ⊨ A ∧ Δ ⊢ A) ∨ (v ⊭ A ∧ Δ ⊢ ∼A)

/--
@name Agreement on atoms
@type lemma
@nl Once an atom has been decided, every later stage proves
the literal chosen by the canonical valuation.
@formula $$i < n \quad\Longrightarrow\quad D(S_n,v_\Gamma,p_i)$$
@proof The chosen literal belongs to $S_{i+1}$. By persistence
it belongs to $S_n$, so the assumption rule suffices.
-/
theorem atomAgreement {i n : Nat} (lt : i < n) :
    Agrees (stage Γ n) (assignment Γ) (atom i) := by
  by_cases h : Consistent (stage Γ i ▻ atom i)
  · left
    refine ⟨h, hyp (persists (m := i + 1) lt ?_)⟩
    simp only [stage, h]
    exact .inl rfl
  · right
    refine ⟨h, hyp (persists (m := i + 1) lt ?_)⟩
    simp only [stage, h]
    exact .inl rfl

/--
@name Conjunction
@type lemma
@nl Agreement passes to a conjunction.
@formula
$$\frac{D(\Delta,v,A)\qquad D(\Delta,v,B)}
     {D(\Delta,v,A\land B)}$$
@proof Two positive proofs combine by conjunction introduction.
A refutation of either conjunct refutes the conjunction by projection.
-/
theorem agreeAnd (l : Agrees Δ v A) (r : Agrees Δ v B) :
    Agrees Δ v (A ⋏ B) := by
  have ab : Δ ▻ (A ⋏ B) ⊢ A ⋏ B := hyp (.inl rfl)
  rcases l with ⟨a, da⟩ | ⟨na, dna⟩
  · rcases r with ⟨b, db⟩ | ⟨nb, dnb⟩
    · exact .inl ⟨⟨a, b⟩, andI da db⟩
    · exact .inr ⟨λ h => nb h.2, impI (impE (liftProof dnb) (andR ab))⟩
  · exact .inr ⟨λ h => na h.1, impI (impE (liftProof dna) (andL ab))⟩

/--
@name Disjunction
@type lemma
@nl Agreement passes to a disjunction.
@formula
$$\frac{D(\Delta,v,A)\qquad D(\Delta,v,B)}
     {D(\Delta,v,A\lor B)}$$
@proof Either positive proof gives the disjunction. If both disjuncts
are false, assume the disjunction and derive absurdity in each branch.
-/
theorem agreeOr (l : Agrees Δ v A) (r : Agrees Δ v B) :
    Agrees Δ v (A ⋎ B) := by
  rcases l with ⟨a, da⟩ | ⟨na, dna⟩
  · exact .inl ⟨Or.inl a, orL da⟩
  rcases r with ⟨b, db⟩ | ⟨nb, dnb⟩
  · exact .inl ⟨Or.inr b, orR db⟩
  have ab : Δ ▻ (A ⋎ B) ⊢ A ⋎ B := hyp (.inl rfl)
  exact .inr ⟨λ h => Or.elim h na nb, impI (orE ab
    (impE (liftProof (liftProof dna)) (hyp (.inl rfl)))
    (impE (liftProof (liftProof dnb)) (hyp (.inl rfl))))⟩

/--
@name Implication
@type lemma
@nl Agreement passes to an implication.
@formula
$$\frac{D(\Delta,v,A)\qquad D(\Delta,v,B)}
     {D(\Delta,v,A\to B)}$$
@proof If $B$ is true, its proof works under the extra assumption $A$.
If $A$ is false, its refutation gives absurdity under that assumption.
In the remaining case a proof of $A$ and a refutation of $B$ together
refute the implication by modus ponens.
-/
theorem agreeImp (l : Agrees Δ v A) (r : Agrees Δ v B) :
    Agrees Δ v (A ⟶ B) := by
  rcases r with ⟨b, db⟩ | ⟨nb, dnb⟩
  · exact .inl ⟨λ _ => b, impI (liftProof db)⟩
  rcases l with ⟨a, da⟩ | ⟨na, dna⟩
  · have f : Δ ▻ (A ⟶ B) ⊢ A ⟶ B := hyp (.inl rfl)
    exact .inr ⟨λ h => nb (h a),
      impI (impE (liftProof dnb) (impE f (liftProof da)))⟩
  · exact .inl ⟨λ h => False.elim (na h),
      impI (botE (impE (liftProof dna) (hyp (.inl rfl))))⟩

/--
@name Truth lemma
@label lem:truth
@type lemma
@nl Each formula agrees with the canonical valuation as soon as
all its atoms have been decided.
@formula $$b(A) \le n \quad\Longrightarrow\quad D(S_n,v_\Gamma,A)$$
@proof Induct on the formula. Use agreement on atoms for $p_i$.
For $\bot$, derive $\bot \to \bot$ by discharging its own assumption.
For each binary connective the bound on the compound bounds both
constituents, so the preceding three lemmas apply.
-/
theorem truthLemma (A : Formula) {n : Nat} (h : bound A ≤ n) :
    Agrees (stage Γ n) (assignment Γ) A := by
  induction A with
  | atom i => exact atomAgreement h
  | bot => exact .inr ⟨id, impI (hyp (.inl rfl))⟩
  | conj _ _ l r =>
    exact agreeAnd (l (Nat.max_le.mp h).1) (r (Nat.max_le.mp h).2)
  | disj _ _ l r =>
    exact agreeOr (l (Nat.max_le.mp h).1) (r (Nat.max_le.mp h).2)
  | impl _ _ l r =>
    exact agreeImp (l (Nat.max_le.mp h).1) (r (Nat.max_le.mp h).2)

/-!
## Completeness

Consistency rules out the wrong sign for every original assumption,
even though different assumptions may require different stages.
-/

/--
@name Model existence
@label lem:model
@type lemma
@nl The canonical valuation satisfies every member of a consistent context.
@formula $$\mathrm{Con}(\Gamma) \quad\Longrightarrow\quad v_\Gamma \models \Gamma$$
@proof Take $A \in \Gamma$ and set $n=b(A)$. Since $A$ persists in $S_n$,
we have $S_n \vdash A$. The negative case of \cref{lem:truth} would give
$S_n \vdash \neg A$, contradicting consistency at stage $n$.
Thus $v_\Gamma \models A$.
-/
theorem modelExists (h : Consistent Γ) : assignment Γ ⊨ Γ := by
  intro A ha
  have d : stage Γ (bound A) ⊢ A :=
    hyp (persists (m := 0) (Nat.zero_le _) ha)
  rcases truthLemma (Γ := Γ) A (Nat.le_refl _) with pos | neg
  · exact pos.1
  · exact False.elim (stageConsistent h _ (impE neg.2 d))

end Utils

/--
@name Countermodel
@label thm:countermodel
@nl An underivable conclusion fails in some model of the assumptions.
@formula
$$\Gamma \nvdash A \quad\Longrightarrow\quad
\exists v,\ v \models \Gamma \ \land\ v \not\models A$$
@proof If $\Gamma,\neg A$ were inconsistent, reductio would prove
$A$ from $\Gamma$. Apply \cref{lem:model} to this consistent extension.
Its model satisfies the original assumptions and also $\neg A$.
-/
theorem countermodel (h : Γ ⊬ A) :
    ∃ v, v ⊨ Γ ∧ v ⊭ A := by
  have c : Consistent (Γ ▻ ∼A) := λ d => h (raa d)
  have m : assignment (Γ ▻ ∼A) ⊨ (Γ ▻ ∼A) := modelExists c
  exact ⟨assignment (Γ ▻ ∼A), λ a => m (.inr a), m (A := ∼A) (.inl rfl)⟩

/--
@name Strong completeness
@label thm:completeness
@nl Every semantic consequence has a finite natural deduction proof,
even if the set of premises is infinite.
@formula $$\Gamma \models A \quad\Longrightarrow\quad \Gamma \vdash A$$
@proof Otherwise \cref{thm:countermodel} supplies a valuation that
satisfies every premise and falsifies the conclusion, contradicting
the given entailment.
-/
theorem completeness (h : Γ ⊨ A) : Γ ⊢ A := by
  apply Classical.byContradiction
  intro absent
  obtain ⟨v, m, na⟩ := countermodel absent
  exact na (h v m)

/--
@name Soundness and completeness
@type corollary
@nl A formula is derivable exactly when it holds in every model
of the assumptions.
@formula $$\Gamma \vdash A \quad\Longleftrightarrow\quad \Gamma \models A$$
@proof Combine \cref{thm:soundness} and \cref{thm:completeness}.
-/
theorem adequacy : (Γ ⊢ A) ↔ (Γ ⊨ A) :=
  ⟨soundness, completeness⟩

/-!
## Peirce's law

Return to the question on the first page. We can now obtain a
derivation of Peirce's law by reasoning about truth values.
-/

/--
@name Peirce's law
@type corollary
@label cor:peirce
@nl From a way to prove $A$ using $A \to B$ as a hypothesis,
classical logic lets us conclude $A$ outright.
@formula $$\varnothing \vdash ((A \to B) \to A) \to A$$
@proof By completeness it suffices to check an arbitrary valuation.
Suppose $(A \to B) \to A$ holds but $A$ is false. Then $A \to B$
holds vacuously. Applying the supposition forces $A$, a contradiction.
-/
theorem peirce : ∅ ⊢ ((A ⟶ B) ⟶ A) ⟶ A := by
  apply completeness
  intro v _ f
  exact Classical.byContradiction
    (λ na => na (f (λ a => False.elim (na a))))

end Propositional
