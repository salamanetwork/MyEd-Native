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
