# MyEd Native

MyEd is a C++20 and Qt Widgets editor for source code and Markdown.

## Source layout

| File or group | Responsibility |
| --- | --- |
| `src/main.cpp` | Application startup and session restoration |
| `src/window.hpp` | Main window declarations and shared state |
| `src/window_*.cpp` | Menus, appearance, documents, language services, search, and workspace |
| `src/editor.hpp`, `document.hpp`, `syntax.hpp` | Text editing, preview, and syntax definitions |
| `src/outline_client.hpp` | Language Server Protocol transport and messages |
| `src/terminal.hpp`, `command_console.hpp` | Integrated shell and task console |
| `src/smoke_tests.cpp` | Startup and feature regression checks |
| `packaging/MyEd.iss` | Windows installer |

Use the module that owns a behavior when adding features. List new C++ translation units explicitly in CMake. Set the release version in the root `CMakeLists.txt`; configuration generates the application and installer version files.

## Build and test

Install a C++20 toolchain, CMake 3.24 or later, and Qt 6.5 or later. The Windows CI workflow pins its Qt version.

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

On Windows, use **Terminal → Open in Windows Terminal** for an external shell in the current project folder. The integrated shell is still available. **Edit → Find / Replace in Workspace** previews literal UTF-8 replacements. Check the files to update and apply the preview. Open files and files modified after preview are skipped.
