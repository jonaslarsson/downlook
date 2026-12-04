# Other formats

Example files for each format Downlook can show besides Markdown. Click a link to open it here, or Ctrl+click to open it in a new tab. You can also drop any of them onto the window.

## Text

- [notes.txt](notes.txt): plain UTF-8 text
- [utf16.txt](utf16.txt): UTF-16, as Notepad and PowerShell often save it
- [ansi.txt](ansi.txt): the old Windows code page, with å, ä and ö
- [app.log](app.log): a log, which opens at its end. Run `grow-log.ps1` to add a line every second and watch it follow.
- `CHANGES`: a file without an extension. Drop it on the window: it looks like text, so it is shown.
- `binary.dat`: drop it on the window to see the message for files that are not text.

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

## Big files

Run `make-big-files.ps1` to make `big.log` (6 MB) and `big.csv` (100,000 rows) in a `generated` folder here. Downlook shows the end of the log, the start of other big files, and the first 20,000 rows of a table.
