/-! # Triangular numbers -/

/--
@name Ten dots
@nl Start with one dot. Add one more dot in each new row.
@formula
\begin{matrix}
  {\bullet} \\
  {\bullet}\;{\bullet} \\
  {\bullet}\;{\bullet}\;{\bullet} \\
  {\bullet}\;{\bullet}\;{\bullet}\;{\bullet}
\end{matrix}
\qquad 1 + 2 + 3 + 4 = 10
-/
theorem ten_dots : 1 + 2 + 3 + 4 = 10 := by rfl
