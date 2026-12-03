---
title: All Markdown elements
author: Test
tags: [sample, test]
---

# All Markdown elements

Each section says what you should see. Sections marked **(not supported yet)** are expected to look wrong for now.

## Contents

- [Headings](#headings)
- [Text styles](#text-styles)
- [Åäö and symbols: C++ & \<tags\>](#åäö-and-symbols-c--tags)
- [Last section](#last-section)

## Headings

### Level 3
#### Level 4
##### Level 5
###### Level 6

Setext heading, level 2
-----------------------

The line above is a level 2 heading written with dashes.

### Same name
### Same name

Both "Same name" links in the index should go to the right place.

### Heading with `code`, *italic* and a [link](https://example.com)

## Text styles

**Bold**, *italic*, ***bold italic***, ~~strikethrough~~, `inline code`, and **bold with `code` inside**.

Also **bold** and _italic_ with underscores: __bold__, _italic_. But snake_case_names stay plain.

Escaped characters: \*not italic\*, \# not a heading, \`not code\`.

Entities: &copy; &rarr; &frac12; &lt;not a tag&gt;

A code span with backticks inside: ``a `tick` b``.

## Line breaks

This line ends with two spaces,  
so this is on a new line.

This line ends with a backslash,\
so this is on a new line too.

These two lines
become one paragraph.

## Åäö and symbols: C++ & \<tags\>

Swedish: å ä ö Å Ä Ö. Other: 日本語, Ελληνικά, русский.

Emoji: 🎉 ✅ ❌ ⚠️ 🚀 👩‍💻

Box drawing: `├── └── │ → ✓ ✗`

## Links

- [Web link](https://example.com)
- [Link with a tooltip](https://example.com "This is a tooltip")
- Bare link: https://example.com
- Angle brackets: <https://example.com>
- Email: <someone@example.com>
- [Reference link][ref]
- [Jump to tables](#tables)
- [Another Markdown file](sample.md)

[ref]: https://example.com

## Images

Local image, a colored rectangle: <img src="dot.png" width="60" height="30" alt="Local image">

Missing image, shows its text instead: ![This is the alt text](does-not-exist.png)

Web image, blocked for now: ![Web image](https://example.com/image.png)

## Lists

- First
- Second
  - Nested
    - Nested deeper
      - Level four
- Third

1. One
2. Two
   1. Two point one
   2. Two point two
3. Three

7. This list starts at seven
8. Eight

- A list item with more inside:

  A second paragraph.

  ```bash
  echo "code in a list"
  ```

  > A quote in a list

### Task list

- [x] Finished
- [ ] Not finished
  - [x] Nested and finished
  - [ ] Nested and not finished

## Quotes

> A simple quote.

> A quote with **bold**, a list, and code:
>
> - Item one
> - Item two
>
> ```python
> print("in a quote")
> ```
>
> > A quote inside a quote.

## Note boxes

> [!NOTE]
> Useful information.

> [!TIP]
> Helpful advice with `code`.

> [!IMPORTANT]
> Key information.

> [!WARNING]
> - A list
> - in a warning

> [!CAUTION]
> Possible bad outcomes.

## Tables

| Left | Center | Right |
|:-----|:------:|------:|
| a | b | 1 |
| **bold** | `code` | 1 000 |
| [link](https://example.com) | ✅ | 22.50 |
| A pipe: \| | line one<br>line two | |

A wide table, should scroll sideways if it does not fit:

| Column one | Column two | Column three | Column four | Column five | Column six | Column seven | Column eight |
|---|---|---|---|---|---|---|---|
| some_long_identifier_name | some_long_identifier_name | some_long_identifier_name | some_long_identifier_name | some_long_identifier_name | some_long_identifier_name | some_long_identifier_name | some_long_identifier_name |

## Code blocks

```cpp
#include <QString>
// A comment
template <typename T>
class Foo : public Base {
public:
    explicit Foo(const QString& name) : m_count{42} {}
};
```

```python
def greet(name: str) -> str:
    """Say hello."""
    return f"Hello, {name}!"
```

```javascript
const add = async (a, b) => a + b; // comment
```

```json
{ "name": "test", "count": 3, "ok": true, "none": null }
```

```yaml
name: build
steps:
  - run: echo "hi"
```

```bash
git status && echo "done" | grep -i done
```

```powershell
Get-ChildItem -Recurse | Where-Object { $_.Length -gt 1MB }
```

```bat
@echo off
set NAME=test
```

```qml
Rectangle { width: 100; color: "red" }
```

```sql
SELECT name, COUNT(*) FROM users WHERE age > 18 GROUP BY name;
```

```html
<div class="box"><!-- comment --><h2>Must not be in the index</h2></div>
```

```css
.box { color: #ff0000; margin: 0 auto; }
```

```csharp
public record Person(string Name, int Age);
```

```rust
fn main() { println!("Hello {}", 1); }
```

```xml
<root><item id="1">text</item></root>
```

```ini
[section]
key = value
```

```diff
- removed line
+ added line
  same line
```

```
No language: no colors.
├── src
│   └── main.cpp
└── README.md
```

```unknownlanguage
An unknown language: no colors.
```

A long line, should scroll sideways:

```
0123456789 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789
```

    A code block made by indenting four spaces.

````markdown
A block that contains another block:

```cpp
int x;
```
````

## HTML

<details>
<summary>Click to open</summary>

Hidden text with **bold**.

</details>

Press <kbd>Ctrl</kbd> + <kbd>C</kbd>. Water is H<sub>2</sub>O. E = mc<sup>2</sup>. <mark>Highlighted</mark>. <u>Underlined</u>.

<p align="center">Centered text</p>

<h3>A heading written in HTML</h3>

<!-- You should not see this comment. <h2>Nor this in the index</h2> -->

<script>document.body.innerHTML = "SCRIPT RAN: this is a bug";</script>

Scripts are blocked, so this page should still be here.

## Horizontal lines

---

***

## Footnotes

A footnote[^1], and another one[^named].

[^1]: The first footnote.
[^named]: A named footnote with `code`.

## Mermaid diagram

```mermaid
flowchart LR
    A[Start] --> B{Choice}
    B -->|Yes| C[Do it]
    B -->|No| D[Skip it]
```

## Math

Inline: $a^2 + b^2 = c^2$

$$
\int_0^1 x^2 \, dx = \frac{1}{3}
$$

Prices must stay plain: it costs $5, or $10 for two. Paths too: $HOME and $PATH.

## Last section

If you came here from the index, this heading should be visible.
