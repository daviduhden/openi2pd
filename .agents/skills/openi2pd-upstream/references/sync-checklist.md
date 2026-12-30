<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd upstream synchronization checklist.
-->
# Upstream synchronization checklist

Use with `SKILL.md`. This is a review template, not an import script.

## Commit window

1. Read the recorded endpoint and resolve the current branch once with
   `gh api repos/PurpleI2P/i2pd/branches/openssl`. Pin its full SHA and UTC
   time. Use the reviewed parent as the exclusive base for a new window.
2. Read the GitHub comparison for the two full SHAs. Inspect ancestry,
   merge base, total commits and all pages. Split long histories at verified
   ancestor commits so every interval excludes its base and includes its
   tip. Reconcile all SHAs and counts against the outer comparison.
3. Use a first-parent view only to trace integration order. Inspect side
   commits and each merge against both parents, including conflict resolution.
   A shallow checkout can omit the common ancestor. Use the pinned GitHub
   comparison to resolve discrepancies before assigning dispositions.
4. Record author and committer timestamps in UTC. A local calendar date,
   a date filter or a merge date alone can hide a side commit or shift
   an entry by a day. Retain the SHA even if its author date falls outside
   the review window. Record a day without changes when explicitly requested.
5. Recheck the branch before reporting the boundary. Keep later arrivals
   separate until their code and consumers have been reviewed.

## Review record

For each upstream revision:

```text
Upstream repo/branch:
Commit / author UTC / committer UTC:
Parent SHAs / independent merge behavior:
Upstream files or behavior:
Local owner / files / current consumers:
Disposition: applied | already present | adapted | omitted | deferred
Reason:
Wire/persisted-format impact:
License/provenance:
Tests prepared:
CI lane:
Evidence SHA / outstanding manual validation:
```

## Conflict screen

Reject or adapt when upstream:

- requires a C++ standard below the project floor or a compiler fallback;
- reintroduces GNU make, an HTTP/web console, browser assets or a submodule;
- adds a configure-time/runtime download or hidden checkout;
- assumes monolithic process/network/storage authority;
- changes release identity, version metadata or binary/data paths;
- copies code with incompatible licensing or missing provenance;
- weakens input bounds, signature/AEAD checks, `pledge`/`unveil`, sandboxing
  or credential checks;
- changes a wire/persisted format without a specification and migration.

## Local adaptation

1. Read the upstream behavior, not just the diff.
2. Find any existing local implementation and its tests.
3. Implement the smallest behavior change that fits the local architecture.
4. Preserve I2P compatibility and fork-specific interfaces.
5. Add a focused regression and update the disposition table.
6. Update provenance/manifests only when the imported file set changed.

## Manifests

`contrib/upstream/sync.sh` and the `.txt` manifests are comparison aids. A
review may use a coordinator-provided read-only checkout, but no agent may run
the script, clone into the repository or leave generated imports unrecorded.

## Verification

Static review of the disposition, docs links, source bounds and tests. Dynamic
validation remains the owning subsystem's manual CI lane. Do not describe an
upstream revision as applied-and-validated when only the source comparison is
complete.
