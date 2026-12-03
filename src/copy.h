#pragma once
#include <string>

// Adds a copy button to every code block. The buttons are links that the program
// catches, because page scripts are normally turned off.
namespace copybutton {

inline std::string Add(const std::string& html) {
    static const std::string open = "<pre><code", close = "</code></pre>";
    std::string out;
    size_t pos = 0;
    int n = 0;
    for (;;) {
        size_t start = html.find(open, pos);
        size_t end = start == std::string::npos ? start : html.find(close, start);
        if (end == std::string::npos) break;
        end += close.size();
        out.append(html, pos, start - pos);
        // Diagrams and formulas replace their code block, so they get no button
        bool drawn = !html.compare(start, 35, "<pre><code class=\"language-mermaid\"") ||
                     !html.compare(start, 32, "<pre><code class=\"language-math\"");
        if (drawn) {
            out.append(html, start, end - start);
        } else {
            std::string id = std::to_string(n++);
            out += "<div class=\"mdv-code\" id=\"mdv-code-" + id + "\"><a class=\"mdv-copy\" href=\"/__copy__/" + id +
                   "\" draggable=\"false\">Copy</a>";
            out.append(html, start, end - start);
            out += "</div>";
        }
        pos = end;
    }
    out.append(html, pos, std::string::npos);
    return out;
}

}  // namespace copybutton
