# Downlook

A small, fast Markdown viewer for Windows. Double-click a `.md` file and read it, as easily as opening a photo.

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
| `F1` | Show licenses |

## Build

Open `Downlook.vcxproj` in Visual Studio 2026 and build the x64 Release version. The libraries are included.

Downlook needs the WebView2 runtime, which is included with Windows 11.

## Set as the default viewer

Right-click a `.md` file, choose **Open with > Choose another app**, select `Downlook.exe` and click **Always**.

## License

MIT, see [LICENSE](LICENSE). The libraries have their own licenses, see [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
