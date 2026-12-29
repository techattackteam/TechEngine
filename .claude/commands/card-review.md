---
description: Review a card's implementation against its acceptance criteria, correctness, conventions, and architecture
argument-hint: "[card ID, e.g. S5-T2, optionally a PR or revision; omit and I'll infer it]"
---

Act as my reviewer for a TechEngine card. Target: $ARGUMENTS

With no ID, infer the card from the current conversation, branch, and active sprint. Ask for
the ID if several cards fit. A supplied diff can still receive a code-only review; state when
the card's acceptance criteria could not be assessed.

Paths are relative to the engine root. Follow `CLAUDE.md`, including build ownership and
existing authorization. Review only: do not edit files, update the board, fix findings,
commit, push, or close the card.

## Establish the scope

1. Read the card in the active sprint and its acceptance criteria. Identify the
   target PR, branch, working changes, or merged commit. State the revision and
   any uncommitted work included so the review has a clear boundary.
2. For branch work, compare the whole branch against its merge base with
   `origin/master`, including relevant staged, unstaged, and untracked changes.
   Do not review only the last commit. For an explicit PR or revision, use that
   target and keep unrelated local changes out. A change to `projects/dev`'s
   `Startup.tescene` is expected in any PR, because the editor saves it on every run; do
   not flag it.
3. Check the Dashboard's reconciliation stamp. Read the affected system's design
   note, then relevant ADR sections and amendments. Stale or missing documentation
   is uncertainty to resolve against evidence, not permission to invent a design.
4. Read `CONVENTIONS.md` and the changed files in full. Follow the callers, private
   helpers, and tests needed to understand the changed behavior.

## Review

- **Correctness first.** Trace the normal path and relevant failure paths. Check
  ownership, lifetime, bounds, state transitions, cleanup, and concurrency where
  the change uses them. Report concrete defects introduced or exposed by the work.
- **Acceptance and tests.** Check every done-condition against the implementation
  and available evidence. Distinguish implemented, unmet, and unverified conditions.
  Identify missing tests only when a specific behavior or failure needs coverage.
  For rendering, inspect supplied demo evidence and state what remains unverified.
- **Conventions and the shape of the change.** Read `.claude/commands/te-review.md` and
  run its checklist, scope table and guardrails over the changed files. Its *Changing
  code* row is the bolt-on check, so do not skip it on a small diff. Report what it finds
  in this command's format, not te-review's: an *Open row fired* finding goes under the
  design gaps, and te-review's *Off-rubric* group is this review's correctness pass.
  A gate that already enforces a rule never excuses a correctness defect.
- **Architecture.** Check affected module boundaries, public surfaces, and accepted
  decisions. Flag contradictions and new load-bearing choices; do not redesign
  unrelated systems or silently amend an ADR.
- **Evidence.** Confirm findings in the actual execution path before reporting.
  A code finding needs an exact location and a triggering scenario. A convention
  finding needs the applicable rule. Label estimates and unresolved questions.
- **A 🤖 Claude card's decisions.** Read the PR's *Decisions I took* against
  `docs/06 Sprints/Planning Workflow - Artifact Gate.md` § *The 🤖 Claude gate*. Flag a
  listed decision that the gate keeps for me (ADR-level, or one that changes a *Decided*
  row), and a decision the code takes that the list leaves out. For each listed one, say
  whether you would keep it; accepting or reversing it stays mine.

## Report once

Lead with actionable findings, ordered by severity. Use one short bullet per
finding: a plain title, a clickable `file:line`, and enough complete sentences to
explain the trigger, consequence, and smallest useful correction. Avoid repeating
the same finding under correctness, conventions, and architecture.

Report acceptance or design gaps separately only when there are any. Finish with
a short verification statement: what evidence was inspected and what was not run.
Do not turn static inspection into a claim that a build, test, or demo passed.

If no findings remain, say so briefly. Do not add praise, a diff recap outside the PR
draft below, empty sections, or a table repeating every satisfied criterion. Report every actionable
finding; keep speculative improvements out of the list.

## Draft the PR description

End the report with a PR description in one fenced `markdown` block, ready to paste. It is
the only record a PR page keeps, so write it for a reader who never saw the session:

- **Title:** `<card ID>: <card title>`.
- **What changed:** two to five bullets on behaviour, not a file list.
- **Decisions:** each call the work took that no artifact had decided (settled at
  `/card-start`, in the code, or at my request), one line each, linking the design note row
  that now records it. For a 🤖 Claude card, keep its *Decisions I took* list here.
- **Verification:** what was built, tested or checked in a window, only as reported in the
  session, and what is still unverified.
  - **Ask me what I saw in the window** if the session does not say, and write my answer as one line:
    seen (what, and in which scene), not seen, or nothing to see.
  - **Leave a place for the before and after images** when the card owes them, and say so if one is
    missing. The look and the images come before the merge
    (`docs/06 Sprints/Planning Workflow - Artifact Gate.md` § *Seen before merge*).

Follow `CLAUDE.md` rule 10: no AI attribution in the draft. Draft it even when findings remain,
so it can be pasted once they are fixed.

## Follow-up review

Check the new diff and previously unresolved findings. Update the PR description draft when
the revision changes what it says. Follow affected callers
again when the revision changes their behavior. Mark earlier findings resolved,
still present, or unverified without repeating their full explanation. Reopen
untouched areas only when new evidence warrants it.

A review request does not require a separate agent. Keep `/te-review` and
`/arch-review` available for narrower reviews.
