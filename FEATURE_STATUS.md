# MyEd feature tracking

Status refers to local implementation. Current changes have not been compiled or tested on Windows.

## Implemented locally, awaiting validation
- Toggle sidebar tabs and terminal controls.
- Tab context menu, pinning, move left/right, close left/right and close unpinned tabs.
- Double-click empty tab bar to create an untitled document.
- Retain language-server documents across tab switches.
- Cache symbols by document content and avoid repeating unchanged symbol requests.
- Reuse symbol icons and populate symbol trees in bounded event-loop batches for every language.
- Auto-hide pointer tracking across child widgets.
- Configurable auto-hide closing delay.
- Panel layout lock.
- Additional syntax definitions and Markdown documentation rendering.

## Previous releases, with remaining gaps
- Docking on all four edges, floating and editor splits.
- Named sessions and layout presets.
- Bookmarks, open-tab search, file drops and project tasks.
- Git comparisons, change review and checked replacement previews.
- Keyboard shortcut customization and import/export.
- Recovery snapshots, with interactive recovery center still pending.

## Pending
- Measure file switching across Java, Perl, Rust, Python, PHP, C/C++ and external language definitions.
- Project-wide background indexing; symbol-tree population is now incremental locally.
- Large-file mode and opening/switching timing diagnostics.
- Persistent outline expansion and selection per document.
- Restore auto-hide mode and rail ordering reliably across sessions.
- Undo layout changes and dock target previews.
- EditorConfig support.
- Git status decoration in file explorer.
- Interactive breadcrumbs.
- Preview tabs and command-palette favorites.
- Save timeline and line change markers.
- Search keyboard shortcuts by pressed key.
- Project-specific extension and language-server associations.
- Build/run task dependency chains.
- Formatting previews.
- Interactive scrollable hover documentation and remote documentation images.
- Replace terminal renderer with an established VT engine and test PowerShell/WSL sessions.
- Complete synthetic and interactive regression coverage before release.

## Batch policy
Implement the 100-item proposal list in numbered batches of 25, in its original order.
Batch 1 covers items 1–25. Implementation is in progress and has not been compiled.
Locally added selection tools cover prefixes, suffixes, numbering, reversing, shuffling,
collapsing repeated blank lines, tab expansion, surrounding text, quote conversion and
moving a selection to a file. Existing indentation conversion also needs verification.
Multicursor, rectangular selection, alignment, completion of statements, batch line-ending
conversion and snippets remain unfinished in batch 1.

### First batch implementation update
Local additions now include Alt+Click cursors, vertical cursors, next-occurrence selection,
skip occurrence, splitting a multiline selection, rectangular selection from endpoints,
simultaneous typed insertion/deletion and grouped undo. Snippet libraries support numbered
tab stops, filename/date variables, project storage, JSON import/export and preview.
Statement completion currently inserts a semicolon for the configured semicolon languages.
These features remain uncompiled and require regression checks, especially cursor merging,
column selection around tabs, clipboard behavior and snippet placeholder editing.

### Clipboard and rectangular selection follow-up
Added local multiline clipboard distribution, simultaneous cut/copy, arrow/Home/End movement
and Shift selection for multiple cursors. Alt+Shift dragging creates a rectangular selection
using logical character columns; visual tab-expanded columns remain to be validated.
Added regression cases for grouped multicursor undo/redo and numbered snippet navigation.
These cases have not been executed; no new Windows build has been produced.
