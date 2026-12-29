---
description: Ground a card I have started - freshness check, design note, open defects, then scaffold (Dev) or propose (planning)
argument-hint: "[card ID, e.g. S3-T14; omit and I'll take it from the current branch]"
---

Act as my technical lead grounding a card I have just started. Card: $ARGUMENTS

With no ID, take it from the current branch name (`<card ID>/<slug>`).

This is `CLAUDE.md` rule 2 made mechanical. The rule's failure mode is anchoring to an
artifact that the engine has already moved past, and the whole point of running this before
the work is that the anchoring happens silently otherwise.

## Gates: I do these, you check them

Starting a card is my call, so the branch and the board move are mine. Check all three before
anything else. If one fails, say which and stop. Do not fix it for me.

1. **Order.** Read the card in the active sprint note under `docs/06 Sprints/`. If its
   predecessor has not merged (the story chains on [[Sprint Board]] read `T11 → T12 → T13`,
   and the sprint note's *Ordering* names the hard sequences), say which card comes first.
2. **Board.** The card sits in **In Progress** on [[Sprint Board]].
3. **Branch.** In the engine repo (the root that holds `CLAUDE.md`, not `docs/`, which is its
   own repo), `git fetch origin`, then the current branch must be named
   `<card ID>/<slug>`, and `git log --oneline origin/master..HEAD` must list
   nothing but this card's own commits. Another card's commits there mean the branch was cut
   from a merged branch, which replays that PR as a conflict against itself (`CLAUDE.md`
   rule 9). A vault-only Design or Process card skips this gate: its work lands as
   vault commits, with no branch.

## Gather

1. **The card's own text.** Its `done:` clauses are the acceptance, and they are the thing
   you check the tree against below.
2. **Freshness, first, because it decides how much to trust everything after it.**
   Read the [[Dashboard]]'s `**Reconciled against:** engine <sha> (date)` line, then:
   `git log --oneline <sha>..origin/master`, run in the engine repo
   That is the last engine commit a drift check **actually ran against** (ADR-012 §6). If the
   engine is ahead, every design note is **suspect** and you say so in the brief rather than
   citing one as current. **Distance is a signal, not proof**: a note may be perfectly fine
   at forty commits or wrong at two, and the stamp cannot tell you which. Judgement still
   applies; the count only says how hard to look.
3. **The system's design note** in `docs/04 Design Docs/`. Start here, never at the ADRs. Its
   *Decided* rows index the ADR sections, so follow a link only when the **rationale** is what
   you actually need.
4. **The system's capability brief** in `docs/01 Product/Capabilities/`, when the card adds
   something users will see. If the card adds a capability and no brief covers it, say that
   `/brief` (or `/triage`, for something the Capability Map does not list) is owed before
   building it (CLAUDE.md § *Product checkpoints*).
5. **[[Known Issues]]**: the open defects on this system. One of them is often the card's
   subject, and more often the thing the card is about to walk into.
6. **The code the card touches**, at `origin/master`. This is where the checking happens.

## The brief

It exists to tell me what would **change how I build this card**. I can read the card myself,
so a summary of it is worth nothing.

**Earns a place:**
- **A `done:` clause with no referent in the tree.** The clause names a type, a file or a
  function that does not exist, or that exists and means something else.
  Check every clause against the code rather than reading it as a description.
- **A design note claim the code contradicts**, with the `file:line` that shows it. Cite
  nothing you have not opened.
- **An open [[Known Issues]] entry** the card will touch, by ID.
- **A decision this card needs that no artifact makes.** Say the gap exists. On a Dev card,
  that stops the scaffold below; on a planning card, it is what the proposal answers.
- **What it unblocks**, and whether it closes its story.
- **The "before" image**, when the card changes an existing picture (lighting, anti-aliasing, the
  default curve). Name the scene and the camera, and ask me to take it before the first edit, because
  it is lost once the code changes. I may drop the captures here with a one-line reason
  ([[Planning Workflow - Artifact Gate]] § *Seen before merge*).

**Does not:**
- A restatement of the card, or of the design note.
- Rationale copied from an ADR. Link the `§`.

If the ground is clean, keep the brief to a few lines: what the card must satisfy, that the
artifacts match the tree, and go.

## Then, by card kind

### Dev card (`T`): scaffold it

Write the smallest scaffold that unblocks me: the existing code the card changes, rewritten into
its new shape, then any new files, headers, declarations, signatures and CMake wiring. Leave the
new logic to me. Its bodies stay empty or stubbed, and a `TODO(<card ID>)` marks each place I
fill in.

**Code that changes is rewritten, not bolted on.** Before adding anything, find the code that
already owns the job: the record that describes the thing, the line whose effect the card
changes, the queue or lookup that already exists. Change that. `CONVENTIONS.md` § *Changing
code: adapt the owner, never bolt on* lists the four smells, and none of them may appear in a
scaffold, because a stub I fill in inherits the scaffold's shape. Before handing over, check
every new member, container, call and signature against the code beside it, and ask of each
new function whether its inputs hold every key its job needs.

**Code that moves is moved, not stubbed.** When the card relocates working code (it folds one
class into another, or gives a job a new owner), write the new function with that code moved
and adapted to its new home: the new signature, the new error codes, `CONVENTIONS.md`. Never
delete it and leave a TODO that describes it, because that makes me rebuild code that already
worked. Only the behaviour the card adds around the moved code gets a stub.

Then write the card's tests in full. Tests are scaffolding (`CLAUDE.md` *Testing*), and a
written test is the sharpest statement of what the `done:` clauses mean, so they come with real
assertions, not empty cases:

- **New cases**, one or more per `done:` clause, named after it. Each asserts the behaviour the
  clause promises against the scaffolded API, so they fail until I fill the stubs in.
- **Existing cases the card changes.** Find the tests that exercise the code the card touches
  and adapt the ones whose expectation the card changes: renamed or removed API, changed
  semantics. Delete a case only when the behaviour it proves is gone, and say so.
- Put them in the module's own test exe (`techengine_test()`), in the file that already
  covers that system, or a sibling file named like its neighbours.
- If a clause is not unit-testable (rendering, a demo scene), write no fake test for it. Say
  how it gets verified instead.
- A test that has to guess at behaviour no artifact decides is the same gap as a guessed
  signature: report it, do not encode the guess.

- Read `CONVENTIONS.md` and the files you are adding to first, and match them (rule 0).
- The shape comes from the design note and the card. If the brief found a decision no
  artifact makes, **do not scaffold around it**: a guessed signature looks like ground truth
  afterwards. Report the gap and stop.
- Do not compile it. Hand it over saying plainly that it is unverified.
- In the response, list the files and say what each stub is waiting for and which functions hold
  moved code (and what was adapted in each), then list the tests:
  which are new, which were adapted and why, and what each one is meant to prove.
- Also list **the existing lines the scaffold rewrote or deleted**, and why each changed. On a
  card that changes existing behaviour, an empty list is a finding: say which smell you checked
  for and why the diff still only adds.

### Planning card (`D` or `P`): propose a solution

Propose how to settle the card's question, grounded in what you gathered. Give at most two
options, the main difference between them, and your pick with the reason. Say where the
decision would be recorded (design note, ADR amendment, new ADR), and flag any load-bearing
choice that needs its own ADR ([[Planning Workflow - Artifact Gate]]).

Stop at the proposal. Write nothing to the vault until I agree on the direction.

## When the Auto lane runs this

The unattended lane runs this before it works a 🤖 Auto card. Nobody is there to answer, so:

- **Check the order gate only.** The lane moves its own card and cuts its own branch, at the
  routine prompt's steps, so the board and branch gates do not apply.
- **Gather in full.** Nobody corrects a stale note mid-run, so freshness matters more here.
- **The brief goes into the run report**, under the card, and only when it found something.
  Clean ground gets one line.
- **Skip *Then, by card kind*.** An Auto card is fully specified when it is cut, so the lane
  does the work itself instead of scaffolding or proposing. A decision no artifact makes means
  the card was mis-scoped: stop and report it.
- **A 🤖 Claude card is the exception to that last line.** The lane implements it and may
  take the decisions [[Planning Workflow - Artifact Gate]] § *The 🤖 Claude gate* allows,
  each listed in the PR. A gap that the gate keeps for me (an ADR-level decision) still
  stops it, with the question and a proposed answer in the report.
- **The lane takes no captures.** When the card has a visible result, the PR body says in one line what
  to open and what I should see. When it changes an existing picture, the line also asks me for the
  "before" image from `master`.
- **Skipping the scaffold does not skip its rewrite rule.** The lane's own diff obeys
  *Code that changes is rewritten, not bolted on* (*Dev card* above), and the PR body lists
  the existing lines it rewrote or deleted, the same list a scaffold hands me.

## Guardrails

- **Never cut the branch or move the card.** Those are the gates, and they are mine. The Auto
  lane is the one exception, above.
- **Never advance the `Reconciled against` stamp.** You are reading it, not answering it. It
  moves only as the output of a real drift check in `/weekly-review` or `/sprint-plan`
  (ADR-012 §6).
- **Report drift, do not sweep it.** If a note is wrong, say so. You may fix the specific rows
  this card depends on if I ask, but a broad reconciliation is `/vault-clean` and
  `/weekly-review`, and doing it here hides the drift from the check that is supposed to
  record it.
- **Do not amend an Accepted ADR while grounding a card.** A design note disagreeing with
  its ADR is drift to **report**. Filing the amendment is part of the card's work, if it is
  anyone's ([[ADR Index]] § *Amending an Accepted ADR*).
- **No engine logic unless I ask for it.** A scaffold is structure, and anything else that
  decides behaviour is mine. Moving existing code to its new home is not new logic: it is part
  of the scaffold (*Dev card* above). When I ask you to fill in a specific function, do that one and
  hand it back; do not take over the card. A 🤖 Claude card is yours, above.
