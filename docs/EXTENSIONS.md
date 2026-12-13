# MyEd extension API v1

Extensions run only after the user loads a manifest and approves its executable. There is
no project-controlled automatic loading. A separate process isolates crashes and blocking
work; it is **not an OS sandbox**. Extensions retain the user's operating-system privileges.
Commands, panels and logs are controlled through Tools → Extensions. Stop, restart and
unload controls are available. Loading an extension never executes a shell command string:
the configured program and argument array are passed directly to QProcess.

## Manifest

```json
{
  "apiVersion": 1,
  "id": "example",
  "name": "Example",
  "program": "python",
  "arguments": ["myed_example.py"],
  "commands": [{"id": "uppercase", "title": "Uppercase Selection"}],
  "panels": [{"id": "info", "title": "Example Information"}]
}
```

Paths are relative to the manifest directory unless absolute. Bare program names use PATH.
Use a real executable such as Python or Node, not a shell-specific alias or npm `.cmd` wrapper.
Tools → Extensions → Create Example Extension generates a working Python example and
manifest without running it. Adjust the executable, then load the manifest explicitly.
IDs match `[A-Za-z][A-Za-z0-9._-]{0,63}`. There may be at most 32 commands and 8 panels.
A manifest is limited to 256 KiB and 128 arguments. Unknown API versions are rejected.

## Transport

UTF-8 newline-delimited JSON on stdin/stdout, one object per line. Reserve stdout for the
protocol. Diagnostics go to stderr and are recorded in a rolling extension log. The output
buffer is limited to 1 MiB. Parsing is done in bounded event-loop batches.

Host sends:

```json
{"type":"initialize","apiVersion":1,"capabilities":["commands","panels","selection-edit"]}
```

Extension replies within five seconds:

```json
{"type":"ready","apiVersion":1}
```

Invoking a declared command sends:

```json
{"type":"command","requestId":1,"command":"uppercase","context":{"file":"/project/main.py","language":"Python","line":4,"column":2,"selection":"sample"}}
```

Line/column values are zero-based; columns are UTF-16 offsets. Context includes only the
primary editor's filename, language, position and selected text, not the full document.
Selection is limited to 64 KiB. Up to 16 requests may be outstanding.

A command can return a value:

```json
{"type":"result","requestId":1,"value":"Done"}
```

Or report an error:

```json
{"type":"error","requestId":1,"message":"No selection"}
```

Or propose a replacement of the original selection:

```json
{"type":"edit","requestId":1,"text":"SAMPLE"}
```

Edits require a before/after review and Apply. Closed, read-only, changed documents and
changed selections reject stale edits. A replacement is one undoable edit. One edit/result
settles a request. The host sends `{"type":"cancel","requestId":1}` after ten seconds and
ignores late results. Extensions should honor cancellation; Stop kills the process if needed.

Declared panels accept updates after the ready handshake:

```json
{"type":"panel","id":"info","format":"markdown","text":"# Example\nCommand completed."}
```

Other formats display as plain text. Panels are read-only, dockable and use the application's
existing panel behavior. Panel updates are limited to 64 KiB. Undeclared panel IDs, malformed
JSON, oversized messages or invalid handshakes stop the extension and write a log entry.
Panel links allow HTTP/HTTPS only when the user clicks them.

## Logs and lifecycle

Logs live in the application's local data directory under `extension-logs`. Current and
previous log files are each bounded to approximately 2 MiB. The extension menu opens its
current log. Exiting MyEd stops loaded extensions. Extensions are not automatically restored
in the next session. This API does not yet include filesystem transactions, language-service
registration, native widget injection, debugger APIs or an extension marketplace.

## MyEd 0.8 compatibility and resilience
Optional manifest fields: minimumMyEdVersion / maximumMyEdVersion (X.Y.Z), startupTimeoutMs / commandTimeoutMs (100–120000). Defaults: 5000 / 10000 ms. User grants govern context messages, selection-edit responses and panels; they are not an OS sandbox. A command timeout stops only that host by default (extensions/stopOnTimeout). Readiness, cumulative CPU/RSS, pending/timeouts and protocol byte totals are visible in Help → Stability and Performance. Diagnostic mode disables loading extensions.
