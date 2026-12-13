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

Initial implementation now covers the six modules. Windows checkpoint run 49070513061
failed on Windows RPC `small` macro collision in libvterm header and mixed-type
qBound; both fixed locally. DAP/mock tests, task DAG, test explorer, root settings,
EditorConfig, WSL URI mapping and multi-root persistent watch indexing added after
that checkpoint. Full compilation and interactive validation remain pending.
Local current branch: work/batch-151-250; remote feature/batch-151-250 at
ce5395943675f0c4400ac451a4fb87c33494f30d (partial checkpoint only).
Validation: diff checks, meaningful helper/protocol tests, Windows CI and installer.
Real shell TUIs, actual debug adapters and external tools still need manual acceptance.
Do not add subagents: current instructions prohibit delegation without explicit request.
