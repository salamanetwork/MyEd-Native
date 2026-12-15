# MyEd Native feature status

## Validated baseline
0.3.7 was uploaded to main at ea65f5006b26caea2d5545afbe48c3b3f0a66c42.
Windows compilation, native_smoke and installer packaging passed in run 48962511559.
The user received the installer and reported successful testing.
This supersedes earlier statements that 0.3.7 was uncompiled.

## Validated 0.3.8 baseline, batch 26–50
Windows compilation, native_smoke and installer packaging passed on 2026-12-12 in run
48987651122 for fc848cb122e3c71494470596e7e7b91071ae8649 on feature/batch-26-50.
Main remains at the user-tested 0.3.7 baseline. Interactive acceptance of the new tools
is pending. See BATCHES.md for the authoritative numbered list and docs/BATCH_26_50.md
for the Arabic test guide.
The original 26–50 list was supplied by the user on 2026-12-12.

### First-batch follow-ups
- Rectangular selection now maps columns across tabs using the configured indent width.
  An endpoint inside a tab includes the whole tab; it does not split a tab into spaces.
- Sorting preserves the final newline; descending and case-insensitive sorting are available.
- Separator alignment preserves indentation.
- Undo/redo and mouse clicks cancel stale snippet navigation.
- Regression cases cover these behaviors.

### Second-batch scope and limits
26: Language-filtered snippets in completion, excluding simple comment, quote and member-access contexts.
    This is a lexical filter, not a complete language-server scope analysis. Configurable in Preferences.
27–29: Built-in source/class/interface/test templates, custom named templates and license headers.
    License text must include appropriate comment markers. Templates do not guess license terms.
30: Preview and edit generated documentation for a single-line function declaration.
    Complex/multiline signatures require manual review. Python docstrings are inserted in the function body.
31: Bounded Emmet-style subset: tags, class/id, child/sibling and repetition. Not the full Emmet grammar.
32: Optional HTML/XML closing tags on typing >. Off by default; excludes void and self-closing tags.
33: Explicit Rename Matching Tag command updates paired tags in one undo group.
34: Optional gutter swatch for the first hexadecimal CSS color on each visible CSS/HTML line.
35: Color picker inserts HEX/RGB/HSL including alpha.
36–37: Background Regex playground with numbered/named captures, offsets and unmatched groups.
38–40: Selection JSON string, URL and Base64 encode/decode; invalid input leaves source unchanged.
41–43: JSON validation with error navigation, format/minify and recursive key ordering.
44–46: CSV separator choice, encoded CSV open and editable table preview with explicit Apply.
    Quoted fields/newlines supported. Source conflicts are checked before Apply. 20,000-cell cap.
47: Read-only hexadecimal preview, limited to the first 1 MiB.
48: BOM-based Unicode detection and explicit encoded opening/reopening.
    Supported codecs: UTF-8, UTF-16/32 LE/BE, Latin-1 and system codec. No heuristic legacy-charset detection.
49: Save As with encoding, with unrepresentable-character errors before writing.
50: Async read-only archive browsing using tar/libarchive from PATH; no files extracted to disk.
    8 MiB/15-second preview limits. Archive support depends on the available tar implementation.

## Remaining infrastructure work
- Interactive recovery center, persistent outline expansion/selection and layout undo.
- EditorConfig, explorer Git decorations and interactive breadcrumbs.
- Save timeline, formatting previews and scrollable hover documentation.
- Replace the terminal renderer with a mature VT implementation.
- Broaden interactive tests across languages and platforms.

## Current work: 0.3.9, parallel language servers and batch 51–75
Windows Release compilation, native_smoke and setup packaging passed in run 49010090223
for commit 7fa48c0917eb4c31e5a120b1143dfa7d8582fe64 on feature/batch-51-75.
The branch contains the 0.3.8 work accepted by the user plus this batch. Main has not been changed.
See docs/BATCH_51_75_AR.md for the Arabic guide and docs/BATCH_51_75.md for scope,
commands and limitations. The test suite includes a synthetic multi-process LSP server fixture;
this verifies routing and process retention without requiring externally installed servers.
Real HTML/CSS/JS/Python server acceptance and multi-monitor/drag interactions remain manual checks.

## Current work: 0.4.0, batch 76–100
The verified 0.3.9 baseline was restored from 975818cea6eb31e3213f895f57806efedf62acb7,
and every baseline blob was checked against GitHub before adding this batch.
Windows Release compilation, native_smoke (3.93 seconds) and installer packaging passed
on 2026-12-12 in run 49023426766 for commit cbc819060dc1ee772c3adc3de013652f3666472a
on feature/batch-76-100. Main remains unchanged. Installer artifact:
https://github.com/salamanetwork/MyEd-Native/actions/runs/49023426766/artifacts/16638032043
Artifact archive SHA-256: 9b9d3f255f7d63a77137c3fd9cf0cc233b75246f9b203d757d25553035872319.
Scope and limits are documented in
`docs/BATCH_76_100_AR.md`; the separate-process API is specified in `docs/EXTENSIONS.md`.
New checks cover Markdown headings/tables/embedded export, PDF creation, line geometry,
project configuration, stdin/environment/task logs and extension handshakes/edit/error handling.
Real printer output, platform font coverage, preview interaction and third-party extensions
still require interactive acceptance.

## Current work: 0.5.0, batch 101–150
First implementation includes lexical scope/folding/navigation, capability-gated LSP
insight and refactoring, process telemetry and controls, formatting previews and a
background multiline search/replacement tool. Scope, operational limits and
server-dependent behavior are recorded in docs/BATCH_101_150_AR.md.
Windows Release compilation, native_smoke (4.51 seconds) and setup packaging passed
on 2026-12-13 in run 49063747469 for commit 1de6ce53621e3b715112a6e13d2915ff340aa26a.
Branch: feature/batch-101-150. All 70 source/repository blobs matched the local tree.
Installer artifact: https://github.com/salamanetwork/MyEd-Native/actions/runs/49063747469/artifacts/16655505871
Artifact archive digest: sha256:cd29ac8314ce2be2184f35bc5ecf6bf404adc60faeee20953017a1de8fdc1a0a
The earlier implementation also passed run 49063131576; the linked final build
includes reviewed server-initiated workspace edits and the associated regression.
Real language-server refactorings, hierarchy accuracy, folding/peek interaction and
representative large-project performance require interactive acceptance. Lexical
scope detection and end-of-line hint labels have the documented limitations.
Main remains unchanged. No Linux/macOS build was run for this batch.

## Development 0.6.0 — batch 151–250

All six implementation modules are present on feature/batch-151-250. On 2026-12-13 Windows x64 compilation, native_smoke, deployment and Inno Setup packaging passed in run 49074137338 for source commit 5877e8eef1641a1fa8821fcc3a1174534777e8a8. native_smoke completed in 5.13 seconds (one CTest executable containing the regression suite). main is unchanged.

Installer: MyEd-Native-0.6.0-Windows-x64-Setup.exe inside artifact 16658834990 (17,625,676-byte ZIP).
ZIP SHA-256: 9b72bcf71c3d2eb60ee88d4e110c0d181d72d2d6007510a8a597f8d792a00dcd.
Build: https://github.com/salamanetwork/MyEd-Native/actions/runs/49074137338
Download: https://github.com/salamanetwork/MyEd-Native/actions/runs/49074137338/artifacts/16658834990

Qt deployment reported nonfatal dxcompiler/dxil and VCINSTALLDIR discovery warnings. These did not fail deployment or installer creation. The installed application has not been interactively exercised in this environment.

See docs/BATCH_151_250_AR.md for numbered scope, configurations, quotas and manual acceptance requirements. Local standalone libvterm C11 screen and bracketed-paste checks passed. DAP fixtures do not substitute for testing real adapters. Terminal rendering, WSL, external frameworks and OS process-tree restrictions need interactive acceptance.

## Development 0.6.1 — batch 251–275

Windows x64 compilation, native_smoke, deployment and installer packaging passed on 2026-12-13 in run 49095941363 for source commit 6250a39dc29e3a4766a5c7bdfc2f77f079cf3cd6 on feature/batch-251-275. native_smoke completed in 6.37 seconds (one CTest executable containing the regression suite). The uploaded source tree was checked against the local tree with no mismatches. main is unchanged.

Installer: MyEd-Native-0.6.1-Windows-x64-Setup.exe in artifact 16668931352 (17,658,041-byte ZIP).
ZIP SHA-256: 538fcd75e62e9e3fbf38b2818716827ad02ca450747989f0b72a4324e51cd806.
Build: https://github.com/salamanetwork/MyEd-Native/actions/runs/49095941363
Download: https://github.com/salamanetwork/MyEd-Native/actions/runs/49095941363/artifacts/16668931352

Automated cases cover a real separate index process, pause/resume/cancel, cache reuse, shared multi-root budget, invalid settings rejection and shortcut-prefix conflicts. Graphical interactions, OS trash, fonts and multi-monitor use still require interactive acceptance. Index memory budgets estimate payload; they are not hard process RSS limits. The symlink cycle case in the automated suite is POSIX-only; Windows junction behavior needs manual acceptance.

Qt deployment emitted the same nonfatal dxcompiler/dxil and VCINSTALLDIR discovery warnings recorded for 0.6.0. Deployment and packaging succeeded. See docs/BATCH_251_275_AR.md for scope and limits. 276–300 remain planned and are not implemented by this batch.

## Development 0.6.2 — panel popup crash investigation

User reported 0xC0000005 reading 0xFFFFFFFFFFFFFFFF in Qt6Widgets.dll in 0.6.1 when opening the Test Explorer backend combo (before Discover). The address-only stack has no matching symbols and does not establish an exact source frame.

Removed synchronous dock stylesheet changes from QApplication::focusChanged; focus indication is painted by the title bar with queued repaint notifications. Added cleanup of toolbar-owned rail callbacks on dock destruction and reused/toggled one Test Explorer per project root. Windows x64 compilation, native_smoke, the new panel_popup_smoke using QT_QPA_PLATFORM=windows, deployment and installer packaging passed on 2026-12-13 in run 49100752089 for source commit d7734e20b353f258b42754c1e1de31354f5c4929. native_smoke took 5.86s; panel_popup_smoke took 0.82s; total CTest time was 6.73s (2/2 tests passed). The source tree was checked against the local tree with no mismatches. The initial compile attempt exposed a common-pointer-type deduction error after introducing the title-bar subclass; that error was fixed before this successful run. Matching MyEd.pdb/executable artifacts are now generated for subsequent crash diagnosis. No claim of reproducing the user's exact exception has been made.


0.6.2 downloads:
- Build: https://github.com/salamanetwork/MyEd-Native/actions/runs/49100752089
- Setup artifact 16669829838: https://github.com/salamanetwork/MyEd-Native/actions/runs/49100752089/artifacts/16669829838
- Setup ZIP 17,666,126 bytes; SHA256 6b6e5f372766a235c7bc8f70c8d32a7c7a94627a1c6aec870187b414cf8ef2f6
- Matching app symbols/executable artifact 16670303582: https://github.com/salamanetwork/MyEd-Native/actions/runs/49100752089/artifacts/16670303582
- Symbols ZIP 9,904,792 bytes; SHA256 d350224375d2f79082007e9f2b2a5a417c42152381f9c8bc03cf068fe43e021e

The native panel regression exercises 24 backend-combo cycles with focus indication on/off, floating/redocking, close/reopen, single-instance toggling and rail deletion. These tests do not run Python discovery or project tests. Confirmation of the user's original unsymbolized exception on their own Windows installation remains pending. Nonfatal Qt deployment dxcompiler/dxil and VCINSTALLDIR discovery warnings are unchanged from earlier builds. main remains unchanged.

## Current work: 0.7.0 UI/UX refinement
Flat curated menus, shared searchable command catalog, menu/toolbar customization, panel picker, Git operation search, optional installed GitHub CLI authorization UI, and Git Ignore detection/highlighting. Windows Release compilation, native_smoke (4.93 seconds), panel_popup_smoke (0.52 seconds) and installer packaging passed on 2026-12-13 in run 49105747690, source e28294fa79cc7b84d7afe73fb2ee1e7c9f582e8f on feature/ux-refinement-0.7.0. Total ctest time 5.49 seconds. See docs/UX_0_7_0_AR.md. Main remains unchanged. Real account authorization and user acceptance are manual checks. No Rust rewrite. Batch 276–300 is not claimed complete by this refinement.

Installer: https://github.com/salamanetwork/MyEd-Native/actions/runs/49105747690/artifacts/16673110758
Installer archive SHA-256: 30108c66717fc257322377b5794176c0b500209df9d5460cb54493d92fb2d0d5
Matching MyEd.exe / MyEd.pdb: https://github.com/salamanetwork/MyEd-Native/actions/runs/49105747690/artifacts/16673175569
Symbols archive SHA-256: 072ab5c60f56e3e054b74e05d4b5dd3bb1a8d1dd78645015ecdb6215d5b6dfdf
The regression exercises modeless command-category switching, popup dismissal and a panel checkbox toggle in addition to catalog/menu invariants. The native Windows panel test continues to open combo popups and cycle float/hide/reopen behavior. Real GitHub authorization was not performed during CI.

## Current work: 0.8.0 stability and performance
Windows x64 Release compilation, native_smoke (5.60s), panel_popup_smoke (0.62s), stability_smoke (1.55s), performance_smoke (1.11s), deployment, staged integrity verification and installer packaging passed on 2026-12-13 in run 49126562496 for source 8aefa5d9834e6a3b3149525c2ec1a36592ab2b59 on feature/stability-performance-0.8.0. CTest passed 4/4, total 8.93s. The source tree matches the local tree. Scope: docs/STABILITY_0_8_0_AR.md. New proposal IDs 281–300 have explicit limits, including partial accessibility audit and host-protocol permissions rather than an OS sandbox. Performance proposals 121–140 are selectively improved; not all are claimed complete. Older BATCHES.md numbering remains separate. No automatic release publication or main merge.


0.8.0 artifacts (same source/build):
- Setup: https://github.com/salamanetwork/MyEd-Native/actions/runs/49126562496/artifacts/16682190197
  ZIP SHA-256: 198cf2537980796f62f8fb15757563fa40541e1697d53d845b315aaa7cb4343f
- Matching executable / PDB: https://github.com/salamanetwork/MyEd-Native/actions/runs/49126562496/artifacts/16682005666
  ZIP SHA-256: 8d1a382ddeef3a61e3aa1f42976646be0553266d3468384273075c39b7c29fd9
- Performance and staged integrity reports: https://github.com/salamanetwork/MyEd-Native/actions/runs/49126562496/artifacts/16681756795
  ZIP SHA-256: f1715d1970ddd8196356ea14d1b1d148bac8da73e9af7260253f1f51a90d2c37

The Windows crash fixture validates a separate helper writing a minidump for a deliberately raised exception in an isolated child, not reproduction of the user's earlier Qt exception. Performance gates use three generated 2500-function files and repeated cached switches, with external LSP/index auto-start disabled for repeatability; this is not a real-server benchmark or a universal latency promise. Native panel popup regression continues to run with the Windows QPA plugin. Diagnostic mode keyboard focus traversal/Esc dismissal is exercised. Actual GitHub release checks and assistive-technology acceptance remain manual. Initial compilation exposed Windows header ordering and a constructor-shadowed lambda capture; both were fixed before this successful run. Main remains unchanged.

## User acceptance of 0.8.0
On 2026-12-13 the user reported successful testing and authorized continuing development. Preserve source 8aefa5d9834e6a3b3149525c2ec1a36592ab2b59 and its 0.8.0 artifacts as the tested rollback point.

## Current work: 0.8.1 stability follow-up
Windows x64 Release compilation, native_smoke (5.14s), panel_popup_smoke (0.56s), stability_smoke (1.28s), performance_smoke (0.84s), stability_followup_smoke (0.25s), deployment, staged integrity verification and setup packaging passed on 2026-12-13 in run 49132815450, source 63d82bb424a907235ec6a46e5065d6227e382a3c on feature/stability-followup-0.8.1. CTest passed 5/5 in 8.11s. Scope: docs/STABILITY_0_8_1_AR.md. Staged settings restore with preview/digest, per-root index cache inspection/repair, optional adaptive CPU pause with manual-pause preservation, stable-release lookup, extension log retention and restart. Main remains unchanged; remaining broader proposals stay explicitly open.


0.8.1 artifacts:
- Setup: https://github.com/salamanetwork/MyEd-Native/actions/runs/49132815450/artifacts/16683929279
  ZIP SHA-256: 2debbc79a213c7b5182bdf0f68fc2798cfd11bb5b565b820997fc3d2ff2dd4fc
- Matching executable/PDB: https://github.com/salamanetwork/MyEd-Native/actions/runs/49132815450/artifacts/16684531031
  ZIP SHA-256: 33d9e58467ccbcadf8268f94ff956e94c87362678b2438488f79f897802fc523
- Performance/staged integrity reports: https://github.com/salamanetwork/MyEd-Native/actions/runs/49132815450/artifacts/16684625754
  ZIP SHA-256: 82ccf8e6fadeb221bc3215d9a2b6bd1c0098ef26eb971e5e4cc2c0ff9867acdd

The follow-up regression validates restore snapshots and preview/snapshot tamper rejection, CPU hysteresis policy, corrupt-entry rebuild followed by cache reuse, manual/load pause independence, and modeless maintenance dialog Esc dismissal. CPU policy is tested with deterministic samples, not by forcing host CPU saturation. Real release-API connectivity and multiple independently running desktop instances still need interactive acceptance. 0.8.0 remains the user-tested rollback point; main is unchanged.

## 0.8.2 — language service follow-up

Implemented: per-language completion delay, limits and sources; live server health with pending/timeouts/retries, capabilities, bounded timings, JSON export and per-project profile disable. Added lsp_health_smoke for cancellation, stale-response rejection, metrics-off, timeout and cleanup. Windows x64 CI passed on 2026-12-14: run 49193415027, source fcac7a98a3e314b585358383261d39471eb572fa. All 7 CTest suites passed (13.33 s), plus five extra stability runs (4.72 s). The isolated crash-context probe passed before the full build and again in CTest. Installation hash verification and installer packaging passed. Interactive acceptance of this batch remains pending. Embedded-language routing remains outside this batch. Details: docs/LANGUAGE_SERVICES_0_8_2_AR.md.

## 0.8.3 — responsiveness and server resilience

Implemented bounded completion assembly without hidden provenance allocation, optional timeout-triggered recovery, cancellation-aware scheduled restarts, stale-document timeout exclusion and monotonic request timing. Expanded lsp_health_smoke covers large lists, restart cancellation, stale-document handling, recovery budget and failed executables. Windows x64 validation passed on 2026-12-14: source dd30a03add19f3e24ff5824db9b153c0fdd1d44d, run 49199895260, job 151354750357. All 8 CTest suites passed in 41.59 s; five extra stability runs passed in 4.80 s. The isolated LSP probe passed before full compilation (16.36 s) and in the full suite; the crash-context probe also passed twice. Staged integrity verification and installer packaging passed. No main merge; real-server interactive acceptance remains open. Scope: docs/RESILIENCE_0_8_3_AR.md.

## 0.8.4 — index consistency

Implemented opt-in SHA-256 source validation in the index worker, bounded reads, observed-change rejection, optional digest schema checks, cooperative worker cancellation with bounded forced-stop fallback, cancellation acknowledgment and per-root/hash counters. The isolated index probe checks same-size/same-timestamp source changes, legacy cache reuse/promotion, invalid digests, oversize handling, canceled paused runs, cooperative/forced cancellation and real worker IPC. Windows x64 validation passed on 2026-12-14: source 099c60107cc3b5313f47bc4f8ef12ee8f8e4e4f1, run 49326272839, job 151782843161. CTest passed 9/9 in 44.24 s; five additional stability runs passed in 5.51 s. The index consistency probe passed before full compilation (0.61 s) and in the full suite (0.60 s), covering both cooperative cancellation acknowledgment and forced stop. Staged integrity verification and installer packaging passed. Source verification is not cache authentication or a filesystem transaction. Main unchanged; real-project interactive acceptance remains open. Details: docs/INDEX_INTEGRITY_0_8_4_AR.md.

## Workspace / Explorer follow-up 0.8.5 — Windows validated

- Project schemaVersion 1 keeps its existing `root` and optionally adds `folders`; older definitions remain readable. Extra folders participate in indexing, LSP root selection, Git repository choices and cache maintenance.
- Open Folder retains prior roots; Workspace Explorer adds project/folder references, and Project/File Explorer expose adding folders and creating projects from existing folders. Save Workspace persists the aggregate.
- Virtual folder groups are project JSON metadata (`virtualFolders`), displayed as labeled list rows with file references. They are not physical folders or a nested workspace tree.
- File Explorer context actions create files/folders, open, copy path/file, paste local files without overwrite, rename, move to system trash and show selectable properties. Renaming/trashing paths containing open documents is refused. Copying directory trees, cut/move, custom icons and semantic file/import refactoring are not added by this batch.
- Symbol/diagnostic context navigation snapshots row metadata rather than retaining raw pointers across asynchronous model refresh; task context actions snapshot task data. Existing terminal and panel-title context menus are retained.
- File Explorer Name/Size defaults are 360/85 pixels and header state is saved. The toolbar retains an expanding spacer immediately before global search.
- Windows npm launch supports `%dp0%` and `%~dp0` wrappers with script-path separators and logs the resolved launch command.
- A user-provided log identified missing TypeScript installation, independently of npm launch. Project/global tsserver.js discovery supplies fallbackPath; a validated manual runtime path supplies tsserver.path. No automatic npm installation is performed; WSL path-mapped sessions do not probe local runtimes.
- A rejected initialize now stops its deadline, retains the actual server message and terminates the failed session without scheduling a recovery retry (a later autoStart event may start it again). Definition/declaration requests respect advertised capabilities.
- Regression additions cover multi-folder roots, virtual groups, context policy, a real Node server launched through both shim forms, TypeScript path priority/explicit overrides, unsupported declaration and rejected initialize without a second timeout.
- Nested workspace loading, draggable hierarchical explorer groups, template creation from folder context, custom icons and full filesystem move/refactoring remain separate work. Existing source-editor refactoring and file-template tools are retained.

Validation: Windows x64 run 49335262736, job 151815223159, source 351b8391425703df3d78fca6aa2bf325ecc83a73. The source tree matches local 31cc646f961d2e837acade8245316a86e9906266. All 9 CTest suites passed in 46.79 seconds; five extra stability runs passed in 5.59 seconds. Early crash/LSP/index probes, staged integrity verification and setup packaging succeeded. Setup artifact 16782600347; symbols 16782725141; performance 16779314885. User acceptance is pending. Main remains at its existing baseline; the update is on feature/explorer-0.8.5.

## Hierarchy / temporary contexts / Properties 0.8.6 — Windows validated

- Visible Project/Workspace explorers are real QTreeWidget hierarchies; legacy list widgets remain hidden selection adapters for existing project commands. Project names expand to primary/additional roots, directory contents and virtual-file groups. Workspace Explorer adds a containing workspace node even without an `.edw` file.
- Open Folder creates an in-memory project when opening independently. With existing projects it offers independent temporary-project vs add-to-project; multiple-project targets are selected explicitly. Temporary contexts do not create source-folder definition files automatically.
- Folder enumeration uses QFileSystemModel; UI population yields after at most 256 rows or an 8 ms loop budget. Separate live-node identities allow the same directory to appear in more than one logical position. Stale listing callbacks are discarded on rebuild; shutdown disconnects hierarchy/Properties callbacks before member widgets are destroyed.
- Browsing a child directory updates File Explorer's location without promoting that directory to a new index/LSP root. Project selection does not force-hide its own tree to reveal File Explorer. Input-triggered activation is deferred and hierarchy context popups are nonblocking with deferred cleanup.
- Temporary definitions, folders and groups are serialized in named/startup sessions and under workspace `temporaryProjects`. Session snapshots can refresh an embedded temporary project's metadata without duplicating it. Save Temporary Project As explicitly writes `.edx` and converts reference paths. Save Workspace is still needed to persist that conversion into an already saved workspace definition.
- Close Workspace supports temporary containers. Closing a temporary project's primary folder removes its context; closing a folder shared with another project stays scoped to the selected context. Source files and open documents are retained.
- Properties is a normal dock/rail panel with copyable path/type/ownership/definition metadata, disk attributes, registered-folder/project counts and live open-buffer line/character/encoding/dirty information. It does not recursively read closed-file contents or sum directory sizes. Ownership is tracked by project root rather than a stale row number.
- `hierarchy_smoke` uses isolated test settings and covers multiple temporary roots, target-specific folder addition, no implicit `.edx`, workspace roundtrip, session metadata override, nested physical file listing, root-preserving navigation, stable Properties ownership, repeated directory occurrences and temporary/shared context closure. Other smoke suites are retained.
- Workspace Roots remains an optional compatibility/advanced panel. Nested workspace definition loading, whole-project statistics, compiler-manifest generation and earlier Cut/Move/semantic file-refactoring backlog are not added here. Interactive acceptance is pending.

Validation: Windows x64 run 49454001738 / job 152234283629, source 6723e78a7c0f442438e42b180d0143d364b9eb8c. Local/remote source tree c8d68b7c07cff85b6862898405b464674abf00af matched before building. All 10 CTest suites passed in 47.27 seconds, including hierarchy_smoke in 0.35 seconds; five additional stability runs passed in 5.72 seconds. Isolated crash/LSP/index probes, staged installation integrity and setup packaging succeeded. Setup artifact 16840551507; symbols 16840551512; performance 16840281918. Source is on feature/hierarchy-0.8.6; main was not changed. Interactive acceptance is pending.
