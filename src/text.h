#pragma once
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// Reading files that are not Markdown: text in any common encoding, JSON, and CSV tables.
namespace text {

inline const uintmax_t kMaxBytes = 4 << 20;  // bigger files are cut, to stay fast

inline std::string Utf8(const wchar_t* w, int n) {
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, w, n, s.data(), (int)s.size(), nullptr, nullptr);
    return s;
}

// Reads a file, or only its start, or its end (for logs) if it is big. Sets cut if so.
inline bool Read(const std::filesystem::path& p, bool end, std::string& out, uintmax_t& size, bool& cut) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    char bom[2] = {};
    in.read(bom, 2);
    const bool utf16 = in.gcount() == 2 && ((bom[0] == '\xFF' && bom[1] == '\xFE') || (bom[0] == '\xFE' && bom[1] == '\xFF'));
    in.clear();
    in.seekg(0, std::ios::end);
    size = (uintmax_t)in.tellg();
    cut = size > kMaxBytes;
    uintmax_t start = cut && end ? size - kMaxBytes : 0;
    if (utf16) start &= ~(uintmax_t)1;  // whole characters
    in.seekg((std::streamoff)start);
    out.resize((size_t)std::min(size - start, kMaxBytes));
    in.read(out.data(), (std::streamsize)out.size());
    out.resize((size_t)in.gcount());
    if (utf16 && start) out.insert(0, bom, 2);
    if (cut && !utf16) {  // whole lines only
        if (start) {
            size_t nl = out.find('\n');
            out.erase(0, nl == std::string::npos ? 0 : nl + 1);
        } else if (size_t nl = out.rfind('\n'); nl != std::string::npos) {
            out.resize(nl + 1);
        }
    }
    return true;
}

// Turns the bytes of a file into UTF-8: from UTF-16, UTF-8 or the Windows code page.
// Returns false if it does not look like text.
inline bool ToUtf8(std::string& s) {
    const bool le = s.starts_with("\xFF\xFE"), be = s.starts_with("\xFE\xFF");
    if (le || be) {
        std::wstring w((s.size() - 2) / 2, 0);
        for (size_t i = 0; i < w.size(); i++) {
            const unsigned char a = s[2 + 2 * i], b = s[3 + 2 * i];
            w[i] = (wchar_t)(le ? a | b << 8 : a << 8 | b);
        }
        s = Utf8(w.data(), (int)w.size());
        return true;
    }
    if (s.starts_with("\xEF\xBB\xBF")) s.erase(0, 3);
    const size_t n = std::min<size_t>(s.size(), 65536);
    size_t control = 0;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = s[i];
        if (c == 0) return false;
        if (c < 32 && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != '\b' && c != 27) control++;
    }
    if (control * 50 > n) return false;
    if (!s.empty() && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0)) {
        std::wstring w(MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), nullptr, 0), 0);
        MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
        s = Utf8(w.data(), (int)w.size());
    }
    return true;
}

// ---------------------------------------------------------------------------
// Big files are read a part at a time, as whole lines.

enum class Encoding { Utf8, Ansi, Utf16LE, Utf16BE };

// Finds the encoding from the start of a file, and where its text starts (after a BOM).
// Returns false if it does not look like text.
inline bool Detect(std::string s, Encoding& encoding, uint64_t& bom) {
    if (s.starts_with("\xFF\xFE") || s.starts_with("\xFE\xFF")) {
        encoding = s[0] == '\xFF' ? Encoding::Utf16LE : Encoding::Utf16BE;
        bom = 2;
        return true;
    }
    bom = s.starts_with("\xEF\xBB\xBF") ? 3 : 0;
    s.erase(0, (size_t)bom);
    // a character may be cut at the end of the sample
    size_t n = s.size();
    for (size_t back = 1; back <= 3 && back <= n; back++) {
        const unsigned char c = s[n - back];
        if ((c & 0xC0) == 0xC0) {  // a lead byte: is its character complete?
            const size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
            if (len > back) s.resize(n - back);
            break;
        }
        if ((c & 0xC0) != 0x80) break;
    }
    std::string check = s;
    if (!ToUtf8(check)) return false;
    encoding = s.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0)
             ? Encoding::Utf8 : Encoding::Ansi;
    return true;
}

inline std::wstring Decode(const std::string& s, Encoding e, bool keepCr = false) {
    std::wstring w;
    if (e == Encoding::Utf16LE || e == Encoding::Utf16BE) {
        w.resize(s.size() / 2);
        for (size_t i = 0; i < w.size(); i++) {
            const unsigned char a = s[2 * i], b = s[2 * i + 1];
            w[i] = (wchar_t)(e == Encoding::Utf16LE ? a | b << 8 : a << 8 | b);
        }
    } else if (!s.empty()) {
        const UINT cp = e == Encoding::Utf8 ? CP_UTF8 : CP_ACP;
        w.resize(MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), nullptr, 0));
        MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    }
    if (keepCr) return w;
    size_t out = 0;  // \r\n becomes \n
    for (size_t i = 0; i < w.size(); i++)
        if (!(w[i] == L'\r' && i + 1 < w.size() && w[i + 1] == L'\n')) w[out++] = w[i];
    w.resize(out);
    return w;
}

struct Chunk { uint64_t start = 0, end = 0, size = 0; std::wstring text; };

// Reads about `want` bytes of whole lines:
//   'a': from the start of the line at offset, 'f': from offset (a line start) forward,
//   'b': the lines just before offset, 'e': the last lines of the file.
inline bool ReadChunk(const std::filesystem::path& p, Encoding e, uint64_t bom, char mode, uint64_t offset, uint64_t want, Chunk& c, bool keepCr = false) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const uint64_t size = (uint64_t)in.tellg();
    const uint64_t unit = e == Encoding::Utf16LE || e == Encoding::Utf16BE ? 2 : 1;
    auto align = [&](uint64_t x) { x = std::clamp(x, std::min(bom, size), size); return bom + (x - std::min(bom, x)) / unit * unit; };
    auto read = [&](uint64_t a, uint64_t b) {
        std::string s((size_t)(b - a), 0);
        in.clear();
        in.seekg((std::streamoff)a);
        in.read(s.data(), (std::streamsize)s.size());
        s.resize((size_t)in.gcount());
        return s;
    };
    auto newline = [&](const std::string& s, size_t i) {
        if (unit == 1) return s[i] == '\n';
        return i + 1 < s.size() && (e == Encoding::Utf16LE ? s[i] == '\n' && s[i + 1] == 0 : s[i] == 0 && s[i + 1] == '\n');
    };
    auto lastNewline = [&](const std::string& s) -> size_t {  // the index just after it, or 0
        for (size_t i = s.size() / unit * unit; i >= unit; i -= unit)
            if (newline(s, i - unit)) return i;
        return 0;
    };
    auto firstNewline = [&](const std::string& s) -> size_t {
        for (size_t i = 0; i + unit <= s.size(); i += unit)
            if (newline(s, i)) return i + unit;
        return 0;
    };
    auto charStart = [&](const std::string& s, size_t i) {  // not inside a UTF-8 character
        if (e == Encoding::Utf8)
            while (i > 0 && i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
        return i;
    };
    if (mode == 'e') {
        mode = 'b';
        offset = size;
    }
    uint64_t a, b;
    std::string s;
    if (mode == 'b') {
        b = align(offset);
        a = align(b > want ? b - want : 0);
        s = read(a, b);
        if (a > bom) {
            size_t skip = firstNewline(s);  // a line that started before
            if (!skip)  // or, in a very long line, a character that did
                while (skip < s.size() && e == Encoding::Utf8 && ((unsigned char)s[skip] & 0xC0) == 0x80) skip++;
            s.erase(0, skip);
            a += skip;
        }
    } else {
        a = align(offset);
        if (mode == 'a' && a > bom) {  // back to the start of its line
            const uint64_t from = align(a > 65536 ? a - 65536 : 0);
            const std::string before = read(from, a);
            if (size_t i = lastNewline(before)) a = from + i;
            else if (from == bom) a = bom;
        }
        b = align(std::min(size, a + want));
        s = read(a, b);
        if (a + s.size() < size) {
            size_t keep = lastNewline(s);
            if (!keep) keep = charStart(s, s.size() / unit * unit);
            s.resize(keep);
        }
        b = a + s.size();
    }
    if (mode == 'b') b = a + s.size();
    c.start = a;
    c.end = b;
    c.size = size;
    c.text = Decode(s, e, keepCr);
    return true;
}

// The number of bytes the first n characters of w took in the file.
inline uint64_t Bytes(const wchar_t* w, size_t n, Encoding e) {
    if (e == Encoding::Utf16LE || e == Encoding::Utf16BE) return 2 * (uint64_t)n;
    return n ? (uint64_t)WideCharToMultiByte(e == Encoding::Utf8 ? CP_UTF8 : CP_ACP, 0, w, (int)n, nullptr, 0, nullptr, nullptr) : 0;
}

inline void Lower(std::wstring& w) {
    if (!w.empty()) LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, w.data(), (int)w.size(), w.data(), (int)w.size(), nullptr, nullptr, 0);
}

// Searches a big file for text, ignoring case, a few MB at a time, so that only that much is in memory.
// Forward: from `from` to the end, then from the start. Backward: from `from` to the start, then from the end.
// Returns the offset of the start of the line with the match, or -1. `wrapped` tells if it went round.
inline int64_t Find(const std::filesystem::path& p, Encoding e, uint64_t bom, bool forward, uint64_t from, std::wstring query,
                    const std::atomic<bool>& stop, const std::function<void(double)>& progress, bool& wrapped) {
    Lower(query);
    wrapped = false;
    if (query.empty()) return -1;
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(p, ec);
    if (ec) return -1;
    const uint64_t first = std::min(bom, size);
    from = std::clamp(from, first, size);
    const uint64_t total = std::max<uint64_t>(1, size - first);
    const uint64_t kPart = 4 << 20;
    uint64_t done = 0;
    // Looks in one part: the first match, or the last one going backward.
    auto look = [&](Chunk& c) -> int64_t {
        Lower(c.text);
        const size_t at = forward ? c.text.find(query) : c.text.rfind(query);
        if (at == std::wstring::npos) return -1;
        const size_t line = at ? c.text.rfind(L'\n', at - 1) : std::wstring::npos;
        const size_t lineStart = line == std::wstring::npos ? 0 : line + 1;
        return (int64_t)(c.start + Bytes(c.text.data(), lineStart, e));
    };
    // Goes through [a, b) a part at a time, in the search direction.
    auto scan = [&](uint64_t a, uint64_t b) -> int64_t {
        uint64_t at = forward ? a : b;
        while (forward ? at < b : at > a) {
            if (stop) return -1;
            Chunk c;
            if (!ReadChunk(p, e, bom, forward ? 'f' : 'b', at, kPart, c, true) || c.end <= c.start) return -1;
            if (const int64_t found = look(c); found >= 0) return found;
            done += c.end - c.start;
            progress(std::min(1.0, (double)done / total));
            at = forward ? c.end : c.start;
        }
        return -1;
    };
    int64_t found = forward ? scan(from, size) : scan(first, from);
    if (found >= 0 || stop) return found;
    wrapped = true;
    return forward ? scan(first, from) : scan(from, size);
}

inline std::wstring Json(const std::wstring& w) {
    std::wstring out = L"\"";
    out.reserve(w.size() + 16);
    for (wchar_t ch : w) {
        if (ch == L'"') out += L"\\\"";
        else if (ch == L'\\') out += L"\\\\";
        else if (ch == L'\n') out += L"\\n";
        else if (ch == L'\t') out += L"\\t";
        else if (ch < 32) {
            wchar_t u[8];
            swprintf_s(u, L"\\u%04x", (unsigned)ch);
            out += u;
        } else out += ch;
    }
    return out + L"\"";
}

// True for JSON written on one or a few very long lines.
inline bool Minified(const std::string& s) {
    size_t longest = 0, start = 0;
    for (size_t i = 0; i <= s.size(); i++)
        if (i == s.size() || s[i] == '\n') {
            longest = std::max(longest, i - start);
            start = i + 1;
        }
    return longest > 300;
}

// Lays out JSON with one value per line.
inline std::string IndentJson(const std::string& s) {
    std::string out;
    int depth = 0;
    auto newline = [&] {
        out += '\n';
        out.append(2 * depth, ' ');
    };
    for (size_t i = 0; i < s.size(); i++) {
        const char c = s[i];
        switch (c) {
        case '"':
            out += c;
            for (i++; i < s.size(); i++) {
                out += s[i];
                if (s[i] == '\\' && i + 1 < s.size()) out += s[++i];
                else if (s[i] == '"') break;
            }
            break;
        case '{':
        case '[': {
            out += c;
            size_t next = s.find_first_not_of(" \t\r\n", i + 1);
            if (next != std::string::npos && (s[next] == '}' || s[next] == ']')) {  // empty
                out += s[next];
                i = next;
            } else {
                depth++;
                newline();
            }
            break;
        }
        case '}':
        case ']':
            depth = std::max(0, depth - 1);
            newline();
            out += c;
            break;
        case ',':
            out += c;
            newline();
            break;
        case ':':
            out += ": ";
            break;
        case ' ': case '\t': case '\r': case '\n':
            break;
        default:
            out += c;
        }
    }
    return out;
}

// The separator of a CSV file: comma, semicolon or tab, whichever the first line has most of.
inline char Separator(const std::string& s) {
    size_t comma = 0, semicolon = 0, tab = 0;
    bool quoted = false;
    for (char c : s) {
        if (c == '"') quoted = !quoted;
        else if (quoted) continue;
        else if (c == '\n') break;
        else if (c == ',') comma++;
        else if (c == ';') semicolon++;
        else if (c == '\t') tab++;
    }
    return tab > comma && tab > semicolon ? '\t' : semicolon > comma ? ';' : ',';
}

inline bool Number(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!isdigit((unsigned char)c) && !strchr("+-.,%eE ", c)) return false;
    return s.find_first_of("0123456789") != std::string::npos;
}

// A CSV or TSV file as an HTML table, with the first row as headings. Sets cut if rows were left out.
template <class EscapeFn>
std::string Table(const std::string& s, char sep, EscapeFn escape, size_t maxRows, bool& cut) {
    std::string out = "<table class=\"mdv-csv\">", cell;
    std::vector<std::string> row;
    size_t rows = 0;
    cut = false;
    auto endRow = [&] {
        if (row.size() == 1 && row[0].empty()) {  // a blank line
            row.clear();
            return;
        }
        const char* tag = rows == 0 ? "th" : "td";
        if (rows == 0) out += "<thead>";
        if (rows == 1) out += "<tbody>";
        out += "<tr>";
        for (auto& c : row)
            out += std::string("<") + tag + (rows && Number(c) ? " class=\"num\">" : ">") + escape(c) + "</" + tag + ">";
        out += "</tr>";
        if (rows == 0) out += "</thead>";
        rows++;
        row.clear();
    };
    bool quoted = false;
    for (size_t i = 0; i < s.size(); i++) {
        const char c = s[i];
        if (quoted) {
            if (c == '"' && i + 1 < s.size() && s[i + 1] == '"') cell += s[++i];
            else if (c == '"') quoted = false;
            else cell += c;
        } else if (c == '"') {
            quoted = true;
        } else if (c == sep) {
            row.push_back(cell);
            cell.clear();
        } else if (c == '\n') {
            if (!cell.empty() && cell.back() == '\r') cell.pop_back();
            row.push_back(cell);
            cell.clear();
            endRow();
            if (rows > maxRows) {
                cut = true;
                break;
            }
        } else {
            cell += c;
        }
    }
    if (!cut && (!cell.empty() || !row.empty())) {
        row.push_back(cell);
        endRow();
    }
    if (rows > 1) out += "</tbody>";
    return out + "</table>";
}

}  // namespace text
