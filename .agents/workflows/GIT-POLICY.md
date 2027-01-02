<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Git operations

Read status, branch, remote, history and both diffs. Inventory untracked
files and unrelated hunks. Preserve existing work and file modes. Only
the coordinator can make explicitly authorized commits, worktrees,
pushes, tags or releases for the active task. Never change identity or
signing settings. Use short thematic US English subjects and no agent
attribution.

Before a permitted commit, review the complete staged diff independently
of the worktree and inspect hooks. Before push, confirm the owner's
origin and main, a fast-forward, manual workflow triggers, and read
`gh api repos/<owner>/<repo>/code-scanning/default-setup`. GitHub-managed
CodeQL default setup is enabled (restored 2027-01-02 with explicit user
authorization for repository security scanning); automatic push/schedule
CodeQL analysis is expected and must be recorded and reviewed, while
repository-owned workflows remain manual-only. Record the CodeQL run and
alerts rather than disabling remote security scanning to unblock a push.
Never alter remote protections, bypass hooks, force-push, move a published
tag or create release branches.
