#pragma once
#include <windows.h>
#include <cctype>
#include <set>
#include <string>

// Gives every heading in the HTML an id (GitHub style) and returns the sidebar's links.
namespace toc {

inline std::string StripTags(const std::string& html) {
    std::string out;
    bool tag = false;
    for (char c : html) {
        if (c == '<') tag = true;
        else if (c == '>' && tag) tag = false;
        else if (!tag) out += c;
    }
    return out;
}

inline std::string Slug(std::string text) {
    static const char* entities[][2] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&amp;", "&"}};
    for (auto& e : entities)
        for (size_t p; (p = text.find(e[0])) != std::string::npos;) text.replace(p, strlen(e[0]), e[1][0] == '&' ? "" : e[1]);
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), w.data(), (int)w.size());
    CharLowerBuffW(w.data(), (DWORD)w.size());
    std::wstring s;
    for (wchar_t c : w) {
        if (c == L' ' || c == L'\n') s += L'-';
        else if (c == L'-' || c == L'_' || IsCharAlphaNumericW(c)) s += c;
    }
    std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), (int)out.size(), nullptr, nullptr);
    return out.empty() ? "section" : out;
}

inline std::string Build(std::string& html) {
    std::string out, links;
    std::set<std::string> used;
    int count = 0;
    size_t pos = 0;
    for (;;) {
        size_t lt = html.find('<', pos);
        if (lt == std::string::npos) break;
        if (!html.compare(lt, 4, "<!--")) {
            size_t end = html.find("-->", lt + 4);
            end = end == std::string::npos ? html.size() : end + 3;
            out.append(html, pos, end - pos);
            pos = end;
            continue;
        }
        bool heading = lt + 3 < html.size() && (html[lt + 1] == 'h' || html[lt + 1] == 'H') &&
            html[lt + 2] >= '1' && html[lt + 2] <= '6' && (html[lt + 3] == '>' || isspace((unsigned char)html[lt + 3]));
        size_t gt = heading ? html.find('>', lt) : std::string::npos;
        size_t close = std::string::npos;
        if (gt != std::string::npos) {
            char end[] = {'<', '/', html[lt + 1], html[lt + 2], '>', 0};
            close = html.find(end, gt);
        }
        if (close == std::string::npos) {
            out.append(html, pos, lt + 1 - pos);
            pos = lt + 1;
            continue;
        }
        std::string text = StripTags(html.substr(gt + 1, close - gt - 1));
        std::string attrs = html.substr(lt + 3, gt - lt - 3);
        out.append(html, pos, lt + 3 - pos);
        std::string id;
        size_t own = attrs.find(" id=\"");
        size_t ownEnd = own == std::string::npos ? own : attrs.find('"', own + 5);
        if (ownEnd != std::string::npos) {
            id = attrs.substr(own + 5, ownEnd - own - 5);
        } else {
            std::string base = Slug(text);
            id = base;
            for (int n = 1; used.count(id); n++) id = base + "-" + std::to_string(n);
            out += " id=\"" + id + "\"";
        }
        used.insert(id);
        out.append(html, lt + 3, gt + 1 - lt - 3);
        pos = gt + 1;
        links += std::string("<a class=\"l") + html[lt + 2] + "\" href=\"#" + id + "\">" + text + "</a>";
        count++;
    }
    out.append(html, pos, std::string::npos);
    html = std::move(out);
    return count < 2 ? "" : links;
}

}  // namespace toc
