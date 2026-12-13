# Batch 151–250 implementation checkpoint

Baseline: 0.5.0, remote a1a1e86e4577023d13ab464d9ae32aafc46ee825.
Target: 0.6.0 on feature/batch-151-250; main stays unchanged.
User authorized all 100 items, implementation and build, without additional approval.
Do not report an item complete merely because a command/menu exists.

Modules planned:
- Search 151–160: folder/size/group filters, pinned result sets, filename glob,
  fuzzy symbol ordering, Arabic normalization, CSV/JSON export. Existing partial
  results/cancel and per-file counts are retained.
- Recovery 161–180: snapshot center, bounded local save history, external change
  monitoring/merge, safe save retries and failure recovery, identity/duplicate checks,
  session preview/selection/new window, caret/selection/scroll persistence and cleanup.
- Git 181–200: asynchronous porcelain client, hunk actions, commits/templates/history,
  blame/branch comparison, conflict editor, branches/stash/worktrees/hooks/review.
- Terminal/tasks 201–220: vendored MIT libvterm 0.3.3 (Neovim pinned commit
  934bc2fbf21800ac3458a499df8820ca5fb45fd3), ConPTY transport, screen/alternate buffer,
  resize/keyboard/paste, profiles/session metadata/movement/links/scrollback, task DAG
  and diagnostics. Preserve upstream license; compile C sources as C11.
- Debug/tests 221–240: DAP transport + capabilities + adapter launch/attach/config,
  breakpoints/logpoints/conditions/hit counts, stack/scopes/variables/watch/evaluate/
  setVariable/steps, test discovery/runners/results/rerun failed/coverage imports.
- Projects 241–250: multiple roots and settings per root, EditorConfig provenance,
  build/tool/WSL discovery, changed-only persistent background indexing and watching.

Initial implementation covers all six modules. Windows checkpoints exposed an RPC macro collision, qBound type mismatches and QPointer range iteration; these have been corrected. Final combined Windows x64 compilation and native_smoke passed in run 49074137338 for source commit 5877e8eef1641a1fa8821fcc3a1174534777e8a8. The installer artifact is 16658834990. Additional fixes include process-tree cancellation, filesystem watcher fallback, canceled-index restart, external reload format metadata, stale debugger callbacks and settings isolation for smoke tests.

The authoritative numbering is in BATCHES.md. Arabic usage and limitations are in BATCH_151_250_AR.md. Real shell TUIs, actual debug adapters, external test tools, WSL and graphical interactions require manual acceptance after CI. Do not infer interactive acceptance from protocol fixtures.
