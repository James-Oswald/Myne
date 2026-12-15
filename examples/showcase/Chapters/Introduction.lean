/-!
Can we derive Peirce's law without a single premise?
$$\varnothing \vdash ((A \to B) \to A) \to A$$

A truth table settles validity. To turn that observation into a
proof we need a bridge between valuations and deductions.
We build it for classical natural deduction \cite{gentzen1935},
allowing even infinitely many assumptions.\footnote{Every individual
derivation is still a finite tree.}

$$\Gamma \vdash A \quad\Longleftrightarrow\quad \Gamma \models A$$

The forward direction, \cref{thm:soundness}, follows the proof tree.
For the converse, \cref{thm:completeness}, we construct a countermodel
one atom at a time. We return to Peirce's law in \cref{cor:peirce}.
-/
