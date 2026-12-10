# MyEd syntax definitions

Start from [syntax-example.json](syntax-example.json). Use **Tools → Syntax Highlighting → Import Syntax Definition** to install the file into your MyEd profile. Open a matching file for automatic detection, or choose the definition from the same menu for the current tab.

| Field | Meaning |
| --- | --- |
| `schemaVersion` | Use `1`. |
| `id` | Stable lowercase identifier. With a language server, use its LSP language ID. |
| `name` | Display name in the menu. Use a unique name. |
| `extensions` | File extensions without a dot. |
| `keywords` | Case-sensitive words for highlighting and keyword completion. |
| `lineComment` | Optional literal line comment prefix. |
| `blockCommentStart`, `blockCommentEnd` | Optional paired delimiters for multiline comments. |

MyEd also colors numbers and single- or double-quoted strings. To use a language server with an imported syntax, open a saved file, select **LSP Client → Configure language server command**, enter the installed executable and arguments for its stdio transport, and start the server. Server capabilities determine the availability of completions, definitions, diagnostics, symbols, and parameter help.

**Signature Help** is available with **Ctrl+Shift+Space**. MyEd also requests it after an opening parenthesis or comma when the server is ready. **View → Panels** lists dock shortcuts. Close or collapse a panel and reopen it from the status bar.

The JSON format currently describes lexical highlighting. Grammar-based parsing, syntax-aware folding, and importing syntax files from other editor formats are outside schema version 1.
