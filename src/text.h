#pragma once
#include <windows.h>
#include <algorithm>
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
