# MyEd Native

MyEd is a C++20 and Qt Widgets editor for source code and Markdown.

Development version: **0.8.1**, follow-up to the user-tested 0.8.0 baseline: settings restore, index-cache repair and optional adaptive load management. See the [Arabic follow-up guide](docs/STABILITY_0_8_1_AR.md). See the [Arabic stability guide](docs/STABILITY_0_8_0_AR.md). See the [Arabic UX guide](docs/UX_0_7_0_AR.md). See the [Arabic usage and acceptance guide](docs/BATCH_251_275_AR.md) and [validation status](FEATURE_STATUS.md). Language servers, debug adapters, Git and project test tools are installed separately.

0.6.2 removes dock restyling from focus-change callbacks and adds a native-Windows combo popup/lifecycle regression. See the [Arabic stability fix notes](docs/FIX_0_6_2_AR.md).

## Source layout

| File or group | Responsibility |
| --- | --- |
| `src/main.cpp` | Application startup and session restoration |
| `src/window.hpp` | Main window declarations and shared state |
| `src/window_*.cpp` | Menus, appearance, documents, language services, search, and workspace |
| `src/editor.hpp`, `document.hpp`, `syntax.hpp` | Text editing, preview, and syntax definitions |
| `src/outline_client.hpp` | Language Server Protocol transport and messages |
| `src/terminal.hpp`, `vt_screen.hpp`, `third_party/libvterm/` | Windows ConPTY transport and MIT VT screen engine |
| `src/command_console.hpp`, `task_graph.hpp`, `test_explorer.hpp` | Tasks, dependency scheduling and test runners |
| `src/dap_client.hpp`, `window_debug.cpp` | Debug Adapter Protocol transport and debugger UI |
| `src/window_recovery.cpp`, `recovery_store.hpp`, `window_git.cpp` | Recovery/history and asynchronous Git review |
| `src/editor_config.hpp`, `uri_mapping.hpp`, `window_project_environment.cpp` | Per-root settings, EditorConfig and WSL mapping |
| `src/smoke_tests.cpp` | Startup and feature regression checks |
| `packaging/MyEd.iss` | Windows installer |

Use the module that owns a behavior when adding features. List new C++ translation units explicitly in CMake. Set the release version in the root `CMakeLists.txt`; configuration generates the application and installer version files.

## Build and test

Install a C++20 and C11 toolchain, CMake 3.24 or later, and Qt 6.5 or later. The Windows CI workflow pins its Qt version.

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

On Windows, use **Terminal → Open in Windows Terminal** for an external shell in the current project folder. The integrated shell is still available. **Edit → Find / Replace in Workspace** previews literal UTF-8 replacements. Check the files to update and apply the preview. Open files and files modified after preview are skipped.

### Language service follow-up 0.8.2

Per-language completion controls, a live server health dashboard, project-specific server disable, bounded response timings and configurable timeouts/restart limits. See [Arabic usage and limits](docs/LANGUAGE_SERVICES_0_8_2_AR.md). Windows x64 build, 7/7 CTest suites, five additional stability runs, installation integrity and installer packaging passed in [run 49193415027](https://github.com/salamanetwork/MyEd-Native/actions/runs/49193415027) for source `fcac7a98a3e314b585358383261d39471eb572fa`. Interactive acceptance on user projects remains pending.

### Responsiveness and recovery 0.8.3

Bounded completion candidate collection, optional stalled-server recovery, cancellation-aware retry scheduling and monotonic request timing. See [usage, defaults and limits](docs/RESILIENCE_0_8_3_AR.md). Windows x64 build, 8/8 CTest suites, five additional stability runs, installation integrity and setup packaging passed in [run 49199895260](https://github.com/salamanetwork/MyEd-Native/actions/runs/49199895260) for source `dd30a03add19f3e24ff5824db9b153c0fdd1d44d`. Interactive testing on real language servers remains pending.

### Index consistency 0.8.4

Optional source-content verification for cached project words, bounded source/cache reads, cooperative worker cancellation with bounded forced-stop fallback and per-root hash/reuse diagnostics. See [usage and limits](docs/INDEX_INTEGRITY_0_8_4_AR.md). Windows x64 compilation, 9/9 CTest suites, five extra stability runs, staged integrity verification and setup packaging passed in [run 49326272839](https://github.com/salamanetwork/MyEd-Native/actions/runs/49326272839) for source `099c60107cc3b5313f47bc4f8ef12ee8f8e4e4f1`. Real-project interactive acceptance remains pending.

### Workspace and Explorer follow-up 0.8.5

Projects can reference additional folders, and Workspace Explorer can collect independent folders and projects without replacing the previous folder. Project-local virtual groups store file references without making disk folders. File, symbol, diagnostic and task context menus, saved Explorer column widths and right-aligned toolbar search are included. TypeScript runtime discovery/manual selection and explicit initialize-error handling address missing-tsserver diagnostics; unsupported declaration requests are gated by server capabilities. See [Arabic usage, validation and remaining limits](docs/EXPLORER_0_8_5_AR.md). Windows x64 compilation, 9/9 CTest suites, five additional stability runs, staged installation integrity and installer packaging passed on 2026-12-14 in [run 49335262736](https://github.com/salamanetwork/MyEd-Native/actions/runs/49335262736) for source `351b8391425703df3d78fca6aa2bf325ecc83a73`. Interactive acceptance remains pending.

### Project hierarchy and Properties 0.8.6

Project Explorer now shows project → folders → files; Workspace Explorer adds the workspace level. Opening a plain folder creates a temporary editor project/workspace context without creating `.edx`/`.edw` files beside the source. Existing-project selection, embedded temporary-project persistence, explicit project materialization, stable project scope while browsing subfolders, and a dockable Properties panel are included. Directory rows arrive through QFileSystemModel and are added in bounded UI batches. See [Arabic usage and acceptance guide](docs/HIERARCHY_0_8_6_AR.md). Windows x64 compilation, all 10 CTest suites (47.27 s), five extra stability runs (5.72 s), staged integrity verification and setup packaging passed in [run 49454001738](https://github.com/salamanetwork/MyEd-Native/actions/runs/49454001738) for source `6723e78a7c0f442438e42b180d0143d364b9eb8c`. Interactive acceptance is pending.
