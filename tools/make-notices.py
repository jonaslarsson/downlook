"""Writes THIRD_PARTY_NOTICES.txt.

Usage: python -I tools/make-notices.py <mermaid.min.js.map> <mermaid THIRD_PARTY_NOTICES>
Both files come from the mermaid npm package. License texts are fetched from npm.
"""
import io, json, pathlib, re, sys, tarfile, urllib.request

root = pathlib.Path(__file__).resolve().parent.parent
tp = root / "third_party"
map_text = pathlib.Path(sys.argv[1]).read_text("utf-8")
packages = set()
# Search the whole map: some packages are only named inside prebuilt code
for m in re.finditer(r"\.pnpm/((?:@[^+/]+\+)?[a-z0-9._-]+)@([0-9]+[.][0-9]+[.][0-9]+)", map_text):
    packages.add((m[1].replace("+", "/"), m[2]))
# Copied into the packages above by their own builds, so the map does not list them
for name in ["delaunator", "robust-predicates", "hachure-fill", "path-data-parser", "points-on-curve", "points-on-path"]:
    if not any(p == name for p, _ in packages):
        packages.add((name, "latest"))


def get(url):
    with urllib.request.urlopen(url, timeout=60) as r:
        return r.read()


def fetch(name, version):
    info = json.loads(get(f"https://registry.npmjs.org/{name}/{version}"))
    texts, readme = [], ""
    with tarfile.open(fileobj=io.BytesIO(get(info["dist"]["tarball"]))) as tar:
        for f in tar:
            if f.isfile() and f.name.count("/") == 1 and re.match(r"(licen[sc]e|copying|notice)", f.name.split("/")[1], re.I):
                texts.append(tar.extractfile(f).read().decode("utf-8", "replace").replace("\r\n", "\n").strip())
            if f.isfile() and f.name.count("/") == 1 and f.name.lower().endswith("/readme.md"):
                readme = tar.extractfile(f).read().decode("utf-8", "replace").replace(chr(13), "")
    if not texts and "## License" in readme:  # some packages keep the license in the README
        texts.append(readme[readme.index("## License") + 10:].strip())
    lic = info.get("license")
    author = info.get("author")
    author = author.get("name") if isinstance(author, dict) else author
    return info["version"], str(lic), str(author), texts


groups, missing = {}, []
for name, version in sorted(packages):
    v, lic, author, texts = fetch(name, version)
    print(f"{name} {v}: {lic}, {len(texts)} file(s)")
    if not texts:
        missing.append(f"{name} {v} (license: {lic}; author: {author})")
    for t in texts:
        groups.setdefault(t, []).append(f"{name} {v}")


def read(path):
    return path.read_text("utf-8-sig").replace("\r\n", "\n").strip()


line = "=" * 78
out = [
    "THIRD-PARTY NOTICES FOR DOWNLOOK",
    "",
    "Downlook itself is under the MIT license (see LICENSE). It contains the",
    "software listed below. Nothing here limits your rights under those licenses.",
    "",
    "elkjs (part of Mermaid) is used under the Eclipse Public License 2.0 and is not",
    "modified by Downlook. Its source code is available under that license at",
    "https://github.com/kieler/elkjs/tree/0.12.0",
    "The contributors of elkjs disclaim all warranties and liability, as stated in",
    "that license. The author of Downlook does the same for elkjs.",
    "",
    "DOMPurify (part of Mermaid) is used under the Apache License 2.0.",
]


def add(title, text):
    out.extend(["", line, title, line, "", text])


add("Downlook", read(root / "LICENSE"))
add("md4c", read(tp / "md4c/LICENSE.md"))
add("highlight.js", read(tp / "highlightjs/LICENSE"))
add("Temml", read(tp / "temml/LICENSE"))
add("Microsoft WebView2 SDK", read(tp / "webview2/LICENSE.txt"))
add("Microsoft WebView2 SDK: notices", read(tp / "webview2/NOTICE.txt"))
add("Mermaid", read(tp / "mermaid/LICENSE"))
add("Mermaid: notices", read(pathlib.Path(sys.argv[2])))
js = read(tp / "mermaid/mermaid.min.js")
i = js.find("/*! Bundled license information:")
if i >= 0:
    add("Mermaid: bundled license information", js[i:js.find("*/", i) + 2])
for text, names in sorted(groups.items(), key=lambda g: g[1]):
    add("Included in Mermaid: " + ", ".join(names), text)
if missing:
    add("Included in Mermaid: packages that ship without a license file", "\n".join(missing))

(root / "THIRD_PARTY_NOTICES.txt").write_text("\n".join(out) + "\n", "utf-8-sig", newline="\r\n")
print("missing:", missing)
