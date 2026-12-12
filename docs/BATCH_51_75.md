# MyEd Native 0.3.9 — Parallel LSP and batch 51–75

## Language servers
- Independent transports are retained per server profile and project root.
- Switching HTML, JavaScript/TypeScript, CSS, Python, C/C++ and other configured languages
  activates the appropriate retained transport instead of terminating another language.
- JavaScript and TypeScript intentionally share a TypeScript server profile; CSS/SCSS/Less
  can also share their compatible CSS profile. Different projects get separate transports.
- LSP Client → Configure language server command lets you choose a language without
  opening a file of that language first. Built-in and externally defined syntaxes are listed.
- LSP Client → Running Language Servers lists active profiles and roots. Stop current,
  restart current and stop all commands are available. Auto-start remains optional.
- Windows discovery includes APPDATA/npm. Standard npm .cmd wrappers are resolved to
  their Node script when possible; otherwise configure `node "absolute/script/path" --stdio`.
- Executables are not installed automatically. Commands and paths remain user-configurable.

Preset sources:
https://github.com/hrsh7th/vscode-langservers-extracted
https://github.com/typescript-language-server/typescript-language-server

## Project tools (51–61)
Tools → Project Files includes modified buffers and Git status, a local import dependency
tree, broken inline Markdown links, moving a file with a reviewed Markdown link update,
nested file/folder creation, literal batch renaming, and folder comparison/synchronization.
The same exclusion patterns are used for search and indexing. Respect .gitignore uses
Git's own tracked/untracked listing in Git projects. Reveal Excluded overrides configured
exclusions, while .git/.svn internals remain excluded. Git is required for exact ignore rules.
File → New Scratch Buffer creates an untitled buffer outside project scanning.

Limits and supported scope:
- Local imports are recognized heuristically, including quoted paths and common Python,
  Java, Rust and Perl module forms. Package resolution and dynamic imports are not a full compiler graph.
- Markdown checks/updates cover inline local links and images; not reference-style links,
  HTML links or heading-anchor validation. Move/link updates require saved affected buffers.
- Batch rename uses literal filename replacement, previews every change and refuses collisions.
- Folder comparison is SHA-256 based. Selected copies go left → right after review, with no deletion.
  Open destination buffers must be closed. Selected copy/write plans are limited to 32 MiB.
- File enumeration runs in background, with cancellation and a 50,000-file bound.
  Reports/tables are bounded to 5,000 results to avoid populating an unbounded UI tree.

## Tabs, splits and display (62–75)
- View → Tab Groups creates named/color groups, filters their tabs and moves tabs between groups.
  Group assignments for saved files are included in session state.
- File → Move Current Tab to Another/New Window transfers text, dirty baseline, undo/redo,
  selection, scroll and recovery ownership. Dragging a tab outside its window also detaches it.
  A destination that already has that file open is refused. Drag behavior depends on the window manager;
  explicit File commands remain available.
- Split Editor supports nested horizontal/vertical splits, bounded to eight panes, with shared text
  and independent view positions. The nested topology is included in session state.
- View → Synchronize Split Scrolling optionally maps scroll progress between panes.
- Comfortable Reading Width centers a configurable-width editing viewport.
- Presentation Mode (Ctrl+Alt+P) hides tools and increases the font; Escape restores it.
- Maximize Active Editor Temporarily (Ctrl+Alt+M) hides panels and sibling panes; Escape restores it.
- Window geometry is saved separately for each display-name/geometry/DPI arrangement.
- High Contrast offers customizable foreground/background colors; syntax colors are disabled in this mode.
- Caret Spotlight and caret width/blinking are configurable. Qt blinking duration is application-wide.

## Validation
Windows Release compilation and native_smoke passed in run 49010090223. Coverage includes
synthetic parallel-server routing, process retention, cached diagnostics, npm wrappers when Node
is available, nested split restoration, transfer/undo, scanner exclusions, Markdown relocation
and stale-write protection. Installer packaging also passed.
Manual acceptance is still needed with real installed language servers and multi-monitor/window-manager setups.
