# Downlook

A small, fast Markdown viewer for Windows. Double-click a `.md` file and read it, as easily as opening a photo.

## Getting started

Downlook is not meant to be started from its exe file. Instead, let Windows Explorer open your `.md` files with it:

1. Put `Downlook.exe` in a folder where it can stay.
2. Start it once and click **Register Downlook** on the page that opens.
3. Windows Settings opens. Choose Downlook for `.md`.

<!-- register buttons -->

Windows does not let a program make itself the default, so step 3 is up to you. Registering only affects your own user account and needs no administrator rights.

From then on, just double-click a `.md` file. Press `Esc` to close it.

## Features

- GitHub-style Markdown: tables, task lists, footnotes and note boxes
- Code colors and copy buttons
- Mermaid diagrams and math, which work offline
- Index sidebar
- Reloads when the file changes
- Follows links between Markdown files
- Light and dark mode
- A single program file

Scripts inside documents and images from the web are blocked.

## Keys

| Key | Action |
|---|---|
| `Esc` | Close |
| `F9` | Show or hide the index |
| `Ctrl` + `F` | Find |
| `Ctrl` + `+` / `-` / `0` | Zoom in / out / reset |
| `Alt` + `Left` / `Right` | Back / forward |
| `Ctrl` + `P` | Print |
| `F1` | Show licenses |

Starting Downlook without a file shows this page.

## Build

Open `Downlook.vcxproj` in Visual Studio 2026 and build the x64 Release version. The libraries are included.

Downlook needs the WebView2 runtime, which is included with Windows 11.

## License

MIT, see [LICENSE](LICENSE). The libraries have their own licenses, see [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
