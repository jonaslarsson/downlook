# Other formats

Example files for each format Downlook can show besides Markdown. Click a link to open it here, or Ctrl+click to open it in a new tab. You can also drop any of them onto the window.

## Text

- [notes.txt](notes.txt): plain UTF-8 text
- [utf16.txt](utf16.txt): UTF-16, as Notepad and PowerShell often save it
- [ansi.txt](ansi.txt): the old Windows code page, with å, ä and ö
- [app.log](app.log): a log, which opens at its end. Run `grow-log.ps1` to add a line every second and watch it follow.
- `CHANGES`: a file without an extension. Drop it on the window: it looks like text, so it is shown.
- `binary.dat`: drop it on the window. It is not text, so it is shown as a hex dump.

## Data and settings

- [config.json](config.json) and [minified.json](minified.json): JSON. The second is on one line, and is laid out when shown.
- [settings.yaml](settings.yaml): YAML
- [project.toml](project.toml): TOML
- [app.ini](app.ini) and [server.conf](server.conf): settings files
- [layout.xml](layout.xml): XML

## Tables

- [people.csv](people.csv): commas, with quoted values
- [sales.csv](sales.csv): semicolons, as Excel saves CSV in many European countries
- [measurements.tsv](measurements.tsv): tabs

Press Ctrl+U to see a table as text.

## Diagrams

- [flow.mmd](flow.mmd) and [sequence.mermaid](sequence.mermaid): Mermaid diagrams on their own. Ctrl+U shows the source.

## Changes

- [fix.diff](fix.diff): a diff, with added and removed lines in color

## Firmware

- [firmware.s19](firmware.s19): an S-record file with three segments. The sidebar lists them; click one to jump to it. F9 hides the sidebar, and Ctrl+U shows the records as text.
- [firmware.hex](firmware.hex): the same image as Intel HEX
- [firmware-bad.s19](firmware-bad.s19): one record has a wrong checksum, which the sidebar points out

Ctrl+F finds text, or bytes when you switch the find box from Text to Hex.

## Big files

Run `make-big-files.ps1` to make `big.log` (6 MB), `big.csv` (100,000 rows), `big.bin` (64 MB of bytes) and `big.s19` (16 MB in 40 segments) in a `generated` folder here.

Text files over 1 MB open at once however big they are: Downlook only reads the part you look at, plus a little above and below, and reads more as you scroll. The scroll bar on the right is for the whole file, so dragging it jumps anywhere. Ctrl+Home and Ctrl+End go to the start and the end. Ctrl+F searches the whole file, not only the part that is loaded: Enter and F3 find the next match, Shift+Enter and Shift+F3 the one before. A big log opens at its end and follows it as it grows.

Tables show their first 20,000 rows.
