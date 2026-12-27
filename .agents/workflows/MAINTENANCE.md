<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->
# Maintaining instructions and source documentation

## Agent Skills

Specialized procedures are stored under `.agents/skills/<name>/SKILL.md` in
the open Agent Skills layout. Each skill has unique single-line YAML
frontmatter: `name` matches its directory and `description` starts with
`Use when`, stays within 300 characters and states its exclusion boundary.
Longer file maps, review matrices and reconnaissance prompts live in the
skill's `references/` directory.

Every `SKILL.md` keeps the sections enforced by
`tests/check-agent-skills.cmake`: `Activate when`, `Inspect first`,
`Reference sources`, `Reconnaissance`, `Parallel implementation`,
`Conventions`, `Known issues and decisions`, `Do not`, `Prepare for CI`,
`Maintenance & Continuous Learning`, `Tracking` and `References`. The README inventory, `expected_skills` and
skill directory names must move together. UI translation work uses the
`openi2pd-i18n` skill; protocol/wire text remains English.

Discover skills by reading `.agents/skills/README.md` and then only the
skills relevant to the task. Combine a subsystem skill with a second skill
when a change crosses boundaries, but do not load every skill for every
task. Use `openi2pd-agent-coordination` for significant multi-step or
delegated work; it provides operational procedures and scenario handling for
the normative policy in `## Sequential prompt execution and subagent
coordination`. `AGENTS.md` remains the source of permanent policy; skills add
procedures and must not override this file. Do not duplicate normative policy
in a skill or reference: link the single `AGENTS.md` owner and keep only the
subsystem procedure, file map, invariant or review step. If a rule changes,
update the one owner and remove the stale copies in the same increment.

Skills are maintained with the code. When a component, path, test or policy
changes, update the owning skill and its references. Keep shared-interface
changes under coordinator review. A subagent that identifies a needed
tracking change reports it to the coordinator; the coordinator owns
concurrent edits to `.agents/tracking/TODO.md`, `ROADMAP.md` and `.agents/tracking/PROGRESS.md`.

## Continuous Agent & Skills Maintenance

This rule applies to every repository change: source, tests, configuration,
dependencies, documentation, workflows, packaging, architecture and agent
knowledge itself. Perform one complete synchronization review at task end;
repeat it only when that review finds an error that is corrected.

1. Inspect the root `AGENTS.md`, every more-specific `AGENTS.md` on affected
   paths, `.agents/skills/README.md`, and the relevant `SKILL.md` files. Also
   identify applicable `.agent.md`, `.github/agents/`, `.github/skills/`,
   `.claude/skills/`, `.cursor/rules/`, Copilot and other tool instruction
   files present in the repository.
2. Select skills from their responsibilities and file maps. Review adjacent
   skills when APIs, build graph, CI, platform behavior, security or packaging
   crosses ownership boundaries; do not read unrelated skills merely to claim
   coverage.
3. Every repository change must include a meaningful, reusable update to at
   least one applicable instruction or skill file. Update existing knowledge
   when behavior, paths, assumptions, commands or validation procedures
   change. Create a skill only when a durable distinct procedure has no
   suitable owner; update its README inventory and static contract together.
   Never add cosmetic edits, timestamps or empty changes to satisfy this rule.
4. Keep specialized agents synchronized with their skills and this root
   policy. Every `.agent.md` must include `Post-Change Knowledge
   Synchronization`; every skill must include `Maintenance & Continuous
   Learning` and link back to this policy. Skills add their domain procedure
   without copying the full normative policy.
5. Remove obsolete or duplicated instructions, validate local references, and
   update examples and validation commands affected by the implementation. If
   an update cannot be made, document why and report the task incomplete.
6. Prepare the manual-CI invocation of
   `perl scripts/validate-agent-knowledge.pl --scope worktree` (or
   `--scope range --base BASE_SHA --head HEAD_SHA` when reviewing a branch)
   and the owning compile-free checks; do not execute them locally under the
   static-only policy. The checker verifies structure and substantive text
   changes, not semantic relevance; explain in the final report why the update
   helps future work and which checks remain pending manual CI.
7. Report agents and skills reviewed, instruction files changed, reusable
   knowledge added/corrected, checks prepared and synchronization status in the
   final `Agent & Skills Synchronization` section.

The `agent-maintenance.yml` gate is also manual-only and runs the compile-free
agent/skill synchronization checks on demand. Build, test, packaging and
release validation stay manual-only: `workflow_dispatch` entry workflows may
call dedicated `reusable-*.yml` workflows, but automatic triggers remain
forbidden. This does not change branch protection settings.

### Shared Agent Knowledge Validation Contract

The manual CI gate uses
`perl scripts/validate-agent-knowledge.pl --scope worktree` and the contract
suite `prove -v tests/agent_knowledge_validator/test_validator.t`; prepare
both for manual CI and do not execute them locally under the static-only
policy. The validator requires Perl 5.16+
and Git, uses only core modules, and publishes contract version `1.0.0`. All
adopting repositories share the same CLI, AK001-AK006 identifiers, output
schema, and exit codes (`0` pass, `1` policy failure, `2` execution/configuration
error). For a branch review, pass both revisions with
`--scope range --base BASE_REF --head HEAD_REF`; compare from their merge base.

Read [Agent Knowledge Validation Contract](agent-knowledge-validation.md)
for the complete rules, JSON schema, optional repository configuration,
warning semantics, and extension process. AK004 and AK006 can require human
review; their warnings do not prove or disprove semantic correctness. Keep the
Perl implementation and black-box Test::More suite synchronized across
adopting repositories; the former Python implementation is historical
provenance, not a runtime compatibility shim. Preserve the shared observable
contract rather than byte identity with a different language implementation.
Repository-specific requirements belong in the documented TOML
configuration or a stable `AKX...` extension, never in a private fork of the
shared rules. The manual GitHub workflow runs the same tests and worktree command;
it does not edit files or require secrets.

### Mandatory Definition of Done

- [ ] Repository changes implemented.
- [ ] Relevant agent instructions reviewed.
- [ ] Relevant skills reviewed.
- [ ] Affected AGENTS.md / SKILL.md files updated.
- [ ] Obsolete knowledge removed.
- [ ] New reusable knowledge incorporated.
- [ ] Agent and skill references validated.
- [ ] Automated maintenance checks passed.
- [ ] Final synchronization status reported.

If any item fails, correct it or explicitly declare the task incomplete and
state the limitation. Never present structural checks as proof of semantic
relevance.

This policy governs edits to AGENTS.md, agent definitions, skills and the
maintenance policy itself. After such edits, inspect the complete policy,
agent/skill contracts, references, discovery index and workflow guard once.

### Security, tracking and source-documentation details

1. Identify which statements in `AGENTS.md`, the owning `SKILL.md`/references,
   technical documentation, tests and workflows the change may invalidate.
2. Re-read the affected files and compare them with the real code, paths,
   APIs, status and limitations.
3. Update them when the change introduced reusable knowledge, a decision, a
   new limitation, a corrected procedure or a stale reference.
4. Add a `Known issues and decisions` entry to the owning skill when a
   non-obvious choice, previously investigated error, platform limit or
   pending validation should survive the session.
5. Update `.agents/tracking/TODO.md`, `ROADMAP.md` and/or `.agents/tracking/PROGRESS.md` using the declared status
   vocabulary. Keep the detailed chronology in `.agents/tracking/PROGRESS.md` and link technical
   references instead of turning a skill into a changelog.
6. Use only static source/link inspection and read-only Git checks such as
   `git diff --check`; prepare static CMake contracts and text parsers for
   manual CI and record that dynamic validation remains pending.
7. Remove duplication: a skill must not restate a normative `AGENTS.md` rule,
   a service/packaging value owned by another skill or a generated list. Link
   the owner and keep the procedure that this subsystem adds. A relevant
   change is not complete until this review and the substantive instruction
   update are recorded in the task report; the update may be an AGENTS file,
   agent definition or relevant skill rather than a skill specifically.

Security fixes additionally require a negative compile-free contract or a
focused regression that pins secret redaction, lifetime ownership, bounds and
failure behavior. A size cap alone does not mitigate slow clients: inspect the
executor for blocking calls, deadlines and admission quotas.

### Authorized formatting and lint review

After a formatting-related CI failure, inspect direct source needles, regex
extractors and mutation fixtures across all affected languages. Every negative
fixture must prove that its intended mutation occurred. Parse a closed literal
grammar when commands are wrapped; do not evaluate workflow expressions or
normalize quoted data to make a source contract pass.

Formatting and static lint do not authorize compilation or test execution.
Use checked-in language configurations, inventory maintained tracked inputs,
exclude generated/vendor files, preserve modes and keep backup reports outside
the tree. Index projections must record a symlink target with readlink,
not the referenced file contents; check mode 120000 entries separately.
Compare formatting against the pre-format working copy so prior
functional changes remain intact. Review string-based source contracts after
formatting; formatter success cannot certify their semantic assertions.

## Source documentation policy

- New code must include documentation appropriate to its complexity and
  audience. Public APIs must state their contracts, including ownership,
  lifetime, preconditions, failures and synchronization when relevant.
- Explain security decisions and the invariants enforced at trust boundaries;
  describe current guarantees and track unfinished protections separately.
- Update affected comments whenever implementation or interfaces change.
  Do not retain comments that contradict the code or claim unverified behavior.
- Scope each guarantee to its enforcing boundary. Distinguish a validating
  factory from a public constructor, stale-result suppression from canceled
  side effects, and service hardening from per-worker resource isolation.
- Analyze the implementation before documenting it. Write comments for human
  maintainers in technical US English, using ASCII by default. Keep
  comment lines at or below 72 characters unless the source format or tool
  imposes a documented exception. Explain intent, contracts and non-obvious
  constraints rather than restating instructions. Use Doxygen for public C++
  interfaces, Javadoc for relevant Java interfaces, idiomatic Perl comments/
  POD and POSIX shell comments as appropriate; avoid trivial or generated
  boilerplate.
- Correct or remove stale, ambiguous, duplicated or misleading comments.
  Functional changes require review of nearby comments and public API docs;
  documentation-only passes must not change executable statements or
  configuration values.
- When reflowing C-style or Doxygen blocks, preserve one opening delimiter
  and the matching closing delimiter; continuation lines use `*`, not a new
  `/*` opener.
- Wrap comment prose at natural phrase boundaries and separate distinct
  ideas with blank comment lines. Count indentation and comment prefixes
  toward the 72-character limit; avoid isolated final words. Preserve
  Doxygen tags, Javadoc inline markup and literal examples when reflowing.
- Documentation generation and validation run only in manual CI. Document
  source-level findings and retain pending CI states until that revision passes.
  The language-specific checklist and the current `source_docs` lane live in
  `docs/source-documentation.md`; a malformed Doxygen block, a `@param` that
  does not match the declaration or a generated-doc warning is a source defect,
  not a cosmetic issue.
- A documentation-only pass verifies that every added/removed code line is a
  comment or POD/prose, prepares the owning compile-free checkers for manual
  CI and records any code/comment mismatch as a `.agents/tracking/TODO.md` finding. Fix code
  only for a clear, bounded defect; do not smuggle functional changes into a
  comment pass.

The review and a meaningful instruction/skill update are mandatory. Do not
generate cosmetic changes when the existing knowledge is still correct: add
new reusable knowledge, correct a stale assumption, or document a changed
procedure instead. If a new reusable procedure has
no equivalent skill, propose a new skill with valid Agent Skills metadata and
update the README inventory and `tests/check-agent-skills.cmake` together.
Never introduce an automatic mechanism that rewrites agent instructions
without an agent's explicit review. Subagents report proposed AGENTS/skill and
tracking changes to the coordinator; the coordinator owns those shared edits.

`tests/check-agent-skills.cmake` and
`tests/check-language-modernization.cmake` pin required sections and exact
policy/seam phrases. A documentation edit must update the owning checker in
the same change when it intentionally changes a pinned contract.


## Diagnostic review

For CI triage, distinguish source extraction, adapter linkage and runtime
coverage. Inspect successful jobs for missing headers and compare the
actual installed archive and CPU model before closing a platform issue.

- Treat every compile or link error, warning (including warnings in
  successful jobs), crash, test failure or sanitizer/fuzzer diagnostic as a
  root-cause investigation trigger, not only a file-local symptom. Analyze
  historical CI evidence and search the repository for semantically
  equivalent patterns across consumers, overloads, templates, macros,
  scripts, configurations, platform branches and similarly designed
  components, and correct all justified instances before declaring the
  change complete. Never consider a correction finished merely because the
  original diagnostic disappeared. Prepare focused regressions, update the
  CI and problem inventories, and keep static implementation distinct from
  manual CI validation.
- Reserve all of the following for manual CI.
  Project scripts, source validators, generators and compile-free checkers;
  prepare them for manual-only GitHub Actions CI instead of executing them
  locally under the static-only local policy.
