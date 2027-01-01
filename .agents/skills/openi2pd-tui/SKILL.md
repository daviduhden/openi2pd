---
name: openi2pd-tui
description: Use when changing the openi2pd native ncursesw or Win32 TUI, terminal abstraction, TUI IPC protocol, daemon-owned administration queue or console presentation and accessibility.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd TUI and local administration

Use `ConsoleConfig.h` for the bounded client view of the shared file.
Trace configured `tui.socket` relative to the data directory separately
from an explicit `--socket`. Unix clients must authenticate the server
before sending a request. Keep `APP-ROUTE` read-only. Compare both
listener observations around connect and never reuse an admin ticket
as evidence that a specific destination is active.

An acknowledged immediate stop starts host teardown. Verify the
separate final service status before inferring persistence. On Windows,
trace both `Win32App.cpp` and `Win32Service.cpp`. In IRC, a queued
command cannot authorize a reply that began before its last byte was
written. Keep local commands, chat messages and provider traffic distinct.

## Activate when

Use this skill for the interactive router console, terminal backends, typed TUI
protocol, status/detail views and daemon-owned administrative commands. Use
`openi2pd-torrent` for the torrent engine/control facade and
`openi2pd-linux-windows` for Win32 pipe mechanics.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. The console is native
ncursesw/Win32 and local IPC only; there is no HTTP admin console or browser
bridge.

## Inspect first

- `tui/main.cpp`, `TuiClient.*`, `Terminal.*`, `TerminalUnix.cpp`,
  `TerminalWin32.cpp`, `TuiWin32Ipc.*`, `Theme.h`.
- `libi2pd/TuiProtocol.h`, `daemon/TuiServer.*` (including `TuiServer.h`),
  `TuiServerCommon.*`, `TuiServerWin32.cpp`, `tui/TuiClientWin32.cpp`,
  `daemon/Daemon.*`.
- Torrent control types in `libi2pd_client/TorrentsControl.h` and the tunnel
  facade, but do not read engine internals from the IPC thread.
- [`../../../docs/tui-ipc.md`](../../../docs/tui-ipc.md),
  [`../../../docs/TUI-WINDOWS.md`](../../../docs/TUI-WINDOWS.md) and
  [`../../../docs/torrent/tui.md`](../../../docs/torrent/tui.md).

## Reference sources

- [`../../../docs/tui-ipc.md`](../../../docs/tui-ipc.md) — wire protocol,
  limits, data exposure, security and validation checklist.
- [`../../../docs/TUI-WINDOWS.md`](../../../docs/TUI-WINDOWS.md) — Win32
  console, named pipe, authorization and service/interactive split.
- [`../../../docs/torrent/tui.md`](../../../docs/torrent/tui.md) and
  [`../../../docs/torrent/console-matrix.md`](../../../docs/torrent/console-matrix.md)
  — torrent console behavior and parity.
- [`../../../docs/security/ipc-protocol.md`](../../../docs/security/ipc-protocol.md)
  — shared internal framing/failure rules.
- [`references/tui-checklist.md`](references/tui-checklist.md) — protocol,
  terminal and test map.
- [`../../../docs/design/BRAND-GUIDELINES.md#terminal-and-tui-rules`](../../../docs/design/BRAND-GUIDELINES.md#terminal-and-tui-rules),
  [`DESIGN-SYSTEM.md#tui-themes-and-terminal-capabilities`](../../../docs/design/DESIGN-SYSTEM.md#tui-themes-and-terminal-capabilities)
  and [`openi2pd-terminal-design`](../openi2pd-terminal-design/SKILL.md) —
  terminal identity, theme fallback and optional text-mark rules.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. the presentation model and terminal/backend split;
2. every TUI request/response type, bound and authorization rule;
3. daemon-side handlers and the typed admin queue;
4. torrent/network/netDb data exposure and redaction;
5. tests, fuzzers and manual UI checks.

Ask for exact protocol versions and paths. Do not let them edit, build or run
the console.

## Parallel implementation

- Split presentation, protocol and daemon handlers by file; do not edit
  `TuiProtocol.h` or `TuiServerCommon.*` concurrently without coordinator
  review.
- Torrent owner defines engine commands/snapshots; TUI owner defines display
  and input semantics.
- Win32 terminal/pipe changes belong with `openi2pd-linux-windows`; keep the
  shared abstraction stable.
- Do not add a second transport or a generic config-writer fallback.

## Conventions

- Apply the [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  to terminal ownership, local IPC deadlines and snapshot presentation.

- All administrative operations are typed, allowlisted and daemon-owned. Do
  not expose a raw engine pointer, generic `write_file`, arbitrary path or
  shell command.
- Bound every line/frame, list, field, queue and wait. Enforce one request
  lifecycle and reject malformed/unknown messages without crashing the daemon.
- Unix sockets are local and mode-protected; Windows uses a local named pipe
  with peer token checks. Do not bind a network address.
- Keep the TUI a read-only consumer of immutable snapshots except for explicit
  admin commands; commands complete through the next snapshot/result.
- Torrent control must not access engine internals, peer sockets, download
  files or JSON-RPC directly. Use the bounded local IPC control facade.
- Use semantic color tokens from `assets/branding/colors.md`; no arbitrary
  brand hex in terminal code. `ThemeRole::Focus` and `Selection` are distinct
  first-class roles: `Focus` uses `focus`/`on-secondary`, while `Selection`
  shares the selected row. Keep status aliases (`Verified`, `Encrypted`,
  `Unverified`) mapped to their base palette entries. `Theme.h` resolves roles
  through wrappers; only `TerminalUnix.cpp` calls ncursesw colour functions.
- Preserve keyboard/mouse accessibility, resize behavior and clean terminal
  restoration on quit/error. Measure and truncate by grapheme cluster:
  combining marks, emoji modifiers and regional-indicator flag pairs must
  not split in `TerminalText.h` or either backend; format controls such
  as U+200D stay sanitized as visible replacements and must not join
  arbitrary text. `COLORTERM=truecolor`/`24bit` or Windows Terminal `WT_SESSION` may
  enable 24-bit SGR; otherwise keep 256 colours. Bracketed paste requests
  follow terminfo families plus explicit environment hints while basic
  non-VT terminals stay excluded.
- The privacy screen clears cached router and view snapshots, detaches any
  in-flight snapshot consumer and forces fresh refresh before reveal; do not
  restore stale rows or prompts. `:messages` still retains only closed,
  source-owned status labels, never composed live-data strings. Persist the
  first-run Welcome marker as `welcome-seen`; keep missing-key defaults
  backward compatible. Register raw-key operations as bounded commands with
  scopes and shortcuts so Help, palette and custom bindings reach the same
  typed handler.

## Shared application terminal boundary

`i2pd-mail` and `i2pd-irc` reuse `tui/Terminal.h`, `TerminalWin32.cpp`,
`LineEditor.h`, `TerminalText.h` and the Default/Vi/Emacs profiles on
Windows. The Windows TUI named-pipe listener serves a bounded pool of eight
local clients so `RouteGuard` checks can coexist with an interactive TUI.
Do not add a second terminal backend, PDCurses fallback or network transport.
Keep `LineEditor` private-field history isolated: Reset/destruction wipe the
full text capacity, undo/redo stacks and kill ring, bounded eviction wipes
removed snapshots/ring entries, secret fields never save undo or copy/yank
into shared history, and a new public field starts without prior history.
Exercise `test-tui-line-editor`; secret prompts in mail/IRC rely on it.
See `openi2pd-portability` for client/provider boundaries.

## Known issues and decisions

- Terminal design (2027-01-01, static): keep the `OpenI2Pd` live-text
  identity (no bitmap logo or external font); optional plain-text marks are
  `assets/branding/terminal/{ascii-logo,unicode-logo,compact-ascii,compact-unicode}.txt`
  with mandatory ASCII fallback. Current visible TUI/About/help/accessibility
  text and documentation prose use exact `OpenI2Pd`; executable names
  (`i2pd-tui`, `i2pd-mail`, `i2pd-irc`), commands, protocol/IPC tokens and
  existing technical identifiers stay unchanged; never global-replace
  lowercase `openi2pd`; historical records retain original spelling; keep the
  supplied vector wordmark/logo artwork and `logo-original.png` unchanged
  (terminal live-text marks and SVG accessible titles use `OpenI2Pd`).
  Preserve `NO_COLOR`, monochrome/contrast text cues, `COLORFGBG` heuristic
  with explicit bar/selection pairs and the truecolor/256/16/8/mono fallback
  order. `i2pd-irc` uses `Theme`/`NO_COLOR` while `i2pd-mail` uses direct
  monochrome-safe markers without the full `Theme`/contrast fallback; FreeDOS
  is ASCII-only with no validated visual adaptation. Use
  `openi2pd-terminal-design` for presentation rules and keep docs/screenshot
  hygiene (no private data or legacy purple web-console imagery).

- Check `ParseCommandDisposition` against the exact `runAdmin` action,
  including legacy aliases, and exercise a real dispatch fixture. Keep
  the original request available through the synchronous reply. An
  accepted queue entry has no completed outcome yet. On an uncertain
  receipt, keep the target and require a refresh before retrying.
  Bind a torrent receipt to its tunnel. Check single-field service
  protocols independently. Keep `AdminReply` and JNI in sync.

- Start with `TerminalInput.h` and the platform adapter. Trace the same
  event through `Keymap::Feed`, the action registry, `App::Perform` and the
  existing typed review. Confirm Default, Vi and Emacs reach every operation.
  Text fields, command entry, navigation and confirmations have distinct
  owners. Regenerate help in memory from the actual bindings. Keep the
  protected recovery keys, prefix timeout and explicit selection rule.
- Registry commands need unique long names/aliases, bounded `Argument`
  grammars and explicit `Scope`/`CanUse` gating; raw-key operations must be
  registered with shortcuts so Help, palette and custom bindings hit the same
  typed handler. Keep Status/peer-view combinations (`RouterOrDirectory`,
  `RouterOrServices`, `RouterOrConnections`) aligned with `CanUse`. NetDb trust
  and lease-access panels own their keys through `AllowedInNetDbPanel`: no
  directory fallthrough while a panel is open, panel-only actions unavailable
  in the directory, and the shared reseed shortcut remains reachable where
  allowed. Torrent detail actions (`Priority`/`Rate`, tracker/comments/web
  seeds, `CloseTransferDetails`) stay gated by loaded detail/tab/privacy, and
  `ClearProjection` clears local search/filter/marks before session-wide
  actions while marking a changed selected identity as lost. Show registry
  shortcuts in palette/help and exercise `test-tui-workspace` registered
  operations plus `test-tui-navigation` projection clearing.
- `Preferences::Load` parses a candidate before replacing the active map.
  Keep the private preferences and non-replacing export independent of
  the router configuration. Compare both platform adapters and AppArmor
  when changing file names, masks, replace policy or parent access.
- Refresh through `SnapshotSchedule` and the single outstanding
  `SnapshotChannel`. Collect the outstanding result before lending the
  transport to a write. Drop callbacks when the view changes. Never
  reapply a command after disconnection. An unavailable or stale owner
  requires reselection, including after a filter or a directory change.
- `ui::Table` stores per-view positions and stable IDs. Include visible
  labels and expanded details in literal searches. Selection is ephemeral
  and never supplies a revision to the daemon by itself. A torrent removal
  must carry the list revision captured before the confirmation.
- Trace a single request through `ConsoleOptions.h`, `ConsoleRequest.h`,
  `TuiProtocol.h`, the daemon, `TuiClient.h` and `ConsoleReport.h`.
  Keep `--query` and `--apply` closed to raw frame text, private
  arguments and arbitrary paths. In `SERVICES` count every repeated
  `service` record. For `SERVICE-SET` compare its unique ID with the
  requested target. Preserve pending, rejected and unknown results on
  both platforms. Keep `test-tui-console`, `man/i2pd-tui.1` and
  `docs/user-guide/command-line.md` synchronized.
- Review the active profile in a narrow and a wide frame, after a whole
  command prefix, after resize in a prompt and on rejected input. Keep
  memory, POSIX PTY and Windows ConPTY evidence distinct. Never request
  an agent-run screenshot, emulator, build or validation.

- In `irc/main.cpp` keep draft ownership bound to the conversation
  serial. Do not display reserved input before command classification.
  Keep the route checks on shutdown. Require actual registration writes
  and complete CAP replies before enabling negotiated behavior. Check
  NAMES membership against the local nickname before publishing a roster.
  OTR actions must bind the current query and the reviewed fingerprint.
  OTR SMP uses a separate masked editor prompt sending one fixed `/otr smp `
  prefix and sharing one exact secret parser with `Session::Command`; never
  accept a literal shared secret through visible input, keep the editor/buffer
  secret cleansed and never persist or log it. Timeout and protocol errors
  emit a real `SMP_ABORT` TLV and release libotr SMP MPIs through
  `otrl_sm_state_free`. IRCv3
  `cap-notify`/`message-tags` negotiate through bounded CAP parsing and inert
  unknown tags. NickServ/ChanServ password and `PASS`/`AUTHENTICATE` commands
  remain blocked; do not add credential literal commands.
- Keep SMTP `AUTH LOGIN` preferred when advertised and use the two-step
  `AUTH PLAIN` exchange only when PLAIN is advertised; accept RCPT
  250/251/252 as positive acceptance and never treat an unknown reply as
  success. The adapter still has no TLS; keep that warning explicit.
  Accept empty/header-only messages, empty subject/body fields on wire and
  zero-byte POP3/IMAP selections without DELE or blind retry. Decode RFC 2231
  single/continued display labels with contiguous homogeneous parts; they stay
  display-label-only. HTML link targets are visible bracketed text only for
  safe `http(s)`/`mailto` schemes and are never opened. PGP/MIME security
  leaves validate structurally but never become exportable attachments.
  `Message` is move-only with full metadata/body/attachment/protected-wire
  `Wipe` on move/destruction; keep `PgpMime` and workspace submission
  ownership RAII.
- IRC `--alt-nick` is a one-shot registration fallback on nickname numeric
  errors; unknown `CASEMAPPING` is nonfatal; `CHANTYPES` accepts `+`/`!`;
  queued lines for a retired peer or self part/kick are canceled instead of
  killing the session. Negotiate `invite-notify`, `chghost`,
  `userhost-in-names` and `standard-replies` only after ACK; publish
  `Invite` events without retaining host metadata. OTR poll-generated frames
  follow the same bounded validation/fragmentation path and are drained by
  `Tick`; allow OTR after a confirmed nickname change and admit unsolicited
  bounded private queries. Keep mail confirmation prompts profile-aware,
  the OpenPGP key screen reachable, and IRC selection/page navigation
  visible; disabled optional features must report an explicit notice.
- Keep `--openpgp` optional in `mail/UiInput.h` and the help synopsis.
  Bind protection to each draft. Require complete fingerprint and Bcc
  review before opening SMTP, leave uncertain drafts locked and omit
  readable encrypted submissions from Sent. A verified inner message
  never authenticates the envelope. Keep replies and exports explicit.
- Keep Unix `--drafts` opt-in. The `b` action reviews a new file.
  Drafts `o` previews a bounded local copy, checks the account and
  installs the same locked candidate. No automatic unlock, submission,
  deletion or reuse of the credential prompt. Exercise these paths
  independently of `--attachments` and optional OpenPGP.
  The saved-draft picker uses the bounded private `List` snapshot;
  interrupted-draft recovery checks/removes only an owner-only, single-link
  0600 staging leaf on Unix and stays manual on Windows. Contacts stay in
  memory per account, validate display/routing operands, deduplicate without
  changing account case and insert once into To/Cc/Bcc. Multi-term inbox and
  draft filters operate only on in-memory headers/attachment names.
- For `mail/main.cpp`, keep `--imap` on a confirmed mail route from
  7661 to an explicit `.i2p` destination on port 143. Allow no external
  override or automatic POP3 fallback. Check `CAPABILITY` and `AUTH=PLAIN`
  before transmitting credentials. Reject `STARTTLS` and `LOGINDISABLED`
  on this adapter. Require read-only `EXAMINE`, exact UIDVALIDITY, UID,
  size and owner generation before returning the selected message.
  Keep the tests for split literals, malformed framing, renumbering and
  complete tagged responses in `test-mail-imap`.
  Keep the service in the password prompt. Check the same mailbox binding
  for a numbered selection as for Enter. A dual rev1/rev2 announcement
  still needs a rev1 response until rev2 is enabled. Reject malformed or
  multiline SMTP challenges before sending the corresponding credential.

- Compare the submission sequence after every administrative wait
  before consuming or discarding a slot. Keep POSIX display width
  and ncurses output aligned for controls, NUL and malformed bytes.

- Check printable ASCII and non-BMP scalars together in the terminal
  fixture. Keep the torrent query adapter inside NO_TORRENTS guards
  and reuse the common response payload limit.

For `HTTP-AGENT`, keep the review status `original` outside the three
editable profile IDs. Exercise each route independently through
`UserAgentPolicy`, the consumed listener ticket and the Android
`TUNNEL_ADMIN` filter. Check the accepted handler's policy snapshot
after a proxy edit. CONNECT always omits the outer User-Agent.
The runtime ticket is shared with HTTP compression reviews.

For a `TUNNEL-LIST` change, review both `ParseServices` and Android
`RuntimeAdminPolicy.inventory`. An HTTP server's ninth field carries
a saturating 429 count, even when zero. Preserve the eighth field
for signer warnings and accept legacy rows without a counter.
Count denials in the shared HTTP policy before releasing its lock.
Keep origin identities out of service rows.

- Review `mail/main.cpp` and `irc/main.cpp` separately from the service
  screens. Use `applications/RouteGuard` around each loopback connect
  and bind selections to the observed generation. Never switch to an
  external tunnel if the native check fails. Keep credentials out of daemon commands, argv,
  persistent account files and diagnostics. `Pop3Session`/`ListMailbox`
  are read-only (never send DELE, never blind-retry an uncertain exchange)
  and bound CAPA/STAT/LIST/UIDL and TOP->RETR fallback, dot unstuffing, a
  256 KiB message, 510-byte greeting and status lines before CRLF,
  2,048-byte multiline data, 1,024 messages and 70-byte canonical UIDLs.
  A zero-byte message is valid: zero size keeps its UIDL, selection and
  retrieval without DELE. Recheck all selected UIDLs and sizes before the
  first TOP or RETR on a 12-row `h` page; a message that grew/changed fails
  stale. `Headers::Parse` and `Message::Parse` bound header blocks/lines,
  sanitize controls, bidi and U+2065 to visible replacements, reject unsafe
  mailbox labels (controls, invalid UTF-8, bidi, U+2065 and leading
  zero-width units) and expose inert parts. Empty subject/body fields are
  valid on wire (`Subject:\r\n` and a
  guarded empty text part inside multipart); `Message` is move-only with
  `ClearContent` for content and full `Wipe` for all metadata/headers/reply
  labels on move/destruction. Never render HTML or fetch resources; HTML
  links stay inert visible text only for safe schemes. File I/O
  requires a separate private root, a local name and explicit approval.
  Never derive an output path from MIME metadata or overwrite a target.
  Build reply suggestions from complete root headers independently of
  display text. Require the current account in To or Cc before Reply all.
  Exercise CAPA rejection, missing UIDL in a positive list, invalid TOP,
  zero-byte selection/read and selection after a mailbox change as distinct
  cases. Keep blind recipients out of DATA. Preserve the unknown outcome after
  a lost acceptance response; never replay a send automatically or DELE
  blindly. Verify these limits, MIME wipe/display safety and SMTP completion
  in `test-mail`, `test-mail-imap`, `test-mail-pgp-mime` and workspace
  fixtures. Exercise the private attachment root in `test-mail-workspace`.
  Scripted failures cannot establish the identity of a local listener.

- Service review is local to the current view. Keep the 64-row selection
  separate from the 16-ticket request. Group UDP servers by public
  destination before choosing page breaks, then confirm each page once.
  Bind the full set of frozen labels to `ServiceBatchCommand`. Require
  `ReviewPages::Present` after rendering each page, start again after a
  resize and reject overlong reviews. Trace keyboard, palette and
  pasted input through `HandlePromptKey` before granting authority.
  Display both session and identity for destructive transfer prompts.
  A short, malformed or queued reply fences all remaining pages. Preserve
  prior outcomes and distinguish unknown, pending and unsent entries.
  Compare ServiceReview with RuntimeAdminPolicy.ServiceReview on Android.


Network rollback copies only the previous values. The expected
revision always comes from the current pending plan. Exercise
legacy records and stale previews after two consecutive saves.

When extending temporary log windows, compare the numeric component
range in the parser, daemon, logger, snapshot loop and Android
allowlist. Only operand-free events may bypass the global threshold.

Both SetStatus overloads require an explicit error flag. Check
positive results alongside rejection messages when adding new
translated statuses. The catalog scan alone cannot verify arity.

- Bare torrent hashes require the untrimmed ASCII grammar in
  IsBareInfoHash. Confirm the whole hash and discovery notice
  under the same tunnel and check the final terminal dimensions
  before emitting the canonical magnet request.

- Hosts transfers bind every chunk and the reviewed commit to one
  admitted connection. Mint the owner after peer authentication and
  never parse it from a TUI operand. Reconnect invalidates access
  even with the correct ticket. Upload 448-byte hex chunks, read
  4096-byte snapshot pages sequentially and route only the reviewed
  commit to the daemon queue. Test wrong owners and stale offsets.
- Address review includes the primary even without alternatives.
  Only alternatives authorize select/drop. Keep alias pagination
  anchored to the last displayed name and original book revision.
  Fetch private text only for the selected name and canonical hash.
  A note update echoes the detail revision and encodes empty text
  as `*`. Reject malformed and oversized operands before submission.

- File marks are absolute indices with one file-page revision.
  Clear them on revision change or reopening detail. Revalidate
  the page at confirmation. Keep folder selection distinct from
  marks and send only one absolute anchor for that operation.

- In tracker detail the slot is one-based and unrelated to the
  page row number. Store the prompt-time tracker revision and
  validate the slot against the current detail page. The blank
  URL operand preserves the existing private path and query.

- In the torrent General tab, checkDone/checkTotal measures a
  local disk pass. Show invalid hashes separately from errors and
  an interrupted pass separately from a completed one. The list
  percentage remains selected payload completion.
For interval dashboards keep milliseconds separate from bytes per second.
Use the selected producer period, keep a dash for missing observations
and preserve zero as a valid sample. The Android carrier accepts legacy
three-series pages or six series with complete delay columns.


Inspect listener, accepted and connecting descriptors independently.
A poll-ready listener still requires checked nonblocking setup. Refuse
a failed close-on-exec operation before handing a descriptor to a
handler. Verify peer credential size before accepting the UID.

Review the input byte cap independently of UTF-8 validity and rendering
width. `terminal::text::PromptBuffer` rejects oversized prefilled values,
discards an overflowing paste and keeps the prompt modal. Backspace and
subsequent bytes cannot revive a prefix or produce a confirmation. Delete
resets the field. Enter must reject overflow before dispatch, including
for commands that accept an empty operand. Extend `TestPromptLimit` for
both ASCII and split multibyte input.

- Keep netDb filter tokens in `DirectoryFilters`. Exercise the parser,
  daemon predicate and keyboard cycle together. Both directory views
  consume one header row before data. Reserve it when clamping scroll
  or the last record on each page is unreachable.

Send a torrent filter only on the initial ordered list request over
local IPC. Preserve server order and verify the cursor independently of
the structural revision. Stale cursors return no rows. Restart from zero
without falling back to unfiltered data. Correlate the full sorted ID set
and list revision before dropping successful marks. Exercise malformed,
duplicate and incomplete reports and prevent session-wide operations
while marks or a filter remain.

Keep the `Dashboard.h` ID table aligned with Status rendering and the
editor legend. Check both `TuiClient` parsers, `test-tui-terminal`, a narrow
window and the transition from graph to scrolled text. Alert rendering
must not depend on the selected groups or a router-side preference.

Pass severity explicitly on all SetStatus paths, including informational
messages. PutLine consumes translated views synchronously and never
retains a borrowed catalog reference.

Bind address review to an immutable preview for the lifetime of the
prompt. Recheck terminal capacity before consuming an approval. A
truncated status bar cannot serve as the confirmation preview.

Unformatted translations return string views. Accept the view for the
synchronous prompt call and copy it before the UI event loop resumes.
Keep literal lookup separate to avoid translating rendered user data.

Address review actions require the exact unexpired change ID. For
selection, carry the displayed primary and alternative hashes together.
Never authorize an action by a mutable list position.

- Status J and Android consume OperationalMetrics. Keep queue order
  and bit positions synchronized. Missing rows mean unavailable.
  Stalled requires both age and lack of progress while nonempty.

Bind transfer confirmations to the selected hash and the detail policy
revision. Keep that revision independent of file and list pagination and
display pending or failed settings writes alongside the applied values.

- Status G cycles complete native windows independently of the
  terminal polling history. Keep a missing sample distinct from zero
  and draw the selected chart before the scrollable status fields.

- The read-only `STATE` projection exposes `security.platform`
  (runtime-detected ReactOS on Windows, plus FreeDOS on DJGPP),
  `security.isolation` (`partial`/`monolithic`), worker-role markers
  (confirmed log sink delivery/acknowledged slot, configured/delegated
  other roles; network UDP/TCP markers report configured delegation even
  while unbound, while `OperationalMetrics` keeps its 0/1/2 bound detail;
  reseed uses installed verifier state) and legacy core
  network/persistent-write bits. Translate all Status labels and role names
  through the catalogs. Render them on Status and allow the CLI `isolation`
  projection to parse them when present; never describe them as runtime
  validation, sandbox-install proof or worker liveness, or hide legacy core
  authority. Keep `daemon/TuiServerCommon.cpp`, `tui/ConsoleReport.h`,
  `tui/main.cpp`, the four native catalogs and
  `tests/check-control-security.cmake` aligned.

- In `TORRENT-PAGE`, the row key is local to the reply. Display the
  absolute `.index` and pin the file revision when opening the prompt.
  A sorted position or a revision from a later poll cannot authorize
  an edit. Reset cursors at tunnel and detail transitions.

- Both desktop and JNI service rows use `ServiceField`. Clip the
  borrowed view before constructing a string. GCC 15 LTO reported
  overflow for the former resize-and-move path. Inspect 256-byte
  boundaries with multi-byte UTF-8 and row delimiters together.

- Torrent **L** acts on the session even with no selected torrent.
  Bind index and tunnel name when the prompt opens, recheck both on
  submission and validate all three operands through `ParseRequest`.
  An absent slot cap means the daemon lacks the limits snapshot.

- In torrent details, `detail.swarmSeed` reports full verification.
  Keep the percentage under selection progress. An old daemon or
  list-only row lacks the field and must render an unknown value.
  Decode optional boolean fields with `ParseBooleanField`.

- ResolveSocket returns the configured language in its result; select that
  language rather than the earlier options copy. Early help uses explicit
  or environment language. Change only LC_CTYPE during terminal setup so
  the registry's numeric locale remains pinned.
- Rendering is presentation-only. Translate trusted labels before composing
  rows, and map known states/errors through closed vocabularies. Leave user
  names, paths, comments and unknown daemon bodies untouched.
- Shared FitLength and both terminal backends retain zero-width marks after
  a base that exactly fits the column budget. Zero budget emits nothing.
  Prompt moves and deletion preserve supported combining sequences and
  flag pairs. Reject isolated leading marks, control bytes and invalid
  prefills before IPC. Retain tests for CJK, Cyrillic, Spanish, emoji and
  combining marks. Do not claim full Unicode grapheme segmentation.

- `test-tui-protocol` flushes constant phase names to stderr before each
  group and a completion marker before returning from `main`. For native
  heap exceptions without assertion output, compare these markers with
  CTest's exact-run log to distinguish pre-main, active-phase and teardown
  failures. Markers do not identify the corrupting write; retain the need
  for sanitizer or the manual Windows PageHeap/CDB evidence. Never emit
  parser inputs, user values or credential-bearing operands as markers.
- `Put(text, limit)` is a terminal-column budget, not a byte count. The
  frame and both backends use `TerminalText.h::DisplayUnit` for scalar
  sanitization and measurement. The decoder consumes one malformed byte
  at a time. Display uses a question mark for invalid input. Keep one
  width table for Windows and the locale-free memory sink.
- `StopAdminCommandQueue()` releases a waiting `SubmitAdminCommand` with
  `Unavailable`; a still-queued command is dropped and never reported as
  accepted. Local `Server::Start`/`Stop` are single-owner and restartable, and
  a worker-creation failure must not escape into the daemon start.
- A squatted derived pipe name retries with 250 ms→5 s backoff and logs one
  warning per distinct failure; do not log once per second forever.
- First-instance Win32 pipe regressions leave capacity for two instances,
  require the documented `ERROR_ACCESS_DENIED` for a repeated
  `FILE_FLAG_FIRST_PIPE_INSTANCE`, then create an ordinary second instance
  as the capacity/permission control. Capture `GetLastError` immediately and
  print the numeric result before asserting; a one-instance quota can
  otherwise confound the namespace-guard check. The API contract is in
  [Microsoft CreateNamedPipe](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createnamedpipea).
  A bare `0xc0000374` from another test is unresolved heap corruption,
  not evidence of this pipe-assertion cause; retain the exact artifact and
  request PageHeap/minidump evidence independently.

- `TuiServer` owns a `std::jthread` and stop token. `Stop()` = `request_stop()`
  + `join()`, then close the listener and unlink only after device/inode
  verification. Client close must not unwind into the thread.
- All client waits are bounded; `stop_requested()` must be checked in `Run`,
  `HandleClient` and `SendAll`. The Windows TUI uses a separate thread/stop
  event and is not a process boundary.
- The TUI is a local administrative client, not the router. Torrent control
  uses bounded IPC and must not read engine internals or download files.
- UI text is selected through `openi2pd-i18n`; `terminal::Put` takes a column
  budget, tab layout uses `DisplayWidth`, and translated/wide text must not be
  advanced or truncated by byte length.
- POSIX startup tests an actual UTF-8 scalar with `HasUtf8Locale`. Retry
  `LC_CTYPE` with `C.UTF-8` and `en_US.UTF-8` before using `wcwidth`. Undefine
  both `KEY_F` and `KEY_F1..KEY_F12` before returning native key codes; curses
  implementations differ on which names are macros.
- Old IPC and terminal test outcomes apply only to their source revisions.
  Keep PTY input, restoration and genuine interactive use separate.
- Win32 console callbacks must retain their ABI parameter types. If an event
  argument is intentionally irrelevant to the shared stop behavior, omit its
  parameter name rather than suppressing `-Wunused-parameter`.

- New read verbs `ADDRESSBOOK-SUBSCRIPTIONS [limit]` and `BLOCKLIST [limit]`
  plus typed writes `ADMIN ADDRESS-SUB-ADD/REMOVE` and `ADMIN NETDB-BAN/UNBAN`.
  Destinations uses `s`/`x`, NetDb uses `b`/`u`. The admin queue stays
  fixed-size and allocation-free; the only URL accepted is a validated
  `http(s)` subscription source. Runtime bans never rewrite the blocklist file
  and are cleared on restart.
- The Android JNI bridge deliberately rejects generic `ADMIN` verbs; the new
  operations need a typed JNI method before they appear in the app. Do not
  widen the `torrentCommand`/admin allowlist instead.

- Administrative writes remain a closed typed set. `ADMIN TUNNEL-START`/
  `TUNNEL-STOP <name>` answer `started|stopped|already-running|already-stopped|
  unknown` plus `running=0|1`; `ADMIN RESEED` is non-blocking and returns
  `started|already-running|disabled`, with phase/last error in `netdb.reseed.*`;
  `ADMIN ADDRESS-ADD` never re-points a name (`exists`) and
  `ADMIN ADDRESS-REPLACE` is explicit. `SERVICES` carries
  `tunnel.service=name|kind|running|localEndpoint|destination` plus the
  protocol-server rows. Never add a generic config writer, an arbitrary
  path/URL argument or a web console.
- `CONFIG` is still a read-only allowlisted snapshot, but every
  `config.option.N` now includes a compiled `action` field (`live` or
  `restart-required`) from `ConfigOptionDescriptor`. Live edits use
  `CONFIG-PREVIEW <key> <value>` followed by `ADMIN CONFIG-APPLY <ticket>`:
  preview validates the typed grammar/bounds (key <=64 bytes, value <=512,
  no whitespace/controls), compares against the effective runtime value and
  returns `config.preview.{schema,key,current,proposed,action,changed,restart,
  notice}`; only valid live values get a random 32-hex one-time ticket with
  30 s TTL and at most 32 slots. Apply consumes the ticket once and requires
  matching admin-queue generation (start/stop bumps it), live revision
  (successful apply bumps it), live option, normalized proposal and unchanged
  observed runtime value; unknown/replayed/expired/stale/refused tickets
  return a typed error without invoking an executor. A live no-op returns
  `outcome=noop` without calling a handler. Apply delegates only to existing
  typed live handlers (`bandwidth` -> Bandwidth, `share` -> Share,
  `notransit` -> Transit, `loglevel` -> LogLevel); it never writes a file or
  mutates the process option map. Preview never writes anything. Restart-only
  options report `restart-required` without a ticket, and the TUI refuses
  editing them. Keep the daemon-side ticket table, `test-tui-live-config`,
  `test-tui-protocol` and `tests/check-control-security.cmake` aligned. New
  TUI live-config display strings that are not yet in the four catalogs remain
  an `I18N-004` item.
- New TUI strings are added in English through `tr()` and must also be added to
  the es/ru/zh-Hans catalogs; English fallback is a tracked gap, not a
  translation (`I18N-004`).

- Torrent page `Ctrl-X` / `Ctrl-D` are confirmed session-wide removals
  (`TORRENT-REMOVE-ALL`, the latter with `files`); they are bound to the tunnel
  index and re-check the session before sending. Keep the typed verb closed and
  do not add a generic removal path.

- Torrent Comments uses `[`/`]` to page retained records (16 per page), shows
  aged timestamps, a persistence-error line and owner/rating previews for
  hidden entries, and requires `[y/N]` confirmation before hide/unhide. Strip
  bidi controls U+202A..U+202E and U+2066..U+2069 before rendering peer labels
  or text. Trusted comment labels use `tr()` with es/ru/zh-Hans entries;
  retain peer operands as data and review placeholder types across catalogs.

- Status has more fields than a 24-line terminal: Up/Down/PgUp/PgDn scroll the
  fixed rows, Home/End jump to the first/last field, and the bandwidth history
  stays on the first page. `q` in a torrent detail returns to the table; only
  table-mode `q` (or `Q`) exits the TUI. A disconnected client keeps the last
  snapshots but every panel marks them `[stale]`.
- Destinations rotates one address-book auxiliary request per 6 s instead of
  issuing four blocking requests per tick. All IPC requests remain synchronous
  with bounded deadlines; do not claim a non-blocking loop.
- All untrusted text goes through `SanitizeText`, which replaces invalid
  UTF-8/C1/C0/DEL and strips bidi controls U+202A..U+202E/U+2066..U+2069.
  Locale initialization must provide a multibyte LC_CTYPE before ncursesw.
- Status admin keys include `o` for transport online/offline (confirmed) and
  Logs `O` for daemon log reopen; both use the closed typed admin queue.
- Windows installs a console control handler (Ctrl-C/Break/close/logoff/
  shutdown) that only publishes the stop flag so the normal shutdown restores
  the alternate screen. `VK_CANCEL` maps to the Ctrl-C path.

- TUI text is translated at the rendering boundary: `PutLine` only matches an
  exact full line, while `SetStatus`/`BeginPrompt` translate their input.
  Measure with `DisplayWidth` and wrap/fit in columns, never bytes. Protocol
  tokens (torrent status, peer flags, log levels, IPC verbs) stay English;
  `TorrentStatusText` maps them for display only.
- Confirmation prompts advertise `[s/N]`/`[д/Н]`; the parser accepts
  `y/yes/s/sí/д/да`. A new prompt must update both the catalog and
  `IsAffirmative`.


- `i2p::i18n::tr` with one argument returns `std::string_view`, and C++23 has
  no `std::string + std::string_view` operator. Materialise the translation
  with `std::string (i2p::i18n::tr (...))` before concatenating it. The
  `i18n-static` check rejects the unwrapped form in `tui/main.cpp`; keep both
  the code and that guard.

- Public TUI/IPC declarations receive Doxygen contracts (ownership, thread
  affinity, bounded deadlines); rendering helpers explain column/UTF-8 and
  localization invariants rather than restating code. See
  [`docs/source-documentation.md`](../../../docs/source-documentation.md).


- `TUI-014` now has a strict `ParseColorFgbgBackground` for complete
  `fg;bg[:fg;bg...]` values. Malformed fields and indices above 255 do not
  make the terminal background known or enable default colours; tests cover
  valid sequences, malformed delimiters and overflow. POSIX `Put` must also
  replace an embedded NUL visibly: ncurses `addnstr` stops at NUL despite
  its explicit byte count, so copying the input byte silently drops following
  text. `ReadLine(limit)` reads one byte at a time, accepts LF after exactly
  `limit` bytes, and rejects the next non-LF byte without consuming the
  payload. Preserve that framing rule in both POSIX and Win32 readers. The
  regressions cover a valid 128-byte header, a 129-byte header and payload
  alignment; all TUI-014 source changes still require manual CI.


- Protocol comments must escape placeholder tags (`&lt;COMMAND&gt;`) because
  Doxygen runs with warnings-as-errors. Prefer entities over raw angle
  brackets in `TuiProtocol.h` and the terminal headers.

- POSIX local-socket connect retry policy lives in
  `tui/PosixConnectRetry.h` and takes clock/connect/sleep callables. Test the
  deadline and errno branches with deterministic inputs; `listen()` backlog
  is advisory and must not be used to force a portable queue-full condition.
  Keep a real successful connect/request/reconnect path beside the policy
  regression (`TF-059`).

- `TuiProtocol.h` parser branches run inside one large function; MSVC
  C4456 is fatal under `/WX`, so inner locals such as comment
  separators and comment IDs need distinct names from outer `separator`
  and `id`. Keep `Put` as the terminal-control backstop even when layout
  helpers operate on already-sanitized text.

- Runtime administration now includes the closed
  `ADMIN SERVICE-SET <sam|bob|i2cp|i2pcontrol> ON|OFF` verb and additive
  `runtime.service=<id>|<running>|<configured>` rows in the full SERVICES
  response (never the auxiliary tunnel inventory). Runtime state is
  ephemeral until restart; it never writes configuration. The TUI Services
  tab toggles one service with `k` (`sam|bob|i2cp|i2pcontrol ON|OFF`);
  stop/start is idempotent and `ClientContext` retains bounded retired
  generations because some readers still use raw getters.
- The NetDb overview reads `SYBIL 200`, renders the bounded summary and
  sanitized plain reasons, and offers `y` (configured mode) / `Y` (ALL)
  confirmation for `ADMIN SYBIL-RUN [ALL]`. `SYBIL` rows are
  `hash|points|reason...`; reasons contain no HTML, and no config file or
  operator blocklist is changed by the admin run. Keep the fixed bounded
  provider callbacks (`SetSybilProviders`) thread-safe and unregister them
  before stopping the service.
- Destinations `c` loads `ADDRESS-CONFLICTS 200`, validates the nonzero
  revision/count/truncated/5-field rows and shows sanitized source host
  labels only. `a`/`k` open confirmed `ADMIN ADDRESS-CONFLICT-ADOPT`/
  `KEEP` actions bound to the captured revision, safe name and canonical
  52-char offered label; stale results reload, and tab change/cancel
  clears captured state. Never accept a full destination or URL operand.
- `IDENTITY-ART router` and `IDENTITY-ART service <ticket>` are read-only
  daemon requests; services are addressed only by the live 32-char
  lowercase-hex opaque ticket from the tunnel inventory (never arbitrary
  base32/base64/destination/key text). The daemon renders
  `RenderRandomArt(hash, "SHA", 256, false, {})` and returns strictly
  validated `art.subject`, canonical `art.identity`, `art.count=11` and
  `art.line.0..10` (each 19 printable ASCII columns, <=8 KiB, no
  ANSI/control/HTML/SVG). Status `i` shows router art; Services `p` shows
  the selected public server's full b32.i2p address plus art in a modal
  closed by Esc/q/Q. Art lines are never wrapped/split (2-column prefix,
  21 columns minimum; narrow/short terminals show a localized fallback),
  resizing preserves loaded art, and the trust note must state visual aid
  only, not identity proof, with the full identity visible. TUI never
  draws Identicon approximations or executes SVG/HTML. The sibling
  `IDENTITY-ICON router|service <ticket>` shares subject resolution and
  returns strict bounded `icon.*` descriptor geometry for Android Canvas
  rendering; TUI does not display it. Extend `test-tui-protocol` and
  `test-tui-terminal`; both are static until CI.
- The modal prompt buffer is 4096 bytes so advanced torrent creation can
  use the full protocol request-line budget; quick source names keep the
  2048-byte guard. `N` sends `TORRENT-CREATE-V3` with
  `pieceBytes public|private trackerCount tier:URL... commentHex createdByHex
  webSeedCount webSeedURL... source`; the default prefill is
  `0 public 0 - - 0 `. Keep V1/V2 accepted, never echo rejected tokens or
  URLs, and ship prompt/help updates in all three translated catalogs with
  key/placeholder/trailing-space parity.

## Do not

- Do not compile, configure, build, run CTest, the console, sanitizers,
  fuzzers, project scripts, validators or compiler `-fsyntax-only` locally.
  Prepare compile-free checks for manual-only CI and use only static source
  inspection and read-only Git checks locally.
- Do not reintroduce an HTTP admin console, web assets, HTML/CSS/JS, Node/V8,
  QuickJS or a browser bridge.
- Do not install the TUI as a service, start a second router instance or let it
  open files/peer connections directly.
- Do not leak keys, private identities, raw paths or file descriptors through
  status/log responses.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

Exercise End followed by Down and Page Down in Help and Torrent Details
below six rows or forty columns. Drawing may skip viewport clamping.
Check saturation in `test-tui-terminal` and restore the window size to
verify that the final page appears.

- Add/extend `test-tui-protocol`, `test-tui-ipc-regression`,
  `test-tui-terminal`, `test-tui-pipe-name`, `test-tui-win32-pipe`,
  `test-tui-live-config` as applicable; labels `tui`, `ipc`, `platform`.
- Extend `tests/fuzz/fuzz-tui-protocol.cpp` for new parsing surfaces.
- Prepare manual checks for resize, key/mouse navigation, long lists, escaping,
  terminal cleanup and Win32 console/VT behavior.
- Torrent admin changes need `TORRENT-*`/`PARITY-005` regressions and a daemon
  shutdown/reload check.
- Record UI/console runs as pending until the manual Windows/Linux job executes.

## Tracking

Use `TUI`/E, `TORRENT`/N and `PARITY-005`. Record protocol version, request
types, bounds, authorization, tests and the terminal/platform CI lane. Update
the TUI protocol document for any wire change. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [TUI protocol and terminal checklist](references/tui-checklist.md)
- [TUI IPC design](../../../docs/tui-ipc.md)
- [Windows TUI](../../../docs/TUI-WINDOWS.md)
- [Global policy](../../../AGENTS.md)

Exercise shrinking and growing the same mixed-width row against the shared
column-budget helper. Include combining marks adjacent to wide glyphs so
code-unit boundaries and exact column limits are independently checked.
Platform render and keyboard behavior still need terminal evidence.

For directory pages check membership churn independently of profile
counters. Use InspectProfile for resident facts. An administrative read
must not load a missing profile, refresh eviction time or run IsBad.
Keep the legacy eight-field router reply separate from extended pages.

Keep directory and exploratory concentration diagnostics aggregate only.
A zero decile is unknown. Use a fresh bounded sample outside selection,
discard grouping keys and never interpret the advisory as a ban.

Compare event sequence gaps with the ring capacity. Clear only the
view cursor, preserve the ordinary log stream and never add free-form
operands to the lifecycle and reachability ring.

For TUI metric masks match the left shift operand to the parsed
field width before shifting. Check both queue and service warnings.

Review NETWORK-POLICY independently of CONFIG. A non-default startup
option owns the whole group. Compare the pending revision against the
loaded state and the fixed on-disk leaf, and never retry an uncertain
save. Saving does not reset a live token bucket.

For NETWORK-POLICY keep the pending revision with the draft during
editing. Display active, scheduled and proposed values separately.
Reject confirmation if the preview no longer fits after resize.
A declared speed of zero cannot seed a guided recommendation.

For timed diagnostics register only fixed producer events without
operands. Keep the monotonic expiry and level in one atomic read.
Exercise expiry independently from the local presentation filter and
confirm that a second component stays at its global level.

For address searches invalidate the revision on every index or origin
mutation, including resolver insertions and subscription updates.
An empty filtered page can have a continuation. A missing origin is
unknown and cannot serve as evidence of manual ownership or trust.

For router events, filter by observed Unix time but advance clear
cursors by sequence. Test backward clock steps, ring eviction and
generation changes. Android must validate even filtered-out rows.

For HTTP account refresh, keep the verb operand-free and the
statistics field numeric. Check both the Android and terminal
labels when extending an existing operational metric row.

- Match policy reload verbs against zero operands in the desktop parser
  and the literal zero placeholder plus revision zero in Binder and JNI.
  Keep queued SAM admission distinct from the installed policy revision.

- Treat transport selections as attempts, independent of successful
  handshakes. The four recent-version masks use TCP4, TCP6, UDP4,
  UDP6 order. Bits 0 to 3 represent versions 2 to 5. Zero means
  no observation during the last fifteen minutes. Do not merge this
  state into the signed-address advertisement string.

Keep the offline warning at the end of a ticketed service row.
The manual check observes the current signer and schedules a reread.
Never present admission as a successful renewal.

Clamp the operational status page to the number of rows actually
rendered, including optional diagnostics. Check End followed by Down
and Page Down. A sentinel at INT_MAX cannot be incremented directly.

The optional --watch-progress observer uses only PROGRESS over
the existing authenticated local endpoint. Exercise frozen sequence,
observer suspension, unavailable sampler and a live service stall
separately. Never trigger a restart from missing or delayed samples.

Clock diagnostics are read-only STATE fields
(`clock.synchronized`, `clock.applied_ms`, `clock.target_ms`,
`clock.consensus`, `clock.consensus_age_s`) bounded to the ProtocolClock
offset range and 96 h consensus age. Unknown/malformed values must not
imply synchronized, and these fields never authorize routing, trust or
floodfill decisions. Do not expose NTP server names or credentials.

Administrative receipt validation is per verb: accept only the fields that
`BuildAdminCommandResult` emits for that command and return `Unknown` for a
field from another verb, an unknown key, or a contradictory state token on
completed/accepted receipts, even when a value is empty. Error receipts keep
`result=error` but still reject unknown keys and foreign fields. Accepted
receipts remain `Pending`; `outcome` is allowed only for the closed set of
terminal admin actions (`reseed`, `tunnel-start`, `tunnel-stop`, `tunnel-set`,
`address-add`, `address-replace`, `config-apply`, `service-set`, `sybil-run`)
and is rejected on `status`, `name`, etc. Keep a regression in
`test-tui-console` for each new administrative verb or field.
