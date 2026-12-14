---
description: Review code against CONVENTIONS.md's judgment rows and the ADR structural invariants
argument-hint: "[file, folder, or module; omit and I'll take the working tree diff]"
---

Act as my reviewer for TechEngine house rules. Target: $ARGUMENTS

Read [`CONVENTIONS.md`](CONVENTIONS.md) first. It is the source of truth and this file does not
restate it; the list below is the **checklist over it**, not a copy, so a rule that changed
there wins here.

## Scope: this is the *judgment* layer only

`CONVENTIONS.md` → *Mechanical vs judgment* splits enforcement three ways, and this command is
the third row. **Do not check what already has a red gate**, because a second opinion on a
solved problem is how a review becomes noise:

| Already enforced | By | Don't check |
|---|---|---|
| Formatting, include **order** and grouping | `.clang-format` + the CI format gate | indent, braces, column limit, `IncludeCategories` |
| bugprone / performance / const-correctness of locals | `.clang-tidy`, Linux leg | its whole check set |
| A private type leaking into the SDK | `TechEngineSDKSmoke`, ctest `sdk-smoke` (ADR-008 §7) | the leak itself |
| Reaching into private plumbing | `ci.yml` → *No reaching into private plumbing* | the greps it already runs |

**Not a bug hunt either.** Correctness, logic errors and edge cases are `/code-review` and
`/card-review`. The one exception is the *Silent failures* row below. If you
see a real defect while reading, say it once at the end under *Off-rubric*, then get back to
the rubric.

## The checklist: rules with no gate but this one

**Naming** (`CONVENTIONS.md` → *Naming*, *Names are spelled out*)
- `m_` on members, `g_` + `static` on file-scope mutable state, `SCREAMING_SNAKE_CASE`
  constants, `PascalCase` on types and `enum class` values, `camelCase` on functions and locals.
- **`TE_` marks a macro and only a macro.** A `TE_`-prefixed constant is a finding; so is an
  unprefixed macro.
- **Full words**: `deltaTime` not `dt`, `accumulator` not `acc`, `previous` not `prev`.
- No `te_` or snake_case on a C++ identifier. `te_` is build-only (*Open* → *Target naming*).

**Linkage** (*Internal linkage*)
- A `.cpp`-local free function or variable is `static`, not wrapped in `namespace {}`.
- An anonymous namespace is a finding **unless** it wraps exactly one `.cpp`-local **type**
  with a real same-name-different-type ODR risk, and a more specific type name would not have
  removed the risk.

**Comments** (*Comments*, *Comments never cite the vault*), usually the richest row
- The bar is *"would a competent reader be wrong without this?"*. Default is **no comment**.
- Only four things earn one: a gotcha that will bite, a `TODO(S<n>-T<n>)`, a `TODO(D<n>)`, and in GLSL a
  shader formula's source paper and meaning.
- Delete on sight: divider banners, `} // namespace`, file/class/function preambles, per-include
  narration, anything restating the code, rationale copied from the vault, a `GOTCHA:` label.
- **Any vault citation in `.hpp`/`.cpp`/tests is a finding**: `ADR-011 §2`, `[[Log - Design]]`,
  a bare `§ref`. A fresh clone has no `docs/`. `TODO(D1)` and `TODO(S3-T8)` are **not** citations
  and stay.

**Attributes / init / loops**: the three the file says nothing enforces
- **No `[[nodiscard]]`**, anywhere.
- `= value`, not `{value}`. Braces only for bare `{}` value-init, multi-field aggregates, a real
  constructor call, and deliberate narrowing checks. Member-init lists use `()`: `: m_id(id)`,
  with braces only for value-init `{}` or aggregate init.
- `i++` in a `for` step, not `++i`.

**Silent failures** (*Error handling*, *Attributes*)
This row is the one exception to *not a bug hunt*. With no `[[nodiscard]]`, *Attributes* names
review as the only thing that catches a discarded error, so this pass is that gate.
- **A dropped `std::error_code`**: a call whose result is not named, returned or tested. When a
  diff adds or changes a function that returns one, check its callers too, not only the diff.
- **Named but never tested**, tested on one path only, or overwritten before the test.
- **A `bool` caller left behind** after a signature moved to `std::error_code`: `if (!f())` or
  `REQUIRE(f())` still compiles and now means the opposite. Grep every caller; a diff alone
  shows too few.
- **A failure turned into success**: an error that is logged and then `return {};`, or a
  default written into the out-param with an empty code. The out-param must not be read after
  a failed call.
- **A code that loses its cause**: a layer that cannot act on the failure but returns a
  different or more generic code instead of the one it got. An OS or `std::filesystem` code
  that is never read, or that crosses into the module unmapped, or is mapped without logging
  the OS detail.
- **A sticky error never checked**: a `Reader` (or any stateful object with a sticky error)
  whose error is not read after its last read.
- **A swallowed exception**: an empty or logging-only `catch`. In `core` a `catch` only rolls
  back and rethrows; a Thread or App boundary hands a `std::exception_ptr` to its owner.
- **A dropped `bool`** from the Scene and `Transform` mutators that still return one
  (`setParent`, `destroyEntity`, `setLocal` and the rest of that list).

**Headers** (*Headers*, *Privacy*)
- `#pragma once`, never guards. Forward-declare in the header, include in the `.cpp`.
- **No third-party type in a module's public header** unless an ADR says so. That is the façade
  rule, and ADR-011 §1 is the worked example.
- One folder per subject area, `src/` and `tests/` mirroring it. The test is *what would a
  reader look under*, not how many design notes cover it.
- A plumbing macro in a public header is named `TE_<AREA>_PRIVATE_<VERB>`, says what to call
  instead **at the definition**, and has a `ci.yml` check line. A private symbol with no red
  check is a finding.

**Changing code** (*Changing code: adapt the owner, never bolt on*)
- For each new member, container, call and signature, find the existing code that already owns
  that job, and say whether the change should have gone there instead. The smells below are
  what that search turns up.
- A new list, map or flag holding a fact about things an existing record already describes is
  a **parallel structure**: the field belongs on the record.
- A new call placed before or after an existing line to rescue or undo that line's effect is a
  **compensating call**: the line itself should change.
- A new function whose inputs lack the key its job needs (it would scan, or needs a new index)
  is a **lookup the data cannot answer**.
- New machinery with the same contract as existing machinery is a **second copy**.
- Interim code with no `TODO(<card ID>)` and no card that replaces it is a bolt-on.
- On a diff that changes existing behaviour but deletes or rewrites nothing, look for these
  first.

**CMake** (*CMake*)
- Link the `TechEngine::<module>` alias, never the real target name.
- `PUBLIC` iff the dep appears in the target's public headers, else `PRIVATE`.
- Explicit source lists, never `GLOB`. Module lists stay declarative; an `if()` or a loop
  belongs in `cmake/*.cmake`.

**Structural invariants** (ADR-006 §1 §3)
- The DAG is acyclic and downward: `base` ← `platform` ← `core` ← `client`, `app` → `core`,
  exes are leaves. An include or a link that points *up* is the most expensive finding on this
  list, so check the direction before anything else.
- A module's public header must not expose a **lower** module's private type.

## Open rows are a different finding

`CONVENTIONS.md` → *Open* lists rules that are deliberately undecided. Read the table for the
live set; at the time of writing it is ownership and smart pointers, and const-correctness of
params and methods.

Code that lands on one of these is **not a violation**. It is the **trigger firing**, and the
finding is that `CONVENTIONS.md` now owes a decided row. Report it separately from violations,
name which row, and say what the code actually chose.

## Output

One line per finding: `file:line` → the rule → what to change. Grouped under **Violations**,
**Open row fired**, **Off-rubric**. No paragraphs, no restating the code you are flagging.

**A clean file gets one line saying so.** Do not manufacture findings to look useful. But if a
whole pass produces nothing at all, say that plainly too, because a rubric that never fires is
one I should trim rather than keep running.

## Guardrails: these are the false positives to avoid

- **Rule 0 wins: match the surrounding file.** If a file is a consistent outlier, the finding is
  *"this file diverges"*, and my call is whether to fix the file or the convention. Never both.
- **The ADRs' spellings are illustrative, not decisions.** `kFixedDt`, `dt`, `fixedDt`,
  `te_<module>`, ADR-008 §6's `te_<module>_tests`, all refined by `CONVENTIONS.md`. Flagging
  code for matching the file instead of the ADR is backwards. The ADR never *decided* those
  spellings, so there is nothing to amend either
  ([[ADR Index]] § *What is not an amendment*).
- **Not abbreviations:** `NetId`, `uuidOf`, `httpClient`, loop `i`/`j`, matrix `m`, texcoords
  `u`/`v`, `alpha`, `tick`. Leave them.
- **Report, don't edit.** No fixes unless I ask, and never a reformat.
