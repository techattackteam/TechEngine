# CONVENTIONS.md: TechEngine code conventions

The house style. Read by human AND AI, every session. One style: Claude matches it; there is
no separate "AI style".

**Rule 0:** match the surrounding file over any line here. If a file is the outlier, fix the
file; don't fork the convention.

> Written *while* `base` is being built so rules land the day they're decided instead of being
> reconstructed at sprint end.

## Mechanical vs judgment

| Layer | Home | Enforcement |
|---|---|---|
| **Formatting**: indent, braces, column limit, pointer alignment | `.clang-format` | CI-enforced (`--dry-run --Werror`), **required check** on `master` |
| **Static analysis**: bugprone, performance, const-correctness | `.clang-tidy` | CI-enforced on the Linux/Clang leg |
| **Judgment**: naming, linkage, comments, includes, ownership | **this file** | Review |

`.clang-format` and `.clang-tidy` **win on any conflict** with prose here. This file does not
restate them; it covers what a formatter cannot decide.

## Naming

| Element | Style | Example |
|---|---|---|
| Namespace | one flat `TechEngine` | `namespace TechEngine {` |
| Types (class/struct/enum/alias) | `PascalCase` | `RenderGraph`, `LogRecord` |
| Functions / methods | `camelCase` | `getParent()`, `setParent()` |
| Getters | `getSomething()` | `getParent()`, `getChildren()` |
| Members | `m_camelCase` | `m_frameCount` |
| **`bool` members** | `m_isCamelCase` | `m_isTransactionOpen` |
| Locals / params | `camelCase` | `passIndex` |
| Files (paired `.hpp`/`.cpp`) | `PascalCase`, match primary type | `Log.hpp` / `Log.cpp` |
| Include path | `<TechEngine/<module>/<utility>/File.hpp>` | `<TechEngine/base/diagnostics/Log.hpp>` |
| **Constants** | `SCREAMING_SNAKE_CASE` | `TRUNCATION_MARKER`, `MESSAGE_CAPACITY`, `FIXED_DELTA_TIME` |
| **Macros** | `SCREAMING_SNAKE_CASE`, **`TE_` prefix** | `TE_LOGGER_INFO`, `TE_LOG_ACTIVE_LEVEL` |
| **`enum class` values** | `PascalCase` | `Level::Info`, `Level::Critical` |
| **File-scope mutable state** | `g_camelCase` + `static` | `g_minLevel` |

- **No `te_` / snake_case prefixes on C++ identifiers.** `baseVersion`, not `te_base_version`.
- Name getters `getSomething()`. Keep predicate names such as `isReady()`, `hasComponent()`
  and `contains()` for boolean questions.
- **A `bool` member starts with `is`**: `m_isTransactionOpen`, not `m_transactionOpen`, which reads
  like the transaction itself. Use `is` for a `bool` local too where it reads naturally; `hasEntity`
  and `found` already read as a yes or no. Older members without it keep their names until their
  own rename.
- Include path is always `TechEngine/<module>/`, basename-collision-proof (ADR-008 §1).
- **`TE_` is what separates a macro from a constant**: both are `SCREAMING_SNAKE`, so the
  prefix carries the distinction. A macro has no namespace; the prefix *is* its namespace.
  Never put `TE_` on a constant.
- **Constants refine the `kPascalCase` spelling that appears in the ADRs** (`kFixedDt` in
  ADR-007 §5, [[Game Loop - Frame Flow]]). Those are *illustrative*, not decisions, the same
  precedent by which `TechEngine<Module>` refines ADR-008 §2's `te_<module>`. An ADR is not
  amended for a spelling it never decided, so read `kFixedDt` there as `FIXED_DELTA_TIME`
  (see *Names are spelled out*).
- **All-caps identifiers are macro territory to the preprocessor**, so a constant can be
  clobbered by a third-party or OS macro of the same name (Windows headers define `ERROR`,
  `DELETE`, `MAX_PATH`, …). Avoid bare single-word names that read like OS macros; prefer a
  qualifying word (`MESSAGE_CAPACITY`, not `CAPACITY`).

## Names are spelled out

> **Default: full words.** `deltaTime`, not `dt`. `accumulator`, not `acc`. `previous`, not `prev`.
> Decided 2026-07-30 (S2-T7); the loop's `dt`/`fixedDt` were the trigger.

The bar is the **reader**, not the typist: a name is read far more often than typed, and IDE
completion makes the length free. Abbreviate only when the full spelling makes a line
genuinely unwieldy, and then abbreviate the *whole* codebase's way, not that file's way.

**Not abbreviations; leave these alone:**

| Case | Example |
|---|---|
| Established acronyms, cased as words | `NetId`, `uuidOf()`, `httpClient`, ADR-007's `NetId` spelling |
| Single letters that **are** the domain notation | loop counters `i`/`j`, matrix `m`, texcoords `u`/`v`, `alpha` for the interpolation factor |
| A term of art whose expansion is worse | `alpha`, not `interpolationFactor`; `tick`, not `simulationStepIndex` |

**The ADRs and design notes write `dt` / `fixedDt`.** Read them as `deltaTime` / `fixedDeltaTime`
in code, the same refinement precedent as `kFixedDt` → `FIXED_DELTA_TIME` and `te_<module>` →
`TechEngine<Module>` above. An ADR is not amended for a spelling it never decided.

## Internal linkage: `static`, not `namespace {}`

> **Anonymous namespaces are a last resort.** Reach for `static` at file scope. AI-written C++
> defaults to wrapping half a `.cpp` in `namespace { … }`; we don't.

| Hiding a… | Use | Why |
|---|---|---|
| helper that serves a class's member functions | **private member function**, not `static` | Keeps the helper with the class it serves, and gives it the members without passing them in |
| free function no class owns | `static` | States the linkage in one word, at the declaration |
| file-scope variable / constant | `static` | Same, and it stays greppable |
| **type** | plain declaration in the `.cpp` | `static` doesn't apply to types; a `.cpp`-local type is already unreachable from other TUs via the include graph |

**Private member over `static`:** if a `.cpp` helper exists to serve a class's member
functions, it is a private member of that class, declared in a trailing `private:` section after
the public API (`Window.hpp`, `FileAccess.hpp`). That holds even when the class's header is
public. A `static` free function is only for a helper that no class owns, such as the helpers in
a `.cpp` that defines only free functions (`VirtualPath.cpp`) or a C callback.

**Why not `namespace {}` by default:** it indents a whole file for no semantic gain; it buries
the linkage fact at the top of a block instead of on the entity (`static void foo` tells you at
the definition, `void foo` 200 lines inside a block does not); and it invites dumping
*everything* internal into one bucket, which reads as a second file inside the file.

**The one case it earns:** a `.cpp`-local **type** whose name could plausibly collide with a
*different* type of the same name in another TU. Same-name-different-type at external linkage is
a real ODR violation: silent, surfacing as a link-time or runtime mystery. If that risk is
real, wrap **just that type** and leave the functions `static`. Prefer a more specific type name
first (`LogFormatBuffer`, not `FormatBuffer`), that removes the risk without the namespace.

## Comments

> **Default: no comment.** Not "comment *why* not *what*"; that bar was already in force and
> still produced narrated code (the S2-T2 Logger scaffold, 2026-07-25). Higher bar: a comment
> must survive *"would a competent reader be wrong without this?"* If no, delete it.
> **Scaffolding is not a licence to narrate.**

**The only four things that earn a comment:**

| Keep | Example |
|---|---|
| A **gotcha** that will bite: non-obvious lifetime, a footgun the compiler allows | `message` points into the dispatch call's buffer; a sink that outlives the call must copy |
| A **`TODO(S2-Tn)`** marking deliberately unfinished work | `TODO(S2-T3): per-channel level array replaces this global` |
| A **`TODO(D<n>)`** pointing at a known defect; prefer this over a card ID: cards die and their IDs go stale, `D<n>` doesn't | `TODO(D1): gate defaults to Trace if this TU never links base` |
| A **shader formula's source** (GLSL only): one or two sentences naming the paper it comes from and what it computes. A reader cannot check a lighting formula without its source, and C++ has no formulas of this kind | `// Schlick's Fresnel (Schlick 1994, "An Inexpensive BRDF Model..."): the reflectance rises from f0 head-on to f90 at a grazing angle.` |

**Delete on sight:**

- **Section-divider banners**: `// --- the seam ---`. Use structure, not ASCII furniture.
- **Namespace closing comments**: `} // namespace TechEngine`. One flat namespace per file
  makes the brace unambiguous; the comment is pure furniture.
- **Rationale copied from the vault**: and the citation itself; see *Comments never cite the
  vault*.
- **File / class / function preambles** explaining purpose. The name and the header do that.
- **Per-line or per-include narration**: never annotate `#include`s (`// core -> base`).
- **Anything restating the code**, including "why this obvious idiom".
- **A `GOTCHA:` (or `NOTE:`, `IMPORTANT:`) label**: "gotcha" names the category of comment that
  earns its place, not a word to write. State the fact plainly. This one also holds in CMake,
  CI and config files.

Prefer a self-explanatory name over a comment explaining a bad one.

## Comments never cite the vault

> **No `ADR-011 §2`, no `[[Logger - Design]]`, no bare `§ref`, in any comment, in any module,
> tests included.** Code and comments stand alone. Decided 2026-08-07; this reverses the earlier
> "a bare `§ref` is the whole comment" rule.

A reader who needs the ADR open to follow the line is reading a line that isn't clear enough yet.

| The ref was… | Do this |
|---|---|
| standing in for rationale | Delete it. If the *why* is load-bearing **at that line**, state the mechanical fact in the reader's own terms, no source named. |
| tacked onto a real gotcha: `// process-global (ADR-011 §8), so restore it` | Keep the gotcha, drop the parenthetical. |
| the entire comment: `// ADR-011 §1` | Delete the line. |

**Why, beyond noise:** a citation is a promise the code cannot keep. Section numbers shift, notes
get renamed, and the vault is a **separate repo**; a fresh engine clone has no `docs/` at all, so
the ref resolves to nothing for the reader most likely to need it. Traceability is git's job: the
branch name (`S3-T8/Event-Registry`) is the link from a commit back to its card.

**Not refs, and they stay:** `TODO(S3-T8)` and `TODO(D1)`. They mark unfinished work rather than
explaining finished code, and they read as IDs, not as reading assignments.

**This file, the vault, CMake and CI still cite freely**; the rule covers `.hpp` / `.cpp` /
tests.

## Privacy that the compiler can't enforce

Module boundaries are structural (`PUBLIC include/` vs `PRIVATE src/`, ADR-006 §3), but two
things escape that: **macros have no access control**, and `internal::` is a convention, not a
boundary. Both live in public headers by necessity (a macro must expand in the consumer's TU; a
template must be visible). So:

- **Name it private:** `TE_<AREA>_PRIVATE_<VERB>` for plumbing macros (`TE_LOG_PRIVATE_EMIT`),
  `internal::` for functions the macros call.
- **Say what to call instead**, at the definition; a `§ref` isn't enough here, because the
  reader is about to make a mistake the compiler will accept.
- **Guard it in CI.** `ci.yml` → *No reaching into private plumbing* greps for each private
  pattern outside its owning module and fails the build. Add a `check` line when you add a
  private symbol; a rule with no red check rots (ADR-008 §9), and this is the same move as the
  `TechEngineSDKSmoke` leak gate (ctest `sdk-smoke`, ADR-008 §7).

**Why it matters beyond tidiness:** `TE_LOG_PRIVATE_EMIT` bypasses the compile-time level gate,
so a direct call ships `Trace` logging into a Release build; the macro is not merely internal,
it is *wrong* to call. That is the test to apply: if reaching past the public API silently breaks
a guarantee, it needs a guard, not a comment.

## Includes: ours first, always

**Our headers come before any external or standard header.** No exceptions, including in tests.

```cpp
#include <TechEngine/base/diagnostics/Log.hpp> // 1. the paired header, first, alone
                                               //
#include <TechEngine/base/time/Clock.hpp>      // 2. other TechEngine headers
                                               //
#include <diagnostics/FormatBuffer.hpp>        // 3. our module-private headers
                                               //
#include <spdlog/spdlog.h>                     // 4. third-party (incl. catch2)
                                               //
#include <array>                               // 5. standard library
#include <atomic>
```

**Why ours first: it is not cosmetic.** An external or std header included above ours will
satisfy symbols our header forgot to include, so the omission compiles here and breaks at the
next call site. Ours-first makes the header prove it is **self-sufficient**, which is what keeps
the number of includes down: each header carries exactly what it needs, and no more.

- Blank line between groups; alphabetical **within** a group.
- **Tests obey the same rule**: the unit under test comes before `<catch2/…>`, not after.
- Angle brackets throughout: every path resolves through a target's include dirs, so there are
  no `"relative"` includes. A module's own private headers are reached the same way:
  `<diagnostics/FormatBuffer.hpp>` from `src/`, `<events/AssertCapture.hpp>` from `tests/`.
  Never `"FormatBuffer.hpp"`, and never `"../events/…"`. `techengine_module()` puts `src/` on
  the include path and `techengine_test()` puts both.

**Enforced, not remembered.** `.clang-format` has `IncludeBlocks: Regroup` +
`IncludeCategories`, so clang-format *moves* includes into these groups; CLion applies it
(it reads `.clang-format`; no IDE setting to configure) and the CI format gate blocks a merge
that violates it. `IncludeIsMainRegex: '(Tests)?$'` is what makes `LogTests.cpp` treat
`Log.hpp` as its main header so it sorts to the top.

**One hole to know about.** Group 3 and group 4 are the same shape to a regex, a lowercase
root plus a path, so `.clang-format` tells them apart by **enumerating the third-party roots**.
A new dependency that is not added to that row sorts into group 3 as if it were ours, and the
format gate stays green while it does. Adding the root is part of adding the dependency.

## Headers

- `#pragma once`, never include guards.
- **One folder per subject area**: `base/diagnostics/` (Logger, Assert, Profiler),
  `base/math/`, `base/stringid/`, `base/time/`. `src/` and `tests/` mirror it. The module's
  own header (`base/Base.hpp`) stays at the root; a header shared by two utilities lives in
  the folder of the utility that owns it, not at the root. Decided 2026-08-03 (S3-T2), when
  `base` had two `Format.hpp` files. **Relaxed 2026-08-07 (S3-T5)** from *one folder per
  design note*: the profiler is instrumentation (the same thing a reader is looking for when
  they open `diagnostics/`) and a design note is a unit of documentation, not of layout. The
  test is **what a reader would look under**, not how many notes cover it.
- **Forward-declare in headers; include in the `.cpp`.** A public header pulling a heavy
  transitive include is a cost every consumer pays.
- **No third-party type in a module's public header** unless the ADR says so; that's the
  façade rule, and it's what keeps backends swappable (ADR-011 §1 is the worked example).
- A module's public header must not expose a *lower* module's private type (ADR-006 §3).

## Attributes: no `[[nodiscard]]`

**Don't write `[[nodiscard]]`.** Not on getters, not on queries, not anywhere. Removed from
`base` on 2026-07-26 (S2-T10).

Rationale: it is noise on every declaration for a warning that fires on code nobody writes:
calling a pure getter and dropping the result is a typo, not a class of bug worth taxing the
whole API surface for. It also reads as attribute-soup next to `constexpr` / `static` /
`inline`, which are load-bearing.

- Nothing enforces it either way: `modernize-use-nodiscard` is **not** in `.clang-tidy`, so no
  gate re-adds it.
- **No exception for fallible APIs either.** A returned `std::error_code` (see *Error handling*)
  carries no `[[nodiscard]]`. Decided 2026-10-09 (ADR-023 §5), closing the revisit this bullet
  used to hold. Nothing but review catches a discarded error, which is the cost this rule
  accepts. `addLogSink` and `removeLogSink` were dropped unremarked until S4-T3; both are now
  checked in `Log.cpp`.

## Error handling: `std::error_code`

> **An expected runtime failure returns a `std::error_code`.** Decided 2026-10-09
> ([[ADR-023 - Public error handling]]), for the public headers of every module. The script
> SDK waits for the scripting ADR.

| What went wrong | Report it with |
|---|---|
| A programmer error, impossible if the code is correct | an assert tier ([[Assert - Design]]) |
| An expected failure: a missing file, malformed bytes, a full table | a `std::error_code` |
| An unrecoverable failure: allocation, a third-party throw, a dead thread | an exception |

- Each module that reports failures owns **one** error enum and **one** category. The enum
  starts at **1** and has no `Ok`. Success is `return {};`.
- Data comes back through an out-param, or through a sticky error on a stateful object
  (`Reader`).
- An OS or `std::filesystem` error is **mapped** to the module's own code where it arrives, and
  the OS detail is logged there. A layer that cannot act on a failure returns it unchanged.
- In `core`, a `catch` only rolls back and rethrows. Thread and App boundaries catch at the top
  and hand a `std::exception_ptr` to the owner. No public API throws for an expected failure.
- **Migrated in one sweep** (ADR-023 §6, amended 2026-10-09). The categories are `LogError`
  (`base`), `ReadError` (`core`), `FileError` and `WindowError` (`platform`), `ClientError`
  (`client`), `SimulationError` (`app`) and `ProjectError` (editor). Each has a
  `*ErrorTests.cpp` that runs `TechEngineTests::checkErrorCategory` over every code.
- **One known exception:** Scene's and `Transform`'s mutators (`setParent`, `unparent`,
  `reorderChild`, `destroyEntity`, `fromLocalToWorld`, `fromWorldToLocal`, `setLocal`,
  `setWorld`) still return `bool`. One `false` there covers several reasons, and each reason
  needs its lane decided first.

### The worked example

Abridged from the real `FileError.hpp` and `FileError.cpp`:

```cpp
// TechEngine/platform/files/FileError.hpp
namespace TechEngine {
    enum class FileError : std::uint8_t { InvalidPath = 1, NoMount, NotFound, IsADirectory, IoError };

    const std::error_category& fileErrorCategory();

    std::error_code make_error_code(FileError error);
}

template<>
struct std::is_error_code_enum<TechEngine::FileError> : std::true_type {};
```

```cpp
// platform/src/files/FileError.cpp
namespace TechEngine {
    namespace {
        class FileErrorCategory final : public std::error_category {
        public:
            const char* name() const noexcept override {
                return "file";
            }

            std::string message(const int value) const override {
                switch (static_cast<FileError>(value)) {
                    case FileError::InvalidPath:
                        return "invalid virtual path";
                    // one case per code
                }
                return "unknown file error";
            }
        };
    }

    const std::error_category& fileErrorCategory() {
        static const FileErrorCategory category;
        return category;
    }

    std::error_code make_error_code(const FileError error) {
        return {static_cast<int>(error), fileErrorCategory()};
    }
}
```

The function that fails returns the enum value, which converts by itself. The caller declares
the result on its own line (see *Conditions*):

```cpp
std::error_code FileAccess::read(std::string_view virtualPath, std::vector<std::byte>& out) const {
    std::filesystem::path physicalPath;
    const std::error_code resolveError = m_mounts->resolveExisting(virtualPath, physicalPath);
    if (resolveError) {
        return resolveError;
    }

    std::error_code osError;
    if (std::filesystem::is_directory(physicalPath, osError)) {
        return FileError::IsADirectory;
    }
    // ...
    return {};
}

const std::error_code readError = m_files.read(path, bytes);
if (readError) {
    return readError;
}
```

### Gotchas

- **Never give a code the value 0.** `if (error)` means "the value is not 0". A `FileError::Ok =
  0` would also compare **unequal** to a plain `{}`, because the two come from different
  categories.
- **Three placements must be exact, or the enum silently stops converting:** `make_error_code`
  in the enum's namespace (it is found by argument-dependent lookup), the
  `std::is_error_code_enum` specialization in the header, and **one** category instance (the
  function-local static). Two instances are two categories, and their codes never compare equal.
- **`make_error_code` is snake_case on purpose.** The standard library looks it up by that name.
- **The category class sits in `namespace {}`.** It is the one case *Internal linkage* allows:
  every module copies this class, and a copy that keeps another module's class name merges
  silently at link time, so one module prints the other's messages.
- **Migrating a `bool` return inverts every caller that tests it, and they still compile.**
  `true` meant success; an empty code means success and converts to `false`. So
  `REQUIRE(f())` now passes only when `f` fails, and `if (!f())` runs its failure branch on
  success. Find every caller before changing the return type, and rewrite each one through a
  named result (see *Conditions*). S7-D3's migration (#124) had seven such sites, and its grep
  missed six of them.
- **`message()` allocates.** Call it on the failure path only. C++20 has no `std::format`
  support for `std::error_code`, so a log line passes `error.message()`.

## `std::optional`: private members only

**No `std::optional` in a function signature or a public data member.** Decided 2026-10-09
(ADR-023 §1). A function that may have no value returns `bool` and fills an out-param, the same
data shape as *Error handling*. A **private** member may still hold one for late construction
(`Scene::m_events`). It stores the value inline and never allocates. Both alternatives are
worse there: a `std::unique_ptr` allocates, and a "not built" state inside the type leaks into
every one of its methods.

- A third-party API that returns one is unwrapped at the call site (`value_or`, or the
  library's pointer accessor), so the `optional` never reaches our own signatures.
- **Test fixtures are exempt.** A fixture's fields are public by habit, not API, so a fixture
  may hold an `optional` for late construction (`SceneEventTests`, `SimulationThreadTests`).
- `App::renderTiming(out)` and `Client::renderTiming(out)` are the worked example: they return
  whether a renderer is running. `App::renderingActive()` asks only that question, and
  `TimingMetrics` carries a `renderingActive` flag beside its `render` value.

## Initialization: `= value`, not `{value}`

> **A variable that starts at a value spells it with `=`.** `std::uint32_t m_alignment = 0;`,
> not `m_alignment{0}`. Decided 2026-08-08. Applies to members, locals, file-scope state.

Braces stay where they do something `=` cannot:

| Case | Write |
|---|---|
| scalar / enum / pointer with a starting value | `std::uint64_t m_frame = 0;` · `Level level = Level::Trace;` |
| **value-init, no value to state** | `std::array<char, 512> out{};`, bare `{}`; `= {}` is the same brace plus a token |
| aggregate with more than one field | `const Vec3 position{1.0f, 2.0f, 3.0f};` |
| a constructor call, not a value | `std::ifstream file{path};`, `= path` won't compile for an explicit ctor |
| narrowing you want the compiler to catch | braces; `=` truncates silently |
| a constructor's member-init list | `: m_id(id)`, parens; braces only for value-init `{}` or aggregate init |

`std::atomic<T> x = value;` is fine: the converting constructor is not `explicit`, so the
retrofit of `g_minLevel{Level::Trace}` and friends is mechanical.

**Why:** `= 0` reads as *starts at zero*; `{0}` reads as *constructed from a one-element list*,
which is the wrong mental model for a scalar and the wrong shape next to the cases above that
genuinely are construction. Nothing enforces this; no check in our set covers init form.

`base`, `core` and `app` were swept to match on 2026-08-08.

**Member-init lists use `()`, not `{}`.** `= value` is unavailable in an init list, so the
question is parens vs braces. Parens: `: m_id(id), m_buffer(buffer)`. Braces stay for
value-init (`: m_data{}`) and aggregate init. Swept 2026-09-14.

## Members: grouped, with a blank line between groups

> **A class's data members are never one unbroken block.** Group them by the job they serve,
> and put one blank line between groups. Decided 2026-12-20.

```cpp
EditorCommands* m_commands = nullptr;
FlyCamera* m_sceneCamera = nullptr;
HierarchyPanel* m_hierarchy = nullptr;

Entity m_path;
float m_time = 0.0f;
TimelinePlayback m_playback = TimelinePlayback::Stopped;

// While a marker is dragged only this moves; its time is sent once, on release.
Entity m_draggedKey;
float m_dragTime = 0.0f;
```

- **A group is the members that one job reads and writes together**: the injected
  dependencies, the state of one feature, one interaction such as a drag or a context menu.
- **The blank line is the only separator.** No banner and no label comment above a group; see
  *Comments*.
- A comment that earns its place (a gotcha) sits directly above the member it is about. When
  that member opens a group, the comment opens the group.
- A class with only a few members that all serve one job is one group.
- Nothing enforces it. `.clang-format` keeps one blank line and removes extra ones, so a
  single blank line is all a group gets.

## Loops: post-increment in the `for` step

```cpp
for (int i = 0; i < 10; i++)
```

`i++`, not `++i`. Decided 2026-08-03. The step expression's result is discarded, so the two are
identical for scalars and for any sane iterator; `i++` is what the loop idiom reads as. Nothing
enforces it; no clang-tidy check in our set covers increment form.

Applies to the `for` step only. In an expression whose value is used, write what the expression
actually needs.

## Conditions: no declaration inside an `if`

```cpp
const std::error_code readError = m_files.read(path, bytes);
if (readError) {
    return readError;
}
```

Not `if (const std::error_code error = m_files.read(path, bytes))`. Decided 2026-10-09. The call
reads as a statement, and the test reads as a test. The same goes for the C++17 init-statement,
`if (auto x = f(); x)`.

- **Two results in one scope get two names** (`readError`, `parseError`), both `const`. Never
  reassign one variable: a reused name means different things on different lines, and a stale
  value can slip past its check.
- Nothing enforces it.

## Unit tests: try to break the contract

Write the most rigorous tests the unit's contract warrants. Start from its invariants, then
exercise normal use, legal extremes, invalid inputs, failure and rollback, repeated or
out-of-order operations, and state and lifetime transitions. Combine conditions that could
interact; a collection of isolated happy paths is not enough. Push sizes and counts to their
meaningful limits with deterministic cases, including overflow or exhaustion where relevant.

Assert the resulting state and invariants, including after failure and recovery, not just a
return value. Seek every plausible edge case for the contract, and record any important gap
that cannot be tested yet. Each test should be able to catch a real defect rather than mirror
the implementation or repeat another case.

## Changing code: adapt the owner, never bolt on

> **New behaviour goes into the code that already owns the job.** Rewrite the line, extend the
> record, change the signature. Do not add a structure or a call beside it that works around
> what it does. Decided 2026-11-17, after S11-T6's first scaffold did the first three below.

| Smell | Seen in | Do this instead |
|---|---|---|
| **A parallel structure**: a new list, map or flag that holds a fact about things an existing structure already owns | `m_uploadedTypes` beside `m_types`, each naming a type | Add the field to the owner's record (`TypeRecord::uploaded`), and look it up where the record is already found |
| **A compensating call**: new code runs before or after an existing line to rescue or undo what that line does | `retirePayload(entry)` placed before a move-assign that destroyed the old payload | Rewrite the line so the effect is explicit at one decision point (`std::exchange`, then one call that keeps or drops the old value) |
| **A lookup the data cannot answer**: a function's input lacks the key its job needs, so it would scan or need a new index | `finishUploads(tokens)` had to find an entry from a token alone | Carry the key the caller already holds (`FinishedUpload{slot, token}`) |
| **A second copy of machinery** that exists elsewhere | a hand-written queue where an existing queue type already has the same contract | Reuse or extend the existing one. When the contracts really differ (`PacketMailbox` keeps only the latest packet, `UploadChannel` may never drop a record), say so in the PR, not in a comment |

- **Expect deletions.** A change that alters existing behaviour almost always rewrites or removes
  existing lines. A diff that only adds, on a card that changes behaviour, is the signal to look
  for one of the smells above.
- **Interim code is allowed only when a named card replaces it**: its done clause, or a
  `TODO(<card ID>)` at the code, says what goes. Without one, it is a bolt-on.
- **A scaffold obeys this too.** Its stubs sit inside the rewritten code, not in a new call
  beside the old line.

### Asset path helpers live in `AssetPaths`

A function that takes apart or builds an asset path, a file name, an extension or a side folder
is a static member of `AssetPaths` (`apps/editor/src/assets/index/AssetPaths.hpp`). Look there
before writing one, and add a missing one there. Never add it as a private helper to an importer, a
panel or a command, and never start a second helper class for it. Decided 2026-12-01 (S12-T14),
after `sideOf`, the extension check and the last-segment cut had each been written in two or three
classes.

## CMake

- **Module libraries → real target `TechEngine<Module>`** (`TechEngineBase`, `TechEngineCore`).
  Refines the illustrative `te_<module>` spelling in ADR-008 §2.
- **Link the `TechEngine::<module>` alias, never the real name**: the real name is
  IDE/build-output-facing only.
- Module `CMakeLists.txt` files stay **declarative**: sources and deps. Anything with an `if()`
  or a loop goes in a `cmake/*.cmake` helper (ADR-008 §1).
- **Explicit source lists, never `GLOB`** (ADR-008 §2, kills v1's F6).
- **Visibility:** `PUBLIC` iff the dep appears in the target's *public headers*, else `PRIVATE`
  (ADR-008 §8). Link what you use, directly.
- Generator expressions over `if()` for per-config values: Windows is multi-config, so the
  config is unknown at configure time.

## Open: decide when they first bite

Flag these as they come up; each becomes a rule above.

| Item | Current | Notes |
|---|---|---|
| ~~`enum class` value casing~~ | **`PascalCase`**, ratified Jul 30 | First real enum: `Level` (S2-T2). |
| ~~Nested impl namespace~~ | **`TechEngine::internal`**, ratified Jul 30, respelled 2026-08-27 | Macros need a non-curated target to call; the "one flat namespace" rule applies to *curated* API, not plumbing. The Jul 30 spelling was `detail`; S4-T2 respelled it. |
| ~~File-scope state prefix~~ | **`g_camelCase`**, ratified Jul 30 | `g_` earns its place: `static` marks linkage but doesn't distinguish mutable state from constants at a glance. |
| **Ownership / smart pointers** | undecided | Fixes v1 F13. Proposed default: value + **handle** (index + generation); `unique_ptr` = single heap ownership; raw ptr/ref = non-owning, never deletes; `shared_ptr` only for genuine shared + unclear lifetime. Trigger: first real ownership decision. → [[Backlog]] |
| **Grouping functions no instance owns** | a type with only `static` members (`FrameExtraction`, `Camera::findMainCamera`, `AppTestAccess`) | Miguel wants related free functions tied to something, not scattered (S11-T4, 2026-11-16). The other option is a named namespace such as `TechEngine::FrameExtraction`, which *Naming*'s "one flat `TechEngine`" rules out today. A type allows a private helper and needs no new rule; a namespace reads as plain functions and allows `using`. Trigger: the next set of related functions that no type owns. |
| const-correctness | `misc-const-correctness` on in `.clang-tidy` | Mechanical for locals. Open: params/methods by hand? |
| ~~Error handling~~ | **`std::error_code`**, ratified 2026-10-09 | [[ADR-023 - Public error handling]], S7-D3. The rule is *Error handling* above; it also closed the `[[nodiscard]]` revisit and banned `std::optional` from signatures. |
| ~~**Target naming scheme**~~ | **`te_` = build-only, everything shippable is Pascal**, ratified 2026-08-10 | Shipping libs `TechEngine<Module>` · build-only/interface `te_*` · tests `TechEngine<Module>Tests` · leaf exes bare (`editor`, `runtime`) · alias lowercase `TechEngine::core`. The trigger fired at S3-T13: `te_test_support` (shared test helpers, INTERFACE) took its spelling from the principle with no new decision. Prior spellings that don't match and are not adopted: ADR-008 §6 `te_<module>_tests`, v1's `TechEngineEditor`. |

## Related

- [[B4 - Code Conventions]]: the vault-side note; now a pointer here + history.
- [[ADR-008 - v2 build & testing baseline]] §1 §2 §8 · [[ADR-006 - v2 core architecture & module layout]] §3
- `.clang-format` · `.clang-tidy`: the mechanical subset.
- `CLAUDE.md` → "Code conventions": the short subset AI loads every session.
