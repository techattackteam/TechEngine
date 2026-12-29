---
description: Close a merged card - board Done entry, design note, Known Issues, backlog, Dashboard
argument-hint: "[card ID, e.g. S3-T12; omit and I'll infer it]"
---

Act as my technical lead closing a **merged** card in TechEngine. Card: $ARGUMENTS

**GATE: check before writing anything.** A card is closed by the merge, not by the work
being finished. Confirm the card's PR is merged into `origin/master`
(`git fetch origin && git log origin/master --oneline -10`). If it is not merged, stop and
say so. Nothing below runs on unmerged work. A vault-only Design or Process card has no PR:
its gate is its work commit on the vault's `origin/master`, and the branch check below does not
apply.

**Then check the branch link.** Read the head branch of each merged PR the card is closing
against: `gh pr view <n> --json headRefName`. The name must start with `<card ID>/`, because
that prefix is the only link from a squashed commit back to its card. On a mismatch, stop and
say which PR carries which branch: either the wrong card is being closed, or the PR was cut
under another name and the link is already lost.
- **A card that landed in halves passes.** Several merged PRs may carry its prefix, and each
  is checked on its own. An open PR that also carries the prefix is not a mismatch; whether
  the card can close yet is the merge gate's call above.
- **A `sweep/…` branch passes.** It is the autonomous lane's code sweep and has no card, so
  there is no link to guard and nothing on the board to close.

## Gather first

- **The card's own text**, in the active sprint note under `docs/06 Sprints/`. Its `done:`
  clauses are the acceptance you are closing against. Read them before the diff, so the diff
  is judged rather than summarised.
- **The squashed commit**: sha + PR number. The branch was named `<card ID>/<slug>`, which is
  the only link from a squashed commit back to the card (ADR-012 § *Consequences*).
- **The diff**: `git show --stat <sha>`, then read the files that carry the decisions. Not
  every file.
- **The PR itself**: `gh pr view <n> --comments`. The merged diff is the end state, so it
  cannot show what was written and then deleted, what review caught, or which findings were
  logged rather than fixed. Those are usually the best lines in the entry, and they exist
  **only** in the PR conversation.
- **The system's design note** in `docs/04 Design Docs/`. The card was written against it, so
  it is the thing the card may have landed calls against.
- **The two most recent Done entries** on [[Sprint Board]]. They are the format reference.

## The entry records deviations, not the diff

This is the whole rubric. A Done entry exists so that six months later I can see **what the
card taught**, which the git history cannot tell me.

**Earns a place in the entry:**
- A `done:` clause that had **no referent**, or turned out to mean something other than what
  it said.
- A call that landed **against the design note as written**, plus where the note now records it.
- Something written and then **deleted before it shipped**, and why.
- A review finding that changed the design. Anything **logged not fixed** gets a
  [[Known Issues]] ID and is named by that ID.
- A wrong assumption, a build break, or a process slip worth a **retro line**. Tag it as one.
- What the card **unblocks**, and whether it completes its story.
- **Whether its result was seen**, always, copied from the PR's *Verification*: seen, not seen, or nothing
  to see. Do not ask me again. If the PR does not say, write "not recorded". A capture that was dropped
  stays dropped and gets no [[Backlog]] entry ([[Planning Workflow - Artifact Gate]] § *Seen before merge*).

**Does not:**
- A restatement of the diff, a file list, or line counts.
- "All tests pass." CI is the gate; the entry is not where that gets claimed.
- Rationale already written in an ADR or a design note. Link it.

**Keep it to about five lines**: the card line with its PR and date, then the deviations. If
nothing surprised, one sentence and the seen line are the whole entry. A lesson that needs more room belongs in the
design note or a [[Known Issues]] row, linked from the entry. A padded entry teaches me to skim
the column; never compress a sentence to fit, cut a point instead.

## Then write, in this order

1. **[[Sprint Board]]**: move the card out of In Progress or Review / Demo into Done, newest at
   the top, and write the entry.
2. **The sprint note**: tick the card, and any *Definition of Done* line it satisfies. A DoD
   line carries its evidence: date, sha, PR.
3. **The design note**: record the calls the card made against it, in place. Link the ADR
   section, never copy its rationale. If a decision now contradicts an Accepted ADR, that is a
   finding for me, not an edit.
4. **[[Known Issues]]**: one row per logged-not-fixed finding, using the ID the entry cites.
5. **[[Backlog]]**: anything discovered mid-card that was not the card (CLAUDE.md rule 5).
6. **[[Dashboard]]**: bring the *Now* table in line with the board. **Rewrite Current focus,
   never append to it**: two or three sentences on what is in flight and what comes next. The
   history of closed cards is the board's and the sprint note's job. Update **Top blocker** if
   this card was the blocker or cleared it. If the card completes a
   milestone, update that milestone's row in *Plan*. Touch nothing else. The stamp, the
   latest-check paragraph and *Health check* belong to the review ceremonies.
7. **Report**: what you changed, and what needs my call. Then stop.

## When the Auto lane runs this

The unattended lane closes its own cards only: a 🤖 Auto or 🤖 Claude card a fire worked, once
the gate above passes. It never closes an attended card, even a merged one; that close stays in my
session, where the context for the entry is.

- Every step above applies, the Dashboard's *Current focus* included.
- Step 7's report goes under *Needs you* in the run report, and the close's vault edits are
  committed with that report.
- An entry built only from the card, the PR and the diff says so when the PR has no review
  conversation, because then nothing records what was rejected along the way.
- **A 🤖 Claude card's entry names every decision I reversed in review**, from the PR's
  *Decisions I took* and its conversation. Reversals are what the retro counts.

## Guardrails

- **Never advance the Dashboard's `Reconciled against` stamp.** That is the output of
  `/weekly-review` or `/sprint-plan`, and only after a real drift check. A stamp advanced as a formality converts unknown
  freshness into a false "checked" (ADR-012 §6).
- **Do not amend an Accepted ADR during a close.** A card whose *work* was an amendment
  already landed it in its own PR. If closing reveals an ADR that now owes one, that is a
  finding for the report, never a close-time edit
  ([[ADR Index]] § *Amending an Accepted ADR*).
- **Do not review the code.** Findings come from the card's review, already logged in the PR.
  A fresh defect you spot while reading the diff is not a close finding, and inventing
  [[Known Issues]] rows out of new analysis makes every close an unplanned code review. That
  is `/card-review`'s job. Mention it to me in the report instead.
- **Never claim a build, test or CI result you did not see.** The merged PR is the evidence.
  If something is unverified, the entry says so.
- The vault is its own repo and commits straight to its `master`. Do not commit unless I ask.

This is a bookkeeping ritual; no engine implementation.
