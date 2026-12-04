# Downlook

A small, fast Markdown viewer for Windows. Double-click a `.md` file and read it, as easily as opening a photo.

## Getting started

Downlook is not meant to be started from its exe file. Instead, let Windows Explorer open your `.md` files with it.

Get it from [Releases](https://github.com/jonaslarsson/downlook/releases). There are two versions:

- **Setup:** installs Downlook just for you, or for all users in Program Files. Only the second one needs administrator rights. Includes an uninstaller.
- **Portable:** a zip file. Extract it to a folder where it can stay, and start `Downlook.exe` from there, not from inside the zip.

The files are not digitally signed, so Windows may show a warning the first time. Click **More info > Run anyway** if you trust the download.

Then make it the default:

1. Start Downlook once.
2. Open the settings with the button below, or from the **...** button next to the tabs.
3. Click the button to register Downlook, or to open Windows Settings if it is already registered.
4. Windows Settings opens. Choose Downlook for `.md`.

<!-- settings button -->

Windows does not let a program make itself the default, so step 4 is up to you. The register button only affects your own user account and needs no administrator rights.

From then on, just double-click a `.md` file. Press `Esc` to close it. Files you open while Downlook is running open as tabs in the window you used last, or in new windows if you choose that in the settings.

Downlook can also show other text files (see below). It is offered under **Open with** for them, but does not take them over.

## Features

- GitHub-style Markdown: tables, task lists, footnotes and note boxes
- Code colors and copy buttons
- Mermaid diagrams and math, which work offline
- Index sidebar
- Tabs: drag a tab to move it, out of the window to give it its own window, or onto another Downlook window to join it
- The Markdown source, one key away
- Other text files too:
  - text and logs (`.txt`, `.log`), where a log opens at its end and follows it as it grows
  - data and settings with colors (`.json`, `.yaml`, `.toml`, `.ini`, `.cfg`, `.conf`, `.xml`), with one-line JSON laid out
  - tables from `.csv` and `.tsv` files
  - Mermaid diagrams (`.mmd`, `.mermaid`) and diffs (`.diff`, `.patch`)
  - firmware files (S-records like `.s19` and Intel HEX), shown as bytes with a list of their segments to jump between
  - any other file dropped onto the window: as text if it looks like text, otherwise as a hex dump
- Reloads when the file changes
- Follows links between Markdown files
- Light and dark mode
- A single program file

Scripts inside documents and images from the web are blocked.

## Keys

| Key | Action |
|---|---|
| `Esc` or `Ctrl` + `W` | Close the tab |
| `Ctrl` + `Tab` / `Ctrl` + `Shift` + `Tab` | Next / previous tab |
| `Ctrl` + `1` ... `9` | Go to a tab (`9` is the last one) |
| `Ctrl` + `U` | Show the Markdown source, or the formatted page |
| `F9` | Show or hide the index, or the segments of a firmware file |
| `Ctrl` + `F` | Find |
| `Ctrl` + `+` / `-` / `0` | Zoom in / out / reset |
| `Alt` + `Left` / `Right` | Back / forward |
| `Ctrl` + click | Open a link in a new tab |
| `Ctrl` + `P` | Print |
| `F1` | Show the licenses |

Starting Downlook without a file shows this page.

## Build

Open `Downlook.vcxproj` in Visual Studio 2026 and build the x64 Release version. The libraries are included.

Downlook needs the WebView2 runtime, which is included with Windows 11.

To make the release files, run `tools\make-release.ps1`. It also needs [NSIS](https://nsis.sourceforge.io).

## License

MIT, see [LICENSE](LICENSE). The libraries have their own licenses, see [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
