#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <wrl.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>
namespace Gdiplus { using std::min; using std::max; }  // gdiplus.h needs them, NOMINMAX hides them
#include <gdiplus.h>
#include "WebView2.h"
#include "md4c-html.h"
#include "copy.h"
#include "firmware.h"
#include "install.h"
#include "text.h"
#include "toc.h"

using namespace Microsoft::WRL;
namespace fs = std::filesystem;

static const wchar_t* kHost = L"https://doc.example/";
static const wchar_t* kTogglePage = L"https://doc.example/__toggle_index__";
static const wchar_t* kCopyPage = L"https://doc.example/__copy__/";
static const wchar_t* kReadmePage = L"https://doc.example/__readme__";
static const wchar_t* kSettingsPage = L"https://doc.example/__settings__";
static const wchar_t* kLicensesPage = L"https://doc.example/__licenses__";
static const wchar_t* kRegKey = L"Software\\Downlook";
static const wchar_t* kFrameClass = L"Downlook";
static const wchar_t* kAppClass = L"DownlookApp";
static const ULONG_PTR kOpenFileData = 0x444C4B31;  // WM_COPYDATA from another Downlook process

// Messages to the hidden app window
static const UINT kFolderChanged = WM_APP + 1;
static const UINT kRevealFile = WM_APP + 2;   // lParam: new fs::path
static const UINT kRegister = WM_APP + 3;     // wParam: 1 to register, 0 to remove
static const UINT kAction = WM_APP + 4;       // wParam: Act, lParam: tab id
static const UINT kOpenTab = WM_APP + 5;      // wParam: tab id, lParam: new fs::path, opened next to that tab
static const UINT kOpenDropped = WM_APP + 6;  // wParam: tab id, lParam: new fs::path
// Message to a window
static const UINT kRemoveIfEmpty = WM_APP + 7;
static const UINT kOpenPage = WM_APP + 8;     // wParam: Page, lParam: tab id, opened next to that tab
static const UINT kOpenIn = WM_APP + 9;       // wParam: 1 to open files in new windows, 0 in tabs
static const UINT kMenu = WM_APP + 11;        // wParam: 1 to add "View with Downlook" to the right-click menu, 0 to remove it
static const UINT kFound = WM_APP + 10;       // wParam: tab id, lParam: new std::wstring, a message for bigtext.js

enum class Act { None, Close, Next, Prev, Last, Source, Index, Notices, First = 100 };

struct Frame;

// What a tab shows: a file, or one of the pages built into Downlook.
enum class Page { File, Readme, Settings, Licenses };

// A tab shows one document in its own WebView.
struct Tab {
    int id = 0;
    Frame* frame = nullptr;
    Page page = Page::File;
    fs::path file;        // empty for a built-in page
    bool source = false;  // shows the Markdown source
    bool binary = false;  // the file is not text
    bool follow = false;  // a log that stays scrolled to its end while it grows
    bool big = false;     // a big text file, shown a part at a time by bigtext.js
    text::Encoding encoding = text::Encoding::Utf8;
    uint64_t bom = 0;
    bool finding = false;  // the find box is open, so Esc closes it rather than the tab
    std::shared_ptr<std::atomic<bool>> stopSearch;  // set to stop the search that runs
    std::shared_ptr<const firmware::Data> hex;      // a binary file or a firmware image, shown by hexview.js
    bool creating = false;
    std::string html;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    ~Tab() { if (stopSearch) *stopSearch = true; }
};

// A window with its tabs in the title bar.
struct Frame {
    HWND wnd = nullptr;
    std::vector<Tab*> tabs;
    Tab* active = nullptr;
    UINT dpi = 96, fontDpi = 0;
    HFONT font = nullptr, icons = nullptr;
    int hover = -1;
    bool hoverClose = false;
    bool hoverMenu = false, menuOpen = false;  // the "..." button
    int pressedClose = 0;    // tab id
    Tab* dragTab = nullptr;  // drawn at dragX while it is dragged along the strip
    int dragX = 0;
    int button = 0, pressedButton = 0;  // window buttons: HTMINBUTTON, HTMAXBUTTON or HTCLOSE
    bool activeWindow = true;
};

static std::vector<std::unique_ptr<Tab>> g_tabs;
static std::vector<std::unique_ptr<Frame>> g_frames;
static Frame* g_lastActive;
static HINSTANCE g_inst;
static HWND g_app;
static bool g_dark, g_toc = true, g_quitting;
static bool g_newWindow;  // open files from Explorer in a new window, not a new tab
static int g_nextTab = 1;
static double g_windowMs;
static ComPtr<ICoreWebView2Environment> g_env;
static int g_copiedTab;
static std::wstring g_copied;

static Tab* FindTab(int id) {
    for (auto& t : g_tabs)
        if (t->id == id) return t.get();
    return nullptr;
}

static bool IsFrame(Frame* f) {
    for (auto& p : g_frames)
        if (p.get() == f) return true;
    return false;
}

static HWND OwnerWindow() { return g_lastActive ? g_lastActive->wnd : nullptr; }

static const char* kHead = R"(<head><meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src 'self' data:; style-src 'unsafe-inline'; form-action 'none'; base-uri 'none'">
<style>)";

static double MsSinceProcessStart() {
    FILETIME c, e, k, u, n;
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    GetSystemTimePreciseAsFileTime(&n);
    ULARGE_INTEGER a{{c.dwLowDateTime, c.dwHighDateTime}}, b{{n.dwLowDateTime, n.dwHighDateTime}};
    return (b.QuadPart - a.QuadPart) / 10000.0;
}

static std::string g_stages;
static void Stage(const char* name) { g_stages += std::string(" ") + name + "=" + std::to_string((int)MsSinceProcessStart()); }

static std::string Resource(int id) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    return {(const char*)LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r)};
}

static std::string Escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '&') out += "&amp;";
        else out += c;
    }
    return out;
}

// Removes a "---" block at the top of the file and returns it as HTML.
static std::string TakeFrontMatter(std::string& md) {
    if (md.starts_with("\xEF\xBB\xBF")) md.erase(0, 3);
    if (!md.starts_with("---\n") && !md.starts_with("---\r\n")) return {};
    size_t start = md.find('\n') + 1;
    for (size_t p = start; p < md.size();) {
        size_t eol = std::min(md.find('\n', p), md.size());
        std::string line = md.substr(p, eol - p);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "---" || line == "...") {
            std::string text = Escape(md.substr(start, p - start));
            md.erase(0, std::min(eol + 1, md.size()));
            return "<pre class=\"front-matter\">" + text + "</pre>";
        }
        if (p == start && line.find(':') == std::string::npos) return {};  // a plain divider, not front matter
        p = eol + 1;
    }
    return {};
}

// How a file is shown, from its name. Other files are shown as text, if they look like text.
enum class Kind { Markdown, Diagram, Table, Code, Text, Log, Firmware };
struct FileType { Kind kind = Kind::Text; const char* language = nullptr; };  // a highlight.js language for Code

static bool Known(const fs::path& p, FileType* type = nullptr) {
    static const struct { const wchar_t* ext; FileType type; } types[] = {
        {L".md", {Kind::Markdown}}, {L".markdown", {Kind::Markdown}}, {L".mdown", {Kind::Markdown}}, {L".mkd", {Kind::Markdown}},
        {L".mmd", {Kind::Diagram}}, {L".mermaid", {Kind::Diagram}},
        {L".csv", {Kind::Table}}, {L".tsv", {Kind::Table}},
        {L".json", {Kind::Code, "json"}}, {L".yaml", {Kind::Code, "yaml"}}, {L".yml", {Kind::Code, "yaml"}},
        {L".toml", {Kind::Code, "ini"}}, {L".ini", {Kind::Code, "ini"}}, {L".cfg", {Kind::Code, "ini"}},
        {L".conf", {Kind::Code, "ini"}}, {L".xml", {Kind::Code, "xml"}}, {L".diff", {Kind::Code, "diff"}},
        {L".patch", {Kind::Code, "diff"}}, {L".txt", {Kind::Text}}, {L".log", {Kind::Log}},
        {L".s19", {Kind::Firmware, "srec"}}, {L".s28", {Kind::Firmware, "srec"}}, {L".s37", {Kind::Firmware, "srec"}},
        {L".srec", {Kind::Firmware, "srec"}}, {L".sx", {Kind::Firmware, "srec"}}, {L".mot", {Kind::Firmware, "srec"}},
        {L".hex", {Kind::Firmware, "ihex"}}, {L".ihex", {Kind::Firmware, "ihex"}}, {L".ihx", {Kind::Firmware, "ihex"}},
    };
    for (auto& e : types)
        if (!_wcsicmp(p.extension().c_str(), e.ext)) {
            if (type) *type = e.type;
            return true;
        }
    if (type) *type = {};
    return false;
}

static FileType TypeOf(const fs::path& p) {
    FileType type;
    Known(p, &type);
    return type;
}

static bool IsMarkdown(const fs::path& p) { return TypeOf(p).kind == Kind::Markdown; }

// Files that links in a document may open in Downlook. Any file can be opened from Explorer or dropped.
static bool Viewable(const fs::path& p) { return Known(p); }

static const uintmax_t kBigFile = 1 << 20;  // text files bigger than this are shown a part at a time

static std::string Megabytes(uintmax_t bytes) {
    char s[32];
    snprintf(s, sizeof s, "%.1f MB", bytes / 1048576.0);
    return s;
}

static std::string SizeText(uint64_t bytes) {
    char s[32];
    if (bytes < 1024) snprintf(s, sizeof s, "%llu bytes", (unsigned long long)bytes);
    else if (bytes < (1 << 20)) snprintf(s, sizeof s, "%.1f KB", bytes / 1024.0);
    else snprintf(s, sizeof s, "%.1f MB", bytes / 1048576.0);
    return s;
}

// The text of an S0 record: bytes in the Latin-1 code page.
static std::string Latin1(const std::string& s) {
    std::wstring w;
    for (unsigned char c : s) w += c < 32 ? L' ' : (wchar_t)c;
    return text::Utf8(w.data(), (int)w.size());
}

// The page for the hex view: hexview.js draws the rows, asking Downlook for the bytes it needs.
static void ShowHex(Tab& t, const std::string& head, std::shared_ptr<const firmware::Data> d) {
    t.hex = d;
    std::error_code ec;
    const auto stamp = fs::last_write_time(t.file, ec).time_since_epoch().count();
    const firmware::Image* img = d->image.get();
    std::string info = std::string("{\"firmware\":") + (img ? "true" : "false") + ",\"stamp\":\"" + std::to_string(stamp) + "\",\"segments\":[";
    uint64_t total = 0;
    for (size_t i = 0; i < d->Count(); i++) {
        info += (i ? ",[" : "[") + std::to_string(d->Address(i)) + "," + std::to_string(d->Size(i)) + "]";
        total += d->Size(i);
    }
    info += "]}";
    t.html = head;
    if (img) {  // the segments, in the sidebar like the index of a Markdown file
        int digits = 8;
        if (!img->segments.empty() && img->segments.back().address + img->segments.back().data.size() > 0x100000000ull) digits = 16;
        std::string nav = "<div class=\"mdv-fw-info\">";
        if (!img->header.empty()) nav += "<b>" + Escape(Latin1(img->header)) + "</b>";
        nav += "<span>" + std::to_string(img->segments.size()) + (img->segments.size() == 1 ? " segment, " : " segments, ") + SizeText(total) + "</span>";
        if (!img->start.empty()) nav += "<span>Start address " + Escape(img->start) + "</span>";
        if (!img->problem.empty())
            nav += "<span class=\"mdv-problem\">" + (img->problemLine ? "Line " + std::to_string(img->problemLine) + ": " : std::string()) + Escape(img->problem) + "</span>";
        nav += "</div>";
        for (size_t i = 0; i < img->segments.size(); i++) {
            const auto& s = img->segments[i];
            nav += "<a href=\"#\" data-seg=\"" + std::to_string(i) + "\"><b>Segment " + std::to_string(i + 1) + "</b><small>" +
                   firmware::Hex(s.address, digits) + " &ndash; " + firmware::Hex(s.address + s.data.size() - 1, digits) +
                   "</small><small>" + SizeText(s.data.size()) + "</small></a>";
        }
        t.html += "<a id=\"mdv-toggle\" href=\"/__toggle_index__\" title=\"Show or hide the segments (F9)\">&#9776;</a>"
                  "<nav id=\"mdv-toc\">" + nav + "</nav>";
    }
    t.html += std::string("<main class=\"mdv-hex") + (img ? " mdv-fw" : "") + "\"><div id=\"mdv-hexhead\"></div>"
              "<div id=\"mdv-hexview\" tabindex=\"0\"><div id=\"mdv-rows\"></div><div id=\"mdv-bar\"><div id=\"mdv-thumb\"></div></div></div></main>"
              "<script type=\"application/json\" id=\"mdv-hex-info\">" + info + "</script></body></html>";
}

// An S-record or Intel HEX file, shown as its bytes. Returns false if it is not one, to show it as text.
static bool RenderFirmware(Tab& t, const FileType& type, const std::string& head) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(t.file, ec);
    if (ec || size > (512u << 20)) return false;
    std::ifstream in(t.file, std::ios::binary);
    std::string s((size_t)size, 0);
    in.read(s.data(), (std::streamsize)s.size());
    s.resize((size_t)in.gcount());
    auto img = std::make_shared<firmware::Image>();
    if (!firmware::Parse(s, strcmp(type.language, "srec") ? firmware::Format::IntelHex : firmware::Format::SRecord, *img)) return false;
    auto d = std::make_shared<firmware::Data>();
    d->image = img;
    ShowHex(t, head, d);
    return true;
}

// Shows a file that is not Markdown: as text, highlighted code, a table, or a diagram (returned in md).
// Returns true when t.html is done.
static bool RenderOther(Tab& t, const FileType& type, const std::string& head, std::string& md, bool& ok) {
    uintmax_t size = 0;
    bool cut = false;
    if (type.kind == Kind::Firmware && !t.source && RenderFirmware(t, type, head)) return true;
    std::error_code ec;
    const uintmax_t bytes = fs::file_size(t.file, ec);
    if (!ec && bytes > kBigFile && (type.kind == Kind::Text || type.kind == Kind::Log || type.kind == Kind::Code || type.kind == Kind::Firmware)) {
        // Too big to show at once: only the start is read here, to see if it is text
        std::ifstream in(t.file, std::ios::binary);
        std::string sample(65536, 0);
        in.read(sample.data(), (std::streamsize)sample.size());
        sample.resize((size_t)in.gcount());
        ok = in.gcount() > 0;
        if (!ok) return false;
        if (text::Detect(sample, t.encoding, t.bom)) {
            t.big = true;
            t.html = head + "<main class=\"mdv-big\"" + (type.kind == Kind::Log ? " data-log" : "") +
                     "><pre id=\"mdv-lines\" tabindex=\"0\"></pre><div id=\"mdv-bar\"><div id=\"mdv-thumb\"></div></div></main></body></html>";
            return true;
        }
        md = std::string(1, '\0');  // not text: shown as a binary file below
    }
    if (md.empty()) {
        ok = text::Read(t.file, type.kind == Kind::Log, md, size, cut);
        if (!ok) return false;
    }
    t.binary = !text::ToUtf8(md);
    if (t.binary) {  // shown as a hex dump
        auto d = std::make_shared<firmware::Data>();
        d->file = t.file;
        d->fileSize = fs::file_size(t.file, ec);
        ShowHex(t, head, d);
        return true;
    }
    std::string note;
    if (cut)
        note = "<p class=\"mdv-note\">This file is " + Megabytes(size) + ". Showing the " +
               (type.kind == Kind::Log ? "last " : "first ") + Megabytes(text::kMaxBytes) + ".</p>";
    if (type.kind == Kind::Diagram && !t.source) {
        md = "```mermaid\n" + md + "\n```\n";
        return false;
    }
    if (type.kind == Kind::Table && !t.source) {
        bool rowsCut = false;
        std::string table = text::Table(md, !_wcsicmp(t.file.extension().c_str(), L".tsv") ? '\t' : text::Separator(md),
                                        [](const std::string& s) { return Escape(s); }, 20000, rowsCut);
        if (rowsCut) note += "<p class=\"mdv-note\">Showing the first 20,000 rows.</p>";
        t.html = head + "<main class=\"mdv-wide\">" + note + table + "</main></body></html>";
        return true;
    }
    if (type.kind == Kind::Code) {
        if (!strcmp(type.language, "json") && text::Minified(md)) md = text::IndentJson(md);
        if (md.size() < (1 << 20)) {  // highlighting is too slow for very big files
            t.html = head + "<main class=\"mdv-source\">" + note + "<pre><code class=\"language-" + type.language + "\">" +
                     Escape(md) + "</code></pre></main></body></html>";
            return true;
        }
    }
    t.html = head + "<main class=\"mdv-source\">" + note + "<pre class=\"mdv-text\">" + Escape(md) + "</pre></main></body></html>";
    return true;
}

static std::string SettingsHtml() {
    auto option = [](bool on, const char* href, const char* text) {
        return std::string("<a class=\"mdv-option") + (on ? " on" : "") + "\" href=\"" + href + "\">" + text + "</a>";
    };
    return "<h1>Settings</h1><h2>Markdown files</h2>" + install::Html() +
           "<h2>Opening files</h2><p>Files you open in Explorer while Downlook is running open:</p><p>" +
           option(!g_newWindow, "/__open_in_tab__", "In a new tab, in the Downlook window you used last") +
           option(g_newWindow, "/__open_in_window__", "In a new window") + "</p>"
           "<h2>Right-click menu</h2>" + install::MenuHtml();
}

// Returns false if the file could not be read.
static bool Render(Tab& t) {
    static const std::string head = kHead + Resource(9) + Resource(1) + "</style></head><body>";
    if (t.page == Page::Settings) {
        t.html = head + "<main>" + SettingsHtml() + "</main></body></html>";
        return true;
    }
    if (t.page == Page::Licenses) {
        auto text = [](int id) {
            std::string s = Resource(id);
            if (s.starts_with("\xEF\xBB\xBF")) s.erase(0, 3);
            return "<pre class=\"mdv-text\">" + Escape(s) + "</pre>";
        };
        t.html = head + "<main><h1>Licenses</h1><h2>Downlook</h2>" + text(12) + "<h2>Software that Downlook contains</h2>" +
                 text(10) + "</main></body></html>";
        return true;
    }
    std::string md;
    bool ok = true;
    const FileType type = TypeOf(t.file);
    t.binary = t.big = false;
    t.hex.reset();
    if (t.page == Page::Readme) {
        md = Resource(11);
    } else if (type.kind == Kind::Markdown) {
        std::ifstream in(t.file, std::ios::binary);
        ok = in.is_open();
        md.assign(std::istreambuf_iterator<char>(in), {});
    } else if (RenderOther(t, type, head, md, ok)) {
        return true;
    }
    if (!ok) {
        if (!t.html.empty()) return false;  // keep showing the last good version
        md = "# Could not open the file";
    } else if (t.source) {
        if (md.starts_with("\xEF\xBB\xBF")) md.erase(0, 3);
        t.html = head + "<main class=\"mdv-source\"><pre><code class=\"language-markdown\">" + Escape(md) +
                 "</code></pre></main></body></html>";
        return true;
    }
    std::string body = TakeFrontMatter(md);
    md_html(md.data(), (MD_SIZE)md.size(),
        [](const MD_CHAR* s, MD_SIZE n, void* p) { static_cast<std::string*>(p)->append(s, n); },
        &body, MD_DIALECT_GITHUB | MD_FLAG_LATEXMATHSPANS, MD_HTML_FLAG_SKIP_UTF8_BOM);
    if (t.page == Page::Readme) {
        static const std::string mark = "<!-- settings button -->";
        if (size_t at = body.find(mark); at != std::string::npos)
            body.replace(at, mark.size(), "<p><a class=\"mdv-button\" href=\"/__settings__\">Open settings</a></p>");
    }
    std::string links = toc::Build(body);
    body = copybutton::Add(body);
    t.html = head;
    if (!links.empty())
        t.html += "<a id=\"mdv-toggle\" href=\"/__toggle_index__\" title=\"Show or hide the index (F9)\">&#9776;</a>"
                  "<nav id=\"mdv-toc\">" + links + "</nav>";
    t.html += "<main>" + body + "</main></body></html>";
    return ok;
}

static std::wstring Wide(const std::string& s) {
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}

static void ToggleIndex() {
    g_toc = !g_toc;
    DWORD v = g_toc;
    RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, L"ShowIndex", REG_DWORD, &v, sizeof v);
    for (auto& t : g_tabs)
        if (t->view)
            t->view->ExecuteScript(g_toc ? L"document.documentElement.classList.add('toc')"
                                         : L"document.documentElement.classList.remove('toc')", nullptr);
}

// Runs our own scripts on the page; the Content-Security-Policy blocks scripts in the document itself.
// Page scripting is off completely unless the document has a diagram, since Mermaid needs timers.
static void Enhance(Tab& t) {
    if (t.hex) {
        static const std::wstring js = Wide(Resource(14));
        t.view->ExecuteScript(js.c_str(), nullptr);
        return;
    }
    if (t.big) {
        static const std::wstring js = Wide(Resource(13));
        t.view->ExecuteScript(js.c_str(), nullptr);
        return;
    }
    if (t.html.find("class=\"language-") != std::string::npos) {
        static const std::wstring js = Wide(Resource(2) + "\n" + Resource(3));
        t.view->ExecuteScript(js.c_str(), nullptr);
    }
    if (t.source) return;
    if (t.html.find("<x-equation") != std::string::npos || t.html.find("class=\"language-math\"") != std::string::npos) {
        static const std::wstring js = Wide(Resource(7) + "\n" + Resource(8));
        t.view->ExecuteScript(js.c_str(), nullptr);
    }
    if (t.html.find("class=\"language-mermaid\"") != std::string::npos) {
        static const std::wstring js = Wide(Resource(4) + "\n" + Resource(5));
        t.view->ExecuteScript(js.c_str(), nullptr);
    }
}

static bool SetClipboard(const std::wstring& text) {
    std::wstring s;
    for (wchar_t c : text) {
        if (c == L'\n' && (s.empty() || s.back() != L'\r')) s += L'\r';
        s += c;
    }
    if (s.ends_with(L"\r\n")) s.resize(s.size() - 2);
    if (!OpenClipboard(g_app)) return false;
    bool ok = false;
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        memcpy(GlobalLock(mem), s.c_str(), bytes);
        GlobalUnlock(mem);
        EmptyClipboard();
        ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
        if (!ok) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

static void SetCopyLabel(Tab* t, const std::wstring& id, PCWSTR label) {
    if (t && t->view)
        t->view->ExecuteScript((L"document.querySelector('#mdv-code-" + id + L" > .mdv-copy').textContent='" + label + L"'").c_str(), nullptr);
}

// Copies code block number `id` to the clipboard.
static void CopyCode(Tab* tab, const std::wstring& id) {
    ComPtr<ICoreWebView2_21> v21;
    if (id.empty() || id.find_first_not_of(L"0123456789") != std::wstring::npos || FAILED(tab->view.As(&v21))) return;
    const int tabId = tab->id;
    v21->ExecuteScriptWithResult((L"document.querySelector('#mdv-code-" + id + L" > pre').textContent").c_str(),
        Callback<ICoreWebView2ExecuteScriptWithResultCompletedHandler>([tabId, id](HRESULT hr, ICoreWebView2ExecuteScriptResult* r) -> HRESULT {
            if (FAILED(hr) || !r) return S_OK;
            LPWSTR text = nullptr;
            BOOL isString = FALSE;
            if (FAILED(r->TryGetResultAsString(&text, &isString))) return S_OK;
            if (isString) {
                if (g_copiedTab) SetCopyLabel(FindTab(g_copiedTab), g_copied, L"Copy");
                g_copiedTab = tabId;
                g_copied = id;
                SetCopyLabel(FindTab(tabId), id, SetClipboard(text) ? L"Copied" : L"Failed");
                SetTimer(g_app, 2, 1500, nullptr);
            }
            CoTaskMemFree(text);
            return S_OK;
        }).Get());
}

// Answers bigtext.js with a part of the file.
static void SendPart(Tab& t, char mode, uint64_t offset, uint64_t bytes) {
    text::Chunk c;
    if (!t.view || !text::ReadChunk(t.file, t.encoding, t.bom, mode, offset, std::min<uint64_t>(bytes, 4 << 20), c)) return;
    std::wstring json = L"{\"mode\":\"" + std::wstring(1, (wchar_t)mode) + L"\",\"start\":" + std::to_wstring(c.start) +
                        L",\"end\":" + std::to_wstring(c.end) + L",\"size\":" + std::to_wstring(c.size) + L",\"text\":" + text::Json(c.text) + L"}";
    t.view->PostWebMessageAsJson(json.c_str());
}

// Searches the whole file on another thread; bigtext.js gets the progress and the line with the match.
static void StartSearch(Tab& t, int search, bool forward, uint64_t from, const std::wstring& query) {
    if (t.stopSearch) *t.stopSearch = true;
    t.stopSearch = std::make_shared<std::atomic<bool>>(false);
    std::thread([id = t.id, search, forward, from, query, file = t.file, e = t.encoding, bom = t.bom, stop = t.stopSearch] {
        auto post = [&](const std::wstring& json) {
            if (!*stop) PostMessageW(g_app, kFound, id, (LPARAM)new std::wstring(json));
        };
        const std::wstring head = L"{\"id\":" + std::to_wstring(search) + L",";
        ULONGLONG last = GetTickCount64();
        bool wrapped = false;
        const int64_t at = text::Find(file, e, bom, forward, from, query, *stop, [&](double part) {
            if (GetTickCount64() - last < 150) return;
            last = GetTickCount64();
            post(head + L"\"mode\":\"searching\",\"part\":" + std::to_wstring(part) + L"}");
        }, wrapped);
        if (at >= 0) post(head + L"\"mode\":\"found\",\"at\":" + std::to_wstring(at) + L",\"wrapped\":" + (wrapped ? L"true" : L"false") + L"}");
        else post(head + L"\"mode\":\"none\"}");
    }).detach();
}

// Answers hexview.js with bytes, as hex digits.
static void SendBytes(Tab& t, size_t segment, uint64_t offset, uint64_t length) {
    std::string bytes;
    if (!t.view || !t.hex || !t.hex->Read(segment, offset, std::min<uint64_t>(length, 1 << 20), bytes)) return;
    static const wchar_t digits[] = L"0123456789ABCDEF";
    std::wstring json = L"{\"mode\":\"bytes\",\"segment\":" + std::to_wstring(segment) + L",\"offset\":" + std::to_wstring(offset) + L",\"hex\":\"";
    json.reserve(json.size() + bytes.size() * 2 + 2);
    for (unsigned char c : bytes) {
        json += digits[c >> 4];
        json += digits[c & 15];
    }
    t.view->PostWebMessageAsJson((json + L"\"}").c_str());
}

// Searches the bytes of the hex view on another thread, for text or for hex bytes.
static void StartHexSearch(Tab& t, int search, bool forward, size_t segment, uint64_t offset, bool hexBytes, const std::wstring& query) {
    if (t.stopSearch) *t.stopSearch = true;
    t.stopSearch = std::make_shared<std::atomic<bool>>(false);
    std::string needle;
    if (hexBytes) {
        std::string digits;
        for (wchar_t c : query)
            if (iswxdigit(c)) digits += (char)c;
        if (!firmware::Bytes(digits.data(), digits.size(), needle)) needle.clear();
    } else {
        needle = text::Utf8(query.data(), (int)query.size());
    }
    std::thread([id = t.id, search, forward, segment, offset, hexBytes, needle, d = t.hex, stop = t.stopSearch] {
        auto post = [&](const std::wstring& json) {
            if (!*stop) PostMessageW(g_app, kFound, id, (LPARAM)new std::wstring(json));
        };
        const std::wstring head = L"{\"id\":" + std::to_wstring(search) + L",";
        ULONGLONG last = GetTickCount64();
        size_t foundSegment = 0;
        uint64_t foundOffset = 0;
        bool wrapped = false;
        const bool found = d && firmware::Find(*d, forward, segment, offset, needle, !hexBytes, *stop, [&](double part) {
            if (GetTickCount64() - last < 150) return;
            last = GetTickCount64();
            post(head + L"\"mode\":\"searching\",\"part\":" + std::to_wstring(part) + L"}");
        }, foundSegment, foundOffset, wrapped);
        if (found)
            post(head + L"\"mode\":\"found\",\"segment\":" + std::to_wstring(foundSegment) + L",\"offset\":" + std::to_wstring(foundOffset) +
                 L",\"length\":" + std::to_wstring(needle.size()) + L",\"wrapped\":" + (wrapped ? L"true" : L"false") + L"}");
        else post(head + L"\"mode\":\"none\"}");
    }).detach();
}

static void SendChanged(Tab& t) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(t.file, ec);
    if (!ec && t.view) t.view->PostWebMessageAsJson((L"{\"mode\":\"changed\",\"size\":" + std::to_wstring(size) + L"}").c_str());
}

static void UpdateScriptSetting(Tab& t) {
    ComPtr<ICoreWebView2Settings> settings;
    if (t.view && SUCCEEDED(t.view->get_Settings(&settings)))
        settings->put_IsScriptEnabled(t.big || t.hex || (!t.source && t.html.find("class=\"language-mermaid\"") != std::string::npos));
}

static void RefreshPage(Page page) {
    for (auto& t : g_tabs)
        if (t->page == page && t->view) {
            Render(*t);
            t->view->Reload();
        }
}

static void ChangeRegistration(bool add) {
    if (!add) {
        install::Unregister(HKEY_CURRENT_USER);
    } else if (!install::ForAllUsers() && !install::Register(HKEY_CURRENT_USER)) {
        MessageBoxW(OwnerWindow(), L"Downlook could not be registered.", L"Downlook", MB_ICONERROR);
    } else if (!GetEnvironmentVariableW(L"MDV_BENCH", nullptr, 0)) {
        ShellExecuteW(OwnerWindow(), L"open", install::ForAllUsers() ? L"ms-settings:defaultapps?registeredAppMachine=Downlook"
                                                                     : L"ms-settings:defaultapps?registeredAppUser=Downlook", nullptr, nullptr, SW_SHOWNORMAL);
    }
    RefreshPage(Page::Settings);
}

static void ChangeMenu(bool add) {
    if (!add) install::RemoveMenu();
    else if (!install::AddMenu()) MessageBoxW(OwnerWindow(), L"Downlook could not be added to the menu.", L"Downlook", MB_ICONERROR);
    RefreshPage(Page::Settings);
}

static void SetOpenIn(bool newWindow) {
    g_newWindow = newWindow;
    DWORD v = newWindow;
    RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, L"NewWindow", REG_DWORD, &v, sizeof v);
    RefreshPage(Page::Settings);
}

static void SavePlacement(Frame* f) {
    WINDOWPLACEMENT p{sizeof p};
    if (GetWindowPlacement(f->wnd, &p))
        RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, L"Window", REG_BINARY, &p, sizeof p);
}

// Shows the window where it was last time, or a bit lower if another viewer is already there.
static void ShowPlaced(Frame* f, int show) {
    WINDOWPLACEMENT p{};
    DWORD size = sizeof p;
    if (RegGetValueW(HKEY_CURRENT_USER, kRegKey, L"Window", RRF_RT_REG_BINARY, nullptr, &p, &size) || size != sizeof p ||
        p.length != sizeof p || p.rcNormalPosition.right - p.rcNormalPosition.left < 200 ||
        p.rcNormalPosition.bottom - p.rcNormalPosition.top < 150 || !MonitorFromRect(&p.rcNormalPosition, MONITOR_DEFAULTTONULL)) {
        ShowWindow(f->wnd, show);
        return;
    }
    for (bool moved = true; moved;) {
        moved = false;
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, kFrameClass, nullptr));) {
            WINDOWPLACEMENT o{sizeof o};
            if (w == f->wnd || !IsWindowVisible(w) || !GetWindowPlacement(w, &o)) continue;
            if (o.rcNormalPosition.left == p.rcNormalPosition.left && o.rcNormalPosition.top == p.rcNormalPosition.top) {
                int d = MulDiv(30, GetDpiForWindow(f->wnd), 96);
                RECT r = p.rcNormalPosition;
                OffsetRect(&r, d, d);
                if (!MonitorFromPoint({r.left + d, r.top + d}, MONITOR_DEFAULTTONULL)) break;
                p.rcNormalPosition = r;
                moved = true;
            }
        }
    }
    bool maximized = p.showCmd == SW_SHOWMAXIMIZED || (p.flags & WPF_RESTORETOMAXIMIZED && p.showCmd == SW_SHOWMINIMIZED);
    p.flags = 0;
    p.showCmd = show != SW_SHOWNORMAL && show != SW_SHOWDEFAULT && show != SW_SHOW ? show
              : maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    SetWindowPlacement(f->wnd, &p);
}

// Tells the app whenever something in a document's folder changes.
static DWORD WINAPI WatchFolder(void* folder) {
    HANDLE h = FindFirstChangeNotificationW(((fs::path*)folder)->c_str(), FALSE,
        FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE);
    if (h == INVALID_HANDLE_VALUE) return 1;
    while (WaitForSingleObject(h, INFINITE) == WAIT_OBJECT_0) {
        PostMessageW(g_app, kFolderChanged, 0, 0);
        if (!FindNextChangeNotification(h)) break;
    }
    return 0;
}

static bool DarkMode() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return !light;
}

static void Fail(HRESULT hr) {
    wchar_t msg[96];
    swprintf_s(msg, L"WebView2 could not start (0x%08X).", (unsigned)hr);
    MessageBoxW(OwnerWindow(), msg, L"Downlook", MB_ICONERROR);
    std::vector<HWND> windows;
    for (auto& f : g_frames) windows.push_back(f->wnd);
    for (HWND w : windows) DestroyWindow(w);
}

static void OpenExternal(PCWSTR uri) {
    if (!_wcsnicmp(uri, L"https://", 8) || !_wcsnicmp(uri, L"http://", 7) || !_wcsnicmp(uri, L"mailto:", 7))
        ShellExecuteW(OwnerWindow(), L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
}

// Page URLs mirror file paths: C:\a\b.md is https://doc.example/C:/a/b.md,
// and \\server\share\b.md is https://doc.example/unc/server/share/b.md.
static std::wstring FileUrl(const fs::path& file) {
    std::wstring g = file.generic_wstring();
    if (g.starts_with(L"//")) g = L"unc/" + g.substr(2);
    std::string utf8(WideCharToMultiByte(CP_UTF8, 0, g.data(), (int)g.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, g.data(), (int)g.size(), utf8.data(), (int)utf8.size(), nullptr, nullptr);
    std::wstring url = kHost;
    for (unsigned char c : utf8) {
        if (c < 128 && (isalnum(c) || strchr("/:-_.~", c))) url += (wchar_t)c;
        else { wchar_t hex[4]; swprintf_s(hex, L"%%%02X", c); url += hex; }
    }
    return url;
}

// Network paths are only allowed on the document's own share, so that a document
// cannot make Windows contact (and sign in to) some other server.
static bool Reachable(const fs::path& p, const fs::path& doc) {
    if (!p.native().starts_with(L"\\\\")) return true;
    auto share = [](const fs::path& f) { return f.root_name() / *f.relative_path().begin(); };
    return !p.relative_path().empty() && !doc.relative_path().empty() && !_wcsicmp(share(p).c_str(), share(doc).c_str());
}

// The reverse of FileUrl; empty if the URL is not an allowed file. `doc` is the document showing it.
static fs::path LocalFile(const std::wstring& uri, const fs::path& doc) {
    const size_t host = wcslen(kHost);
    if (_wcsnicmp(uri.c_str(), kHost, host)) return {};
    std::string utf8;
    size_t end = std::min(uri.size(), uri.find_first_of(L"?#"));
    for (size_t i = host; i < end; i++) {
        if (uri[i] == L'%' && i + 2 < end && iswxdigit(uri[i + 1]) && iswxdigit(uri[i + 2])) {
            utf8 += (char)wcstol(uri.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else {
            utf8 += (char)uri[i];
        }
    }
    std::wstring s = Wide(utf8);
    bool unc = s.starts_with(L"unc/");
    if (unc) s = L"//" + s.substr(4);
    else if (s.size() < 3 || !iswalpha(s[0]) || s[1] != L':' || s[2] != L'/') return {};
    if (s.find(L'\0') != std::wstring::npos || s.find(L':', 2) != std::wstring::npos) return {};
    fs::path p = fs::path(s).lexically_normal().make_preferred();
    if (unc && !Reachable(p, doc)) return {};
    return p;
}

// A file dragged onto the page from Explorer, as a new fs::path; null if not allowed.
static fs::path* DroppedFile(PCWSTR uri, const fs::path& doc) {
    wchar_t buf[4096];
    DWORD n = ARRAYSIZE(buf);
    if (FAILED(PathCreateFromUrlW(uri, buf, &n, 0))) return nullptr;
    fs::path p = fs::path(buf).lexically_normal();
    std::error_code ec;
    if (p.native().find(L':', 2) != std::wstring::npos || !Reachable(p, doc) || !fs::is_regular_file(p, ec))
        return nullptr;
    return new fs::path(p);
}

// Handles a click on a link to a file that the viewer does not show itself.
// The file is shown in Explorer and never run, since it could be a program.
static void RevealFile(const fs::path& p) {
    if (PIDLIST_ABSOLUTE id = ILCreateFromPathW(p.c_str())) {
        SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
        ILFree(id);
    } else {
        MessageBoxW(OwnerWindow(), (L"File not found:\n" + p.wstring()).c_str(), L"Downlook", MB_ICONINFORMATION);
    }
}

// ---------------------------------------------------------------------------
// Tab strip, drawn in the title bar. The tab shape is the one from tab.svg: a body with rounded
// top corners and curves at the bottom that flow into the page, 34 pixels high at 100%.

struct Colors { COLORREF strip, hover, tab, text, dimText, separator, buttonHover, buttonPressed; };

static Colors Palette(bool activeWindow) {
    if (g_dark) return {activeWindow ? RGB(43, 43, 46) : RGB(36, 36, 38), RGB(56, 56, 60), RGB(30, 30, 30), RGB(232, 234, 237),
                        RGB(128, 130, 134), RGB(88, 90, 94), RGB(62, 62, 66), RGB(76, 76, 80)};
    return {activeWindow ? RGB(223, 225, 229) : RGB(232, 234, 237), RGB(235, 236, 238), RGB(255, 255, 255), RGB(60, 64, 67),
            RGB(140, 143, 147), RGB(139, 142, 146), RGB(208, 210, 214), RGB(194, 196, 200)};
}

static Gdiplus::Color Argb(COLORREF c, BYTE a = 255) { return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

static int S(const Frame* f, int v) { return MulDiv(v, f->dpi, 96); }
static int TopMargin(const Frame* f) { return IsZoomed(f->wnd) ? 0 : S(f, 8); }  // room to grab the window above the tabs
static int TabHeight(const Frame* f) { return S(f, 34); }
static int StripHeight(const Frame* f) { return TopMargin(f) + TabHeight(f); }
static int TabLeft(const Frame* f) { return S(f, 8); }
static int Overlap(const Frame* f) { return S(f, 17); }  // neighbouring tabs share their curves
static int ButtonWidth(const Frame* f) { return S(f, 46); }
static int ButtonHeight(const Frame* f) { return StripHeight(f); }  // down to the page, like Windows Terminal

static int ClientWidth(const Frame* f) {
    RECT r;
    GetClientRect(f->wnd, &r);
    return r.right;
}

// Where the tabs must end: before the "..." button and the window buttons, leaving room to grab the window.
static int TabsRight(const Frame* f) { return ClientWidth(f) - 3 * ButtonWidth(f) - S(f, 72); }

static int TabWidth(const Frame* f) {
    const int n = std::max(1, (int)f->tabs.size());
    const int w = (TabsRight(f) - TabLeft(f) + (n - 1) * Overlap(f)) / n;
    return std::max(S(f, 32), std::min(S(f, 240), w));
}

static int TabStep(const Frame* f) { return TabWidth(f) - Overlap(f); }

static RECT TabRect(const Frame* f, int i) {
    const int x = TabLeft(f) + i * TabStep(f);
    return {x, TopMargin(f), x + TabWidth(f), StripHeight(f)};
}

// The "..." button, right after the last tab.
static RECT MenuRect(const Frame* f) {
    const int n = (int)f->tabs.size();
    const int x = n ? TabRect(f, n - 1).right - S(f, 1) : TabLeft(f) + S(f, 16), y = TopMargin(f) + S(f, 3);
    return {x, y, x + S(f, 28), y + S(f, 28)};
}

static bool ShowsClose(const Frame* f, bool active) {
    const int center = TabWidth(f) - S(f, 16);
    return center >= S(f, 84) || (active && center >= S(f, 32));
}

static RECT CloseRect(const Frame* f, RECT tab) {
    const int s = S(f, 16), x = tab.right - S(f, 16) - s, y = tab.top + (TabHeight(f) - s) / 2;
    return {x, y, x + s, y + s};
}

static std::wstring Title(const Tab* t) {
    switch (t->page) {
    case Page::Readme: return L"Downlook";
    case Page::Settings: return L"Settings";
    case Page::Licenses: return L"Licenses";
    default: return t->file.filename().wstring();
    }
}

// Markdown, diagrams, tables and firmware files have a formatted view and a source view.
static bool HasSource(const Tab* t) {
    const Kind k = TypeOf(t->file).kind;
    return t->page == Page::File && !t->binary && (k == Kind::Markdown || k == Kind::Diagram || k == Kind::Table || k == Kind::Firmware);
}

static void InvalidateStrip(Frame* f) {
    RECT r{0, 0, 32767, StripHeight(f)};
    InvalidateRect(f->wnd, &r, FALSE);
}

static void Fill(HDC dc, RECT r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

// Segoe Fluent Icons on Windows 11, Segoe MDL2 Assets on Windows 10.
static const wchar_t* IconFont() {
    static const wchar_t* name = [] {
        LOGFONTW lf{};
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(lf.lfFaceName, L"Segoe Fluent Icons");
        bool found = false;
        HDC dc = GetDC(nullptr);
        EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM l) -> int {
            *(bool*)l = true;
            return 0;
        }, (LPARAM)&found, 0);
        ReleaseDC(nullptr, dc);
        return found ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    }();
    return name;
}

static void EnsureFonts(Frame* f) {
    if (f->fontDpi == f->dpi) return;
    if (f->font) DeleteObject(f->font);
    if (f->icons) DeleteObject(f->icons);
    f->font = CreateFontW(-MulDiv(9, f->dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    f->icons = CreateFontW(-S(f, 10), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, IconFont());
    f->fontDpi = f->dpi;
}

static void TabShape(Gdiplus::GraphicsPath& p, RECT r, double u) {
    using Gdiplus::REAL;
    auto k = [u](double v) { return (REAL)(v * u); };
    const REAL L = (REAL)r.left, R = (REAL)r.right, T = (REAL)r.top, B = T + k(34);
    p.AddBezier(L, B, L + k(4.432), B, L + k(8), B - k(3.568), L + k(8), B - k(8));
    p.AddLine(L + k(8), B - k(8), L + k(8), T + k(8));
    p.AddBezier(L + k(8), T + k(8), L + k(8), T + k(3.568), L + k(11.568), T, L + k(16), T);
    p.AddLine(L + k(16), T, R - k(16), T);
    p.AddBezier(R - k(16), T, R - k(11.568), T, R - k(8), T + k(3.568), R - k(8), T + k(8));
    p.AddLine(R - k(8), T + k(8), R - k(8), B - k(8));
    p.AddBezier(R - k(8), B - k(8), R - k(8), B - k(3.568), R - k(4.432), B, R, B);
    p.AddLine(R, B, R, B + k(2));  // down into the page
    p.AddLine(R, B + k(2), L, B + k(2));
    p.CloseFigure();
}

static void DrawTab(Gdiplus::Graphics& g, HDC dc, Frame* f, const Tab* t, RECT r, bool active, bool hover, bool hoverClose) {
    const Colors c = Palette(f->activeWindow);
    const double u = f->dpi / 96.0;
    const COLORREF bg = active ? c.tab : hover ? c.hover : c.strip;
    if (active || hover) {
        Gdiplus::GraphicsPath p;
        TabShape(p, r, u);
        Gdiplus::SolidBrush b(Argb(bg));
        g.FillPath(&b, &p);
    }
    const bool close = ShowsClose(f, active);
    const RECT x = CloseRect(f, r);
    const int center = r.right - r.left - S(f, 16);
    const int left = r.left + S(f, 8) + (center >= S(f, 84) ? S(f, 12) : S(f, 8));
    const int right = close ? x.left - S(f, 4) : r.right - S(f, 16);
    if (right > left) {
        g.Flush(Gdiplus::FlushIntentionSync);
        std::wstring title = Title(t);
        RECT tr{left, r.top, right, r.top + TabHeight(f)};
        SelectObject(dc, f->font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, c.text);
        DrawTextW(dc, title.c_str(), -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        SIZE size{};
        GetTextExtentPoint32W(dc, title.c_str(), (int)title.size(), &size);
        if (size.cx > right - left) {  // fade out the end of a long name
            const int fw = std::min(S(f, 12), right - left);
            Gdiplus::LinearGradientBrush fade(Gdiplus::RectF((Gdiplus::REAL)(right - fw - 1), (Gdiplus::REAL)tr.top, (Gdiplus::REAL)fw + 2, (Gdiplus::REAL)(tr.bottom - tr.top)),
                                              Argb(bg, 0), Argb(bg), Gdiplus::LinearGradientModeHorizontal);
            g.FillRectangle(&fade, right - fw, (int)tr.top, fw, (int)(tr.bottom - tr.top));
        }
    }
    if (close) {
        if (hoverClose) {
            Gdiplus::SolidBrush b(Argb(c.text, f->pressedClose == t->id ? 64 : 38));
            g.FillEllipse(&b, (int)x.left, (int)x.top, (int)(x.right - x.left), (int)(x.bottom - x.top));
        }
        Gdiplus::Pen pen(Argb(c.text), (Gdiplus::REAL)(1.5 * u));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        const Gdiplus::REAL a = (Gdiplus::REAL)(4.75 * u), b = (Gdiplus::REAL)(11.25 * u), X = (Gdiplus::REAL)x.left, Y = (Gdiplus::REAL)x.top;
        g.DrawLine(&pen, X + a, Y + a, X + b, Y + b);
        g.DrawLine(&pen, X + b, Y + a, X + a, Y + b);
    }
}

static RECT ButtonRect(const Frame* f, int i) {  // 0 minimize, 1 maximize, 2 close
    const int w = ButtonWidth(f), right = ClientWidth(f) - (2 - i) * w;
    return {right - w, 0, right, ButtonHeight(f)};
}

static const int kButtons[3] = {HTMINBUTTON, HTMAXBUTTON, HTCLOSE};

static int ButtonAt(const Frame* f, POINT p) {
    for (int i = 0; i < 3; i++) {
        RECT r = ButtonRect(f, i);
        if (PtInRect(&r, p)) return kButtons[i];
    }
    return 0;
}

static void PaintStrip(Frame* f, HDC target) {
    const int cw = ClientWidth(f), sh = StripHeight(f);
    if (cw <= 0) return;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, cw, sh);
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    HGDIOBJ oldFont = GetCurrentObject(dc, OBJ_FONT);
    const Colors c = Palette(f->activeWindow);
    EnsureFonts(f);
    Fill(dc, {0, 0, cw, sh}, c.strip);
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        const int n = (int)f->tabs.size();
        auto lit = [f](int i) { Tab* t = f->tabs[i]; return t == f->active || t == f->dragTab || (i == f->hover && !f->dragTab); };
        // Separators between tabs that are not highlighted
        for (int i = 0; i + 1 < n; i++)
            if (!lit(i) && !lit(i + 1)) {
                RECT r = TabRect(f, i + 1);
                const int y = r.top + MulDiv(15, f->dpi, 192);
                Fill(dc, {r.left + S(f, 8), y, r.left + S(f, 8) + std::max(1, S(f, 1)), y + S(f, 20)}, c.separator);
            }
        int hover = -1, active = -1;
        for (int i = 0; i < n; i++) {
            Tab* t = f->tabs[i];
            if (t == f->dragTab) continue;
            if (t == f->active) active = i;
            else if (i == f->hover && !f->dragTab) hover = i;
            else DrawTab(g, dc, f, t, TabRect(f, i), false, false, false);
        }
        if (hover >= 0) DrawTab(g, dc, f, f->tabs[hover], TabRect(f, hover), false, true, f->hoverClose);
        if (active >= 0) DrawTab(g, dc, f, f->tabs[active], TabRect(f, active), true, false, active == f->hover && f->hoverClose);
        if (f->dragTab) {
            RECT r = TabRect(f, 0);
            OffsetRect(&r, f->dragX - r.left, 0);
            DrawTab(g, dc, f, f->dragTab, r, f->dragTab == f->active, false, false);
        }
        g.Flush(Gdiplus::FlushIntentionSync);
    }
    {  // the "..." button: three dots from tab_dotdotdot.svg
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        const RECT m = MenuRect(f);
        const double u = f->dpi / 96.0;
        if (f->hoverMenu || f->menuOpen) {
            Gdiplus::SolidBrush b(Argb(c.text, f->menuOpen ? 64 : 38));
            g.FillEllipse(&b, (int)m.left, (int)m.top, (int)(m.right - m.left), (int)(m.bottom - m.top));
        }
        Gdiplus::SolidBrush dot(Argb(c.text));
        for (double y : {9.0, 14.0, 19.0})
            g.FillEllipse(&dot, (Gdiplus::REAL)(m.left + 12.5 * u), (Gdiplus::REAL)(m.top + (y - 1.5) * u), (Gdiplus::REAL)(3 * u), (Gdiplus::REAL)(3 * u));
    }
    // Window buttons
    SelectObject(dc, f->icons);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < 3; i++) {
        RECT r = ButtonRect(f, i);
        const bool hot = f->button == kButtons[i], down = hot && f->pressedButton == kButtons[i], close = i == 2;
        if (hot) Fill(dc, r, close ? (down ? RGB(200, 64, 52) : RGB(196, 43, 28)) : down ? c.buttonPressed : c.buttonHover);
        SetTextColor(dc, close && hot ? RGB(255, 255, 255) : f->activeWindow ? c.text : c.dimText);
        const wchar_t* glyph = i == 0 ? L"\xE921" : i == 2 ? L"\xE8BB" : IsZoomed(f->wnd) ? L"\xE923" : L"\xE922";
        DrawTextW(dc, glyph, 1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    }
    BitBlt(target, 0, 0, cw, sh, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

struct Hit { int index = -1; bool close = false, menu = false; };

static Hit HitTest(const Frame* f, POINT p) {
    RECT m = MenuRect(f);
    if (!f->dragTab && PtInRect(&m, p)) return {-1, false, true};
    if (p.y < TopMargin(f) || p.y >= StripHeight(f)) return {};
    const int n = (int)f->tabs.size();
    // The active tab is drawn on top, so it wins where tabs overlap
    int found = -1;
    for (int i = 0; i < n; i++) {
        RECT r = TabRect(f, i);
        if (p.x >= r.left + S(f, 8) && p.x < r.right - S(f, 8) && (found < 0 || f->tabs[i] == f->active)) found = i;
    }
    if (found < 0) return {};
    const bool active = f->tabs[found] == f->active;
    RECT x = CloseRect(f, TabRect(f, found));
    InflateRect(&x, S(f, 2), S(f, 2));
    return {found, ShowsClose(f, active) && PtInRect(&x, p) != 0};
}

// ---------------------------------------------------------------------------
// Tabs and windows

static void Layout(Frame* f) {
    RECT r;
    GetClientRect(f->wnd, &r);
    r.top = std::min<LONG>(StripHeight(f), r.bottom);
    if (f->active && f->active->controller) {  // show the new one before hiding the old one
        f->active->controller->put_Bounds(r);
        f->active->controller->put_IsVisible(TRUE);
    }
    for (Tab* t : f->tabs)
        if (t != f->active && t->controller) {
            t->controller->put_Bounds(r);
            t->controller->put_IsVisible(FALSE);
        }
}

static void Activate(Frame* f, Tab* t) {
    if (!t) return;
    f->active = t;
    Layout(f);
    SetWindowTextW(f->wnd, Title(t).c_str());
    InvalidateStrip(f);
    if (t->controller && GetForegroundWindow() == f->wnd) t->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

static void BringToFront(Frame* f) {
    if (IsIconic(f->wnd)) ShowWindow(f->wnd, SW_RESTORE);
    SetForegroundWindow(f->wnd);
}

static void SetFile(Tab& t, const fs::path& file) {
    static std::set<std::wstring> watched;
    t.file = file;
    t.source = false;
    t.follow = TypeOf(file).kind == Kind::Log;  // logs open at their end
    t.html.clear();
    if (!t.file.empty() && watched.insert(t.file.parent_path()).second) {
        auto* folder = new fs::path(t.file.parent_path());
        if (HANDLE h = CreateThread(nullptr, 0, WatchFolder, folder, 0, nullptr)) CloseHandle(h);
    }
    Render(t);
    if (t.frame) {
        if (t.frame->active == &t) SetWindowTextW(t.frame->wnd, Title(&t).c_str());
        InvalidateStrip(t.frame);
    }
}

static void ToggleSource(Tab* t) {
    if (!HasSource(t)) return;
    t->source = !t->source;
    t->html.clear();
    Render(*t);
    if (t->view) {
        UpdateScriptSetting(*t);
        t->view->Reload();
    }
}

static Frame* CreateFrame(const RECT* at) {
    g_frames.push_back(std::make_unique<Frame>());
    Frame* f = g_frames.back().get();
    UINT dpi = GetDpiForSystem();
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT, cx = MulDiv(1200, dpi, 96), cy = MulDiv(800, dpi, 96);
    if (at) {
        x = at->left;
        y = at->top;
        cx = at->right - at->left;
        cy = at->bottom - at->top;
    }
    CreateWindowExW(0, kFrameClass, L"Downlook", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, cx, cy, nullptr, nullptr, g_inst, f);
    BOOL dark = g_dark;
    DwmSetWindowAttribute(f->wnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    return f;
}

// Closes a tab's WebView and forgets the tab; the window is left as it is.
static void RemoveTab(Tab* t) {
    auto& v = t->frame->tabs;
    v.erase(std::find(v.begin(), v.end(), t));
    if (t->frame->active == t) t->frame->active = nullptr;
    if (t->controller) t->controller->Close();
    if (g_copiedTab == t->id) g_copiedTab = 0;
    std::erase_if(g_tabs, [t](const std::unique_ptr<Tab>& p) { return p.get() == t; });
}

// Closes a tab, and its window if it was the last one.
static void CloseTab(Tab* t) {
    Frame* f = t->frame;
    auto& v = f->tabs;
    const int i = (int)(std::find(v.begin(), v.end(), t) - v.begin());
    const bool wasActive = f->active == t;
    RemoveTab(t);
    if (v.empty()) {
        SavePlacement(f);
        DestroyWindow(f->wnd);
        return;
    }
    if (wasActive) Activate(f, v[std::min(i, (int)v.size() - 1)]);
    else InvalidateStrip(f);
}

// Moves a tab to another window, keeping its WebView.
static void MoveTab(Tab* t, Frame* to, int index) {
    Frame* from = t->frame;
    auto& v = from->tabs;
    auto it = std::find(v.begin(), v.end(), t);
    const int i = (int)(it - v.begin());
    v.erase(it);
    if (from->active == t) from->active = v.empty() ? nullptr : v[std::min(i, (int)v.size() - 1)];
    from->hover = -1;
    to->tabs.insert(to->tabs.begin() + std::clamp(index, 0, (int)to->tabs.size()), t);
    t->frame = to;
    if (t->controller) t->controller->put_ParentWindow(to->wnd);
    Activate(to, t);
    if (v.empty()) {
        ShowWindow(from->wnd, SW_HIDE);
        PostMessageW(from->wnd, kRemoveIfEmpty, 0, 0);
    } else {
        Activate(from, from->active);
    }
}

static void SetupView(Tab* tab);

static void CreateView(Tab* t) {
    if (!g_env || t->controller || t->creating) return;
    t->creating = true;
    const int id = t->id;
    HRESULT hr = g_env->CreateCoreWebView2Controller(t->frame->wnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [id](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
            Tab* t = FindTab(id);
            if (!t) {  // closed while starting
                if (c) c->Close();
                return S_OK;
            }
            t->creating = false;
            if (FAILED(hr)) {
                if (hr != E_ABORT) Fail(hr);
                return S_OK;
            }
            Stage("controller");
            t->controller = c;
            c->get_CoreWebView2(&t->view);
            c->put_ParentWindow(t->frame->wnd);  // it may have been moved meanwhile
            SetupView(t);
            Layout(t->frame);
            return S_OK;
        }).Get());
    if (FAILED(hr)) Fail(hr);
}

static Tab* OpenTab(Frame* f, const fs::path& file, int index, bool activate, Page page = Page::File) {
    g_tabs.push_back(std::make_unique<Tab>());
    Tab* t = g_tabs.back().get();
    t->id = g_nextTab++;
    t->frame = f;
    t->page = file.empty() && page == Page::File ? Page::Readme : page;
    f->tabs.insert(f->tabs.begin() + std::clamp(index, 0, (int)f->tabs.size()), t);
    SetFile(*t, file);
    if (activate || !f->active) Activate(f, t);
    else InvalidateStrip(f);
    CreateView(t);
    return t;
}

static Tab* FindOpen(const fs::path& file, Page page = Page::File) {
    if (file.empty() && page == Page::File) page = Page::Readme;
    for (auto& t : g_tabs)
        if (page != Page::File ? t->page == page : t->page == Page::File && !_wcsicmp(t->file.c_str(), file.c_str())) return t.get();
    return nullptr;
}

// Shows a built-in page, in a new tab after the active one if it is not open yet.
static void OpenPage(Frame* f, Page page) {
    if (Tab* t = FindOpen({}, page)) {
        Activate(t->frame, t);
        BringToFront(t->frame);
        return;
    }
    if (!f || !IsFrame(f)) f = g_lastActive;
    if (!f) return;
    auto& v = f->tabs;
    OpenTab(f, {}, f->active ? (int)(std::find(v.begin(), v.end(), f->active) - v.begin()) + 1 : (int)v.size(), true, page);
    BringToFront(f);
}

// Opens a file from Explorer, another Downlook process or a drop: shows the tab if it is already open.
// Files dropped onto a window open there; others follow the setting for new tabs or windows.
static void OpenFromOutside(const fs::path& file, Frame* where, bool dropped) {
    if (Tab* t = FindOpen(file)) {
        Activate(t->frame, t);
        BringToFront(t->frame);
        return;
    }
    if (g_newWindow && !dropped) {
        where = CreateFrame(nullptr);
        ShowPlaced(where, SW_SHOWNORMAL);
        OpenTab(where, file, 0, true);
        BringToFront(where);
        return;
    }
    if (!where || !IsFrame(where) || !IsWindowVisible(where->wnd)) where = g_lastActive;
    if (!where || !IsWindowVisible(where->wnd)) {
        where = nullptr;
        for (auto& f : g_frames)
            if (IsWindowVisible(f->wnd)) where = f.get();
    }
    if (!where) {
        where = CreateFrame(nullptr);
        ShowPlaced(where, SW_SHOWNORMAL);
    }
    OpenTab(where, file, (int)where->tabs.size(), true);
    BringToFront(where);
}

static RECT NormalRect(Frame* f) {
    RECT r;
    if (IsZoomed(f->wnd) || IsIconic(f->wnd)) {
        WINDOWPLACEMENT p{sizeof p};
        GetWindowPlacement(f->wnd, &p);
        r = p.rcNormalPosition;
    } else {
        GetWindowRect(f->wnd, &r);
    }
    return r;
}

// A window like f, placed so that its first tab is under the screen point s.
static RECT WindowAt(Frame* f, POINT s, int grab) {
    RECT n = NormalRect(f);
    const int border = GetSystemMetricsForDpi(SM_CXSIZEFRAME, f->dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, f->dpi);
    int x = s.x - border - TabLeft(f) - grab, y = s.y - S(f, 8) - TabHeight(f) / 2;
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromPoint(s, MONITOR_DEFAULTTONEAREST), &mi);
    y = std::max(y, (int)mi.rcWork.top);
    return {x, y, x + n.right - n.left, y + n.bottom - n.top};
}

// The Downlook window that is visible at screen point s, if any, looking past the window skip.
static Frame* FrameAt(POINT s, Frame* skip) {
    struct Search { POINT p; HWND skip, found; } search{s, skip ? skip->wnd : nullptr, nullptr};
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto* q = (Search*)l;
        if (h == q->skip || !IsWindowVisible(h) || IsIconic(h) || GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT) return TRUE;
        BOOL cloaked = FALSE;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
        if (cloaked) return TRUE;
        RECT r;
        if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r);
        if (!PtInRect(&r, q->p)) return TRUE;
        q->found = h;
        return FALSE;
    }, (LPARAM)&search);
    for (auto& f : g_frames)
        if (f->wnd == search.found) return f.get();
    return nullptr;
}

// ---------------------------------------------------------------------------
// Dragging tabs
//
// A tab is first dragged along its strip. When it leaves the strip, or when it is the only
// tab, it gets its own window, which follows the mouse. When that window comes over the tabs
// of a window, the tab joins them right away, and can be dragged out again, all in one drag.

static struct DragState {
    int tab = 0;
    Frame* from = nullptr;  // the window that has the tab now
    POINT start{};
    int grab = 0;           // where the tab was grabbed, from its left edge
    bool moving = false;
    bool window = false;    // its window follows the mouse, instead of the tab moving along the strip
    POINT offset{};         // from the window's top left corner to the mouse
} g_drag;

static void DragEnd() {
    if (!g_drag.tab) return;
    DragState d = g_drag;
    g_drag = {};
    if (!IsFrame(d.from)) return;
    d.from->dragTab = nullptr;
    InvalidateStrip(d.from);
    if (GetCapture() == d.from->wnd) ReleaseCapture();
}

// Lets window f follow the mouse for the rest of the drag.
static void DragInto(Frame* f) {
    g_drag.from = f;  // first, so the old window does not end the drag when it loses the mouse
    SetCapture(f->wnd);
}

// The tab leaves the strip: it gets its own window, which follows the mouse.
static void StartWindowDrag(Frame* f, Tab* t, POINT s) {
    f->dragTab = nullptr;
    InvalidateStrip(f);
    if (f->tabs.size() > 1) {
        RECT r = WindowAt(f, s, g_drag.grab);
        Frame* n = CreateFrame(&r);
        MoveTab(t, n, 0);
        ShowWindow(n->wnd, SW_SHOWNORMAL);
        DragInto(n);
        f = n;
    } else if (IsZoomed(f->wnd)) {
        RECT r = WindowAt(f, s, g_drag.grab);
        ShowWindow(f->wnd, SW_RESTORE);
        SetWindowPos(f->wnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    RECT w;
    GetWindowRect(f->wnd, &w);
    g_drag.window = true;
    g_drag.offset = {s.x - w.left, s.y - w.top};
}

// Moves the dragged window, and its tab into the window whose tabs it is over, if any.
static bool WindowDrag(Frame* f, Tab* t, POINT s) {
    SetWindowPos(f->wnd, nullptr, s.x - g_drag.offset.x, s.y - g_drag.offset.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    Frame* o = FrameAt(s, f);
    if (!o) return false;
    POINT c = s;
    ScreenToClient(o->wnd, &c);
    if (c.y < 0 || c.y >= StripHeight(o) || c.x < 0 || c.x >= TabsRight(o) + S(o, 40)) return false;
    const int step = TabStep(o);
    g_drag.grab = std::min(g_drag.grab, TabWidth(o) - S(o, 16));
    const int index = std::clamp((int)(c.x - g_drag.grab - TabLeft(o) + step / 2) / step, 0, (int)o->tabs.size());
    g_drag.window = false;
    BringToFront(o);
    DragInto(o);
    MoveTab(t, o, index);  // its old window is hidden and closed
    return true;
}

static void DragUpdate(POINT s) {
    Tab* t = FindTab(g_drag.tab);
    Frame* f = g_drag.from;
    if (!t || !IsFrame(f) || t->frame != f) {
        DragEnd();
        return;
    }
    if (!g_drag.moving) {
        if (abs(s.x - g_drag.start.x) < GetSystemMetricsForDpi(SM_CXDRAG, f->dpi) &&
            abs(s.y - g_drag.start.y) < GetSystemMetricsForDpi(SM_CYDRAG, f->dpi)) return;
        g_drag.moving = true;
    }
    if (g_drag.window) {
        if (!WindowDrag(f, t, s)) return;
        f = g_drag.from;
    }
    POINT c = s;
    ScreenToClient(f->wnd, &c);
    const int sh = StripHeight(f);
    const bool inStrip = c.x >= 0 && c.x < ClientWidth(f) && c.y >= -sh && c.y < 2 * sh;
    if (f->tabs.size() == 1 || !inStrip) {
        StartWindowDrag(f, t, s);
        return;
    }
    auto& v = f->tabs;
    const int n = (int)v.size(), step = TabStep(f), left = TabLeft(f);
    const int x = std::clamp((int)c.x - g_drag.grab, left, left + (n - 1) * step);
    const int to = std::clamp((x - left + step / 2) / step, 0, n - 1);
    auto it = std::find(v.begin(), v.end(), t);
    if (it - v.begin() != to) {
        v.erase(it);
        v.insert(v.begin() + to, t);
    }
    f->dragTab = t;
    f->dragX = x;
    InvalidateStrip(f);
}

static void MoveToNewWindow(Tab* t) {
    Frame* f = t->frame;
    if (f->tabs.size() < 2) return;
    RECT r = NormalRect(f);
    OffsetRect(&r, S(f, 30), S(f, 30));
    Frame* n = CreateFrame(&r);
    MoveTab(t, n, 0);
    ShowWindow(n->wnd, SW_SHOWNORMAL);
    BringToFront(n);
}

static void MainMenu(Frame* f) {
    RECT r = MenuRect(f);
    POINT s{r.left, r.bottom};
    ClientToScreen(f->wnd, &s);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Settings");
    AppendMenuW(m, MF_STRING, 2, L"Help");
    AppendMenuW(m, MF_STRING, 3, L"Licenses\tF1");
    f->menuOpen = true;
    InvalidateStrip(f);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, s.x, s.y, 0, f->wnd, nullptr);
    DestroyMenu(m);
    if (!IsFrame(f)) return;
    f->menuOpen = false;
    InvalidateStrip(f);
    if (cmd) OpenPage(f, cmd == 1 ? Page::Settings : cmd == 2 ? Page::Readme : Page::Licenses);
}

static void TabMenu(Frame* f, Tab* t, POINT s) {
    const int id = t->id;
    const bool many = f->tabs.size() > 1;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (HasSource(t) ? 0 : MF_GRAYED), 1, t->source ? L"View formatted\tCtrl+U" : L"View source\tCtrl+U");
    AppendMenuW(m, MF_STRING | (many ? 0 : MF_GRAYED), 2, L"Move to new window");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 3, L"Close tab\tCtrl+W");
    AppendMenuW(m, MF_STRING | (many ? 0 : MF_GRAYED), 4, L"Close other tabs");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, s.x, s.y, 0, f->wnd, nullptr);
    DestroyMenu(m);
    if (!(t = FindTab(id))) return;
    if (cmd == 1) ToggleSource(t);
    else if (cmd == 2) MoveToNewWindow(t);
    else if (cmd == 3) CloseTab(t);
    else if (cmd == 4) {
        auto others = t->frame->tabs;
        for (Tab* o : others)
            if (o != t) CloseTab(o);
    }
}

// ---------------------------------------------------------------------------
// Keys

static Act KeyAction(UINT key, bool repeat) {
    const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (GetKeyState(VK_MENU) < 0) return Act::None;
    if (!ctrl) {
        if (shift) return Act::None;
        if (key == VK_ESCAPE) return repeat ? Act::None : Act::Close;
        if (key == VK_F1) return Act::Notices;
        if (key == VK_F9) return Act::Index;
        return Act::None;
    }
    if (key == VK_TAB) return shift ? Act::Prev : Act::Next;
    if (shift) return Act::None;
    if (key == 'W' || key == VK_F4) return repeat ? Act::None : Act::Close;
    if (key == VK_NEXT) return Act::Next;
    if (key == VK_PRIOR) return Act::Prev;
    if (key == 'U') return repeat ? Act::None : Act::Source;
    if (key == '9') return Act::Last;
    if (key >= '1' && key <= '8') return (Act)((int)Act::First + key - '1');
    return Act::None;
}

static void DoAction(Tab* t, Act a) {
    if (!t) return;
    Frame* f = t->frame;
    auto& v = f->tabs;
    const int i = (int)(std::find(v.begin(), v.end(), t) - v.begin()), n = (int)v.size();
    switch (a) {
    case Act::None: return;
    case Act::Close: CloseTab(t); return;
    case Act::Next: Activate(f, v[(i + 1) % n]); return;
    case Act::Prev: Activate(f, v[(i + n - 1) % n]); return;
    case Act::Last: Activate(f, v[n - 1]); return;
    case Act::Source: ToggleSource(t); return;
    case Act::Index: ToggleIndex(); return;
    case Act::Notices: OpenPage(t ? t->frame : g_lastActive, Page::Licenses); return;
    default:
        if ((int)a - (int)Act::First < n) Activate(f, v[(int)a - (int)Act::First]);
    }
}

// ---------------------------------------------------------------------------
// WebView

static void SetupView(Tab* tab) {
    const int id = tab->id;
    ComPtr<ICoreWebView2Controller2> c2;
    if (SUCCEEDED(tab->controller.As(&c2)))
        c2->put_DefaultBackgroundColor(g_dark ? COREWEBVIEW2_COLOR{255, 30, 30, 30} : COREWEBVIEW2_COLOR{255, 255, 255, 255});
    ComPtr<ICoreWebView2Settings> settings;
    tab->view->get_Settings(&settings);
    UpdateScriptSetting(*tab);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);

    ICoreWebView2* view = tab->view.Get();
    EventRegistrationToken tk;
    view->AddWebResourceRequestedFilter(L"https://doc.example/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) -> HRESULT {
            Tab* t = FindTab(id);
            if (!t) return S_OK;
            ComPtr<ICoreWebView2WebResourceRequest> req;
            a->get_Request(&req);
            LPWSTR raw; req->get_Uri(&raw);
            std::wstring uri = raw;
            CoTaskMemFree(raw);
            uri.resize(std::min(uri.size(), uri.find_first_of(L"?#")));
            ComPtr<IStream> s;
            int status = 404;
            PCWSTR headers = L"";
            fs::path p = LocalFile(uri, t->file);
            COREWEBVIEW2_WEB_RESOURCE_CONTEXT context;
            a->get_ResourceContext(&context);
            if (context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT) {
                Stage("request");
                std::string page = (g_toc ? "<!doctype html><html class=\"toc\">" : "<!doctype html><html>") + t->html;
                s.Attach(SHCreateMemStream((const BYTE*)page.data(), (UINT)page.size()));
                status = 200; headers = L"Content-Type: text/html; charset=utf-8\r\nCache-Control: no-cache\r\nContent-Security-Policy: default-src 'none'; img-src 'self' data:; style-src 'unsafe-inline'; form-action 'none'; base-uri 'none'";
            } else if (!p.empty() &&
                       SUCCEEDED(SHCreateStreamOnFileEx(p.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &s))) {
                status = 200;
                if (!_wcsicmp(p.extension().c_str(), L".svg")) headers = L"Content-Type: image/svg+xml";
            }
            ComPtr<ICoreWebView2WebResourceResponse> resp;
            HRESULT hr = g_env->CreateWebResourceResponse(s.Get(), status, status == 200 ? L"OK" : L"Not Found", headers, &resp);
            return FAILED(hr) ? hr : a->put_Response(resp.Get());
        }).Get(), &tk);
    view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
            Tab* t = FindTab(id);
            LPWSTR msg = nullptr;
            if (!t || (!t->big && !t->hex) || FAILED(a->TryGetWebMessageAsString(&msg))) return S_OK;
            wchar_t mode = 0, dir = 0, kind = 0;
            unsigned long long offset = 0, bytes = 0, segment = 0;
            int search = 0, used = 0;
            if (t->hex && msg[0] == L'r' && swscanf_s(msg, L"r %llu %llu %llu", &segment, &offset, &bytes) == 3)
                SendBytes(*t, (size_t)segment, offset, bytes);  // "r segment offset length"
            else if (t->hex && msg[0] == L's' && swscanf_s(msg, L"s %d %c %llu %llu %c %n", &search, &dir, 1, &segment, &offset, &kind, 1, &used) == 5 && used)
                StartHexSearch(*t, search, dir == L'f', (size_t)segment, offset, kind == L'h', msg + used);  // "s id f|b segment offset t|h text"
            else if (t->hex && msg[0] != L'x' && msg[0] != L'o') {
                // the other messages are for big text files
            } else if (msg[0] == L's' && swscanf_s(msg, L"s %d %c %llu %n", &search, &dir, 1, &offset, &used) == 3 && used)
                StartSearch(*t, search, dir == L'f', offset, msg + used);  // "s id f|b offset text"
            else if (msg[0] == L'x' && t->stopSearch)  // stop searching
                *t->stopSearch = true;
            else if (msg[0] == L'o')  // the find box opened or closed
                t->finding = msg[1] == L' ' && msg[2] == L'1';
            else if (swscanf_s(msg, L"%c %llu %llu", &mode, 1, &offset, &bytes) == 3 && mode && wcschr(L"afbe", mode))
                SendPart(*t, (char)mode, offset, bytes);
            CoTaskMemFree(msg);
            return S_OK;
        }).Get(), &tk);
    view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
            Tab* t = FindTab(id);
            if (!t) return S_OK;
            LPWSTR uri; a->get_Uri(&uri);
            BOOL user = FALSE; a->get_IsUserInitiated(&user);
            fs::path p = LocalFile(uri, t->file);
            std::error_code ec;
            const std::wstring base = std::wstring(uri).substr(0, wcscspn(uri, L"?#"));
            const Page page = base == kReadmePage ? Page::Readme : base == kSettingsPage ? Page::Settings
                            : base == kLicensesPage ? Page::Licenses : Page::File;
            if (page != Page::File ? t->page == page : t->page == Page::File && !p.empty() && !_wcsicmp(p.c_str(), t->file.c_str())) {
                // reload, or a link within the page
            } else if (page != Page::File) {  // a link to a built-in page
                a->put_Cancel(TRUE);
                if (user) PostMessageW(g_app, kOpenPage, (WPARAM)page, id);
            } else if (Viewable(p) && fs::is_regular_file(p, ec)) {
                SetFile(*t, p);
                UpdateScriptSetting(*t);
            } else {
                a->put_Cancel(TRUE);
                size_t copy = wcslen(kCopyPage);
                if (!_wcsnicmp(uri, L"file:", 5)) {  // a file dragged onto the page
                    if (fs::path* d = DroppedFile(uri, t->file)) PostMessageW(g_app, kOpenDropped, id, (LPARAM)d);
                }
                else if (user && !wcscmp(uri, kTogglePage)) ToggleIndex();
                else if (user && t->page == Page::Readme && (!wcscmp(uri, L"https://doc.example/LICENSE") ||
                                  !wcscmp(uri, L"https://doc.example/THIRD_PARTY_NOTICES.txt")))  // links in the built-in README
                    PostMessageW(g_app, kOpenPage, (WPARAM)Page::Licenses, id);
                // Only the settings page may do this, never a document
                else if (user && t->page == Page::Settings && !wcscmp(uri, L"https://doc.example/__register__")) PostMessageW(g_app, kRegister, 1, 0);
                else if (user && t->page == Page::Settings && !wcscmp(uri, L"https://doc.example/__unregister__")) PostMessageW(g_app, kRegister, 0, 0);
                else if (user && t->page == Page::Settings && !wcscmp(uri, L"https://doc.example/__menu_add__")) PostMessageW(g_app, kMenu, 1, 0);
                else if (user && t->page == Page::Settings && !wcscmp(uri, L"https://doc.example/__menu_remove__")) PostMessageW(g_app, kMenu, 0, 0);
                else if (user && t->page == Page::Settings && !wcscmp(uri, L"https://doc.example/__open_in_tab__")) PostMessageW(g_app, kOpenIn, 0, 0);
                else if (user && t->page == Page::Settings && !wcscmp(uri, L"https://doc.example/__open_in_window__")) PostMessageW(g_app, kOpenIn, 1, 0);
                else if (user && !wcsncmp(uri, kCopyPage, copy)) CopyCode(t, uri + copy);
                else if (user && !p.empty()) PostMessageW(g_app, kRevealFile, 0, (LPARAM)new fs::path(p));
                else if (user) OpenExternal(uri);
            }
            CoTaskMemFree(uri);
            return S_OK;
        }).Get(), &tk);
    view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
            a->put_Handled(TRUE);
            Tab* t = FindTab(id);
            if (!t) return S_OK;
            BOOL user = FALSE; a->get_IsUserInitiated(&user);
            LPWSTR uri; a->get_Uri(&uri);
            fs::path p = LocalFile(uri, t->file);
            std::error_code ec;
            if (!_wcsnicmp(uri, L"file:", 5)) {
                if (fs::path* d = DroppedFile(uri, t->file)) PostMessageW(g_app, kOpenDropped, id, (LPARAM)d);
            } else if (user && Viewable(p) && fs::is_regular_file(p, ec)) {  // Ctrl+click or middle click
                PostMessageW(g_app, kOpenTab, id, (LPARAM)new fs::path(p));
            } else if (user && !p.empty()) {
                PostMessageW(g_app, kRevealFile, 0, (LPARAM)new fs::path(p));
            } else if (user) {
                OpenExternal(uri);
            }
            CoTaskMemFree(uri);
            return S_OK;
        }).Get(), &tk);
    ComPtr<ICoreWebView2_11> v11;
    if (SUCCEEDED(tab->view.As(&v11)))
        v11->add_ContextMenuRequested(Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
            [id](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* a) -> HRESULT {
                Tab* t = FindTab(id);
                ComPtr<ICoreWebView2Environment9> env;
                ComPtr<ICoreWebView2ContextMenuItemCollection> items;
                if (!t || FAILED(g_env.As(&env)) || FAILED(a->get_MenuItems(&items))) return S_OK;
                auto add = [&](UINT32 at, PCWSTR label, COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND kind, auto onSelect) {
                    ComPtr<ICoreWebView2ContextMenuItem> item;
                    if (FAILED(env->CreateContextMenuItem(label, nullptr, kind, &item))) return;
                    if (kind == COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_COMMAND) {
                        EventRegistrationToken tk;
                        item->add_CustomItemSelected(Callback<ICoreWebView2CustomItemSelectedEventHandler>(
                            [onSelect](ICoreWebView2ContextMenuItem*, IUnknown*) -> HRESULT { onSelect(); return S_OK; }).Get(), &tk);
                    }
                    items->InsertValueAtIndex(at, item.Get());
                };
                // "Open link in new window" opens a tab here, so it is renamed
                ComPtr<ICoreWebView2ContextMenuTarget> target;
                a->get_ContextMenuTarget(&target);
                UINT32 n = 0;
                items->get_Count(&n);
                for (UINT32 i = 0; i < n; i++) {
                    ComPtr<ICoreWebView2ContextMenuItem> item;
                    LPWSTR name = nullptr;
                    if (FAILED(items->GetValueAtIndex(i, &item)) || FAILED(item->get_Name(&name))) continue;
                    bool newWindow = !wcscmp(name, L"openLinkInNewWindow");
                    CoTaskMemFree(name);
                    if (!newWindow) continue;
                    items->RemoveValueAtIndex(i);
                    BOOL hasLink = FALSE;
                    LPWSTR link = nullptr;
                    if (target && SUCCEEDED(target->get_HasLinkUri(&hasLink)) && hasLink && SUCCEEDED(target->get_LinkUri(&link))) {
                        fs::path p = LocalFile(link, t->file);
                        std::error_code ec;
                        if (Viewable(p) && fs::is_regular_file(p, ec))
                            add(i, L"Open link in new tab", COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_COMMAND,
                                [id, p] { PostMessageW(g_app, kOpenTab, id, (LPARAM)new fs::path(p)); });
                        CoTaskMemFree(link);
                    }
                    break;
                }
                if (!HasSource(t)) return S_OK;
                items->get_Count(&n);
                add(n, L"", COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_SEPARATOR, [] {});
                add(n + 1, t->source ? L"View formatted (Ctrl+U)" : L"View source (Ctrl+U)", COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_COMMAND,
                    [id] { PostMessageW(g_app, kAction, (WPARAM)Act::Source, id); });
                return S_OK;
            }).Get(), &tk);
    tab->controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
        [id](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a) -> HRESULT {
            COREWEBVIEW2_KEY_EVENT_KIND kind; a->get_KeyEventKind(&kind);
            if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) return S_OK;
            UINT key; a->get_VirtualKey(&key);
            COREWEBVIEW2_PHYSICAL_KEY_STATUS status{};
            a->get_PhysicalKeyStatus(&status);
            const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
            if (Tab* t = FindTab(id); t && (t->big || t->hex) && t->view && !alt && ((ctrl && !shift && key == 'F') || (!ctrl && key == VK_F3))) {
                a->put_Handled(TRUE);  // bigtext.js has its own find box, for the whole file
                t->view->PostWebMessageAsJson(key == 'F' ? L"{\"mode\":\"find\"}" : shift ? L"{\"mode\":\"find\",\"dir\":\"b\"}" : L"{\"mode\":\"find\",\"dir\":\"f\"}");
                return S_OK;
            }
            Act action = KeyAction(key, status.WasKeyDown);
            if (key == VK_ESCAPE)
                if (Tab* t = FindTab(id); t && t->finding) action = Act::None;  // closes the find box instead
            if (action != Act::None) {
                a->put_Handled(TRUE);
                PostMessageW(g_app, kAction, (WPARAM)action, id);  // not here: the tab may be closed
            }
            return S_OK;
        }).Get(), &tk);
    ComPtr<ICoreWebView2_2> v2;
    if (SUCCEEDED(tab->view.As(&v2)))
        v2->add_DOMContentLoaded(Callback<ICoreWebView2DOMContentLoadedEventHandler>(
            [id](ICoreWebView2*, ICoreWebView2DOMContentLoadedEventArgs*) -> HRESULT {
                if (Tab* t = FindTab(id)) {
                    Stage("dom");
                    Enhance(*t);
                    Stage("enhanced");
                }
                return S_OK;
            }).Get(), &tk);
    view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
            Tab* t = FindTab(id);
            if (!t) return S_OK;
            wchar_t log[MAX_PATH];
            if (GetEnvironmentVariableW(L"MDV_BENCH", log, MAX_PATH)) {
                BOOL ok = FALSE; a->get_IsSuccess(&ok);
                std::ofstream(log, std::ios::app) << "ok=" << ok << " window=" << g_windowMs << " content=" << MsSinceProcessStart() << g_stages << "\n";
                if (!GetEnvironmentVariableW(L"MDV_STAY", log, MAX_PATH)) PostMessageW(t->frame->wnd, WM_CLOSE, 0, 0);
            }
            if (t->follow) t->view->ExecuteScript(L"scrollTo(0, document.documentElement.scrollHeight)", nullptr);
            if (t->frame->active == t && GetForegroundWindow() == t->frame->wnd)
                t->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return S_OK;
        }).Get(), &tk);
    Stage("navigate");
    const std::wstring url = tab->page == Page::Readme ? kReadmePage : tab->page == Page::Settings ? kSettingsPage
                           : tab->page == Page::Licenses ? kLicensesPage : FileUrl(tab->file);
    view->Navigate(url.c_str());
}

// ---------------------------------------------------------------------------
// Window procedures

static LRESULT CALLBACK FrameProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    Frame* f = (Frame*)GetWindowLongPtrW(w, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        f = (Frame*)((CREATESTRUCTW*)lp)->lpCreateParams;
        f->wnd = w;
        f->dpi = GetDpiForWindow(w);
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)f);
    }
    if (!f) return DefWindowProcW(w, m, wp, lp);
    const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    switch (m) {
    case WM_CREATE:
        f->dpi = GetDpiForWindow(w);
        return 0;
    case WM_NCCALCSIZE: {
        // Keep the borders at the sides and bottom, where Windows draws the shadow and resizes,
        // but make the title bar part of the window, for the tabs. (wp is FALSE when the window is created.)
        RECT* r = wp ? &((NCCALCSIZE_PARAMS*)lp)->rgrc[0] : (RECT*)lp;
        const LONG top = r->top;
        DefWindowProcW(w, m, wp, lp);
        r->top = top;
        if (IsZoomed(w))  // a maximized window reaches past the screen by its border
            r->top += GetSystemMetricsForDpi(SM_CYSIZEFRAME, f->dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, f->dpi);
        return 0;
    }
    case WM_NCHITTEST: {
        const LRESULT hit = DefWindowProcW(w, m, wp, lp);
        POINT c = pt;
        ScreenToClient(w, &c);
        const bool top = !IsZoomed(w) && c.y < GetSystemMetricsForDpi(SM_CYSIZEFRAME, f->dpi);
        if (hit == HTLEFT && top) return HTTOPLEFT;
        if (hit == HTRIGHT && top) return HTTOPRIGHT;
        if (hit != HTCLIENT) return hit;
        if (top) return HTTOP;
        if (int b = ButtonAt(f, c)) return b;  // HTMAXBUTTON also shows the snap layouts
        if (c.y < StripHeight(f)) {
            Hit h = HitTest(f, c);
            if (h.index < 0 && !h.menu) return HTCAPTION;
        }
        return HTCLIENT;
    }
    case WM_NCMOUSEMOVE: {
        const int b = wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE ? (int)wp : 0;
        if (b != f->button) {
            f->button = b;
            if (b != f->pressedButton) f->pressedButton = 0;
            InvalidateStrip(f);
        }
        TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE | TME_NONCLIENT, w, 0};
        TrackMouseEvent(&tme);
        if (b) return 0;  // Windows would draw its old buttons
        break;
    }
    case WM_NCMOUSELEAVE:
        if (f->button || f->pressedButton) {
            f->button = f->pressedButton = 0;
            InvalidateStrip(f);
        }
        return 0;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) {
            f->button = f->pressedButton = (int)wp;
            InvalidateStrip(f);
            return 0;
        }
        break;
    case WM_NCLBUTTONUP:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) {
            const bool clicked = f->pressedButton == (int)wp;
            f->pressedButton = 0;
            InvalidateStrip(f);
            if (clicked)
                PostMessageW(w, WM_SYSCOMMAND, wp == HTCLOSE ? SC_CLOSE : wp == HTMINBUTTON ? SC_MINIMIZE : IsZoomed(w) ? SC_RESTORE : SC_MAXIMIZE, 0);
            return 0;
        }
        break;
    case WM_NCRBUTTONDOWN:
    case WM_NCRBUTTONUP:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) return 0;
        break;
    case WM_NCACTIVATE:
        f->activeWindow = wp != 0;
        InvalidateStrip(f);
        return DefWindowProcW(w, m, wp, -1);  // -1: do not draw the old title bar
    case WM_SIZE:
        Layout(f);
        InvalidateStrip(f);
        return 0;
    case WM_MOVE:
        if (f->active && f->active->controller) f->active->controller->NotifyParentWindowPositionChanged();
        return 0;
    case WM_DPICHANGED: {
        f->dpi = HIWORD(wp);
        const RECT* r = (const RECT*)lp;
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(w, nullptr, TRUE);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(w, &r);
        r.top = StripHeight(f);
        Fill((HDC)wp, r, g_dark ? RGB(30, 30, 30) : RGB(255, 255, 255));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        PaintStrip(f, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) {
            g_lastActive = f;
            if (f->active && f->active->page == Page::Settings && f->active->view) SetTimer(g_app, 1, 100, nullptr);  // back from Windows Settings
        }
        break;
    case WM_SETFOCUS:
        if (f->active && f->active->controller) f->active->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        return 0;
    case WM_MOUSEMOVE: {
        if (g_drag.tab) {  // the window that has the tab may change during the drag
            POINT s = pt;
            ClientToScreen(w, &s);
            DragUpdate(s);
            return 0;
        }
        Hit h = HitTest(f, pt);
        if (h.index != f->hover || h.close != f->hoverClose || h.menu != f->hoverMenu) {
            f->hover = h.index;
            f->hoverClose = h.close;
            f->hoverMenu = h.menu;
            InvalidateStrip(f);
        }
        TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, w, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        f->hover = -1;
        f->hoverMenu = false;
        InvalidateStrip(f);
        return 0;
    case WM_LBUTTONDOWN: {
        Hit h = HitTest(f, pt);
        if (h.menu) MainMenu(f);
        if (h.index < 0) return 0;
        Tab* t = f->tabs[h.index];
        if (h.close) {
            f->pressedClose = t->id;
            return 0;
        }
        Activate(f, t);
        POINT s = pt;
        ClientToScreen(w, &s);
        g_drag = {};
        g_drag.tab = t->id;
        g_drag.from = f;
        g_drag.start = s;
        g_drag.grab = pt.x - TabRect(f, h.index).left;
        SetCapture(w);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (g_drag.tab) {
            POINT s = pt;
            ClientToScreen(w, &s);
            DragUpdate(s);
            DragEnd();
            return 0;
        }
        const int pressed = f->pressedClose;
        f->pressedClose = 0;
        Hit h = HitTest(f, pt);
        if (pressed && h.close && f->tabs[h.index]->id == pressed) CloseTab(f->tabs[h.index]);
        return 0;
    }
    case WM_MBUTTONUP: {
        Hit h = HitTest(f, pt);
        if (h.index >= 0) CloseTab(f->tabs[h.index]);
        return 0;
    }
    case WM_RBUTTONUP: {
        Hit h = HitTest(f, pt);
        if (h.index < 0) return 0;
        POINT s = pt;
        ClientToScreen(w, &s);
        TabMenu(f, f->tabs[h.index], s);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (g_drag.tab && g_drag.from == f && (HWND)lp != w) DragEnd();
        return 0;
    case WM_KEYDOWN: {
        if (wp == VK_ESCAPE && g_drag.tab) {
            DragEnd();
            return 0;
        }
        Act a = KeyAction((UINT)wp, (lp & (1 << 30)) != 0);
        if (a != Act::None) DoAction(f->active, a);
        return 0;
    }
    case kRemoveIfEmpty:
        if (f->tabs.empty()) DestroyWindow(w);
        return 0;
    case WM_CLOSE:
        SavePlacement(f);
        DestroyWindow(w);
        return 0;
    case WM_DESTROY: {
        if (g_drag.from == f) DragEnd();
        auto tabs = f->tabs;
        for (Tab* t : tabs) RemoveTab(t);
        return 0;
    }
    case WM_NCDESTROY: {
        if (f->font) DeleteObject(f->font);
        if (f->icons) DeleteObject(f->icons);
        SetWindowLongPtrW(w, GWLP_USERDATA, 0);
        std::erase_if(g_frames, [f](const std::unique_ptr<Frame>& p) { return p.get() == f; });
        if (g_lastActive == f) g_lastActive = g_frames.empty() ? nullptr : g_frames.back().get();
        if (g_frames.empty()) {
            g_quitting = true;
            PostQuitMessage(0);
        }
        return DefWindowProcW(w, m, wp, lp);
    }
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void RefreshAll() {
    for (auto& p : g_tabs) {
        Tab& t = *p;
        std::string old = t.html;
        if (!Render(t) || !t.view) continue;
        if (t.html == old) {
            if (t.big) SendChanged(t);  // bigtext.js loads what is new
            continue;
        }
        UpdateScriptSetting(t);
        if (t.page == Page::File && TypeOf(t.file).kind == Kind::Log) {  // keep following the end if it was shown
            const int id = t.id;
            t.view->ExecuteScript(L"innerHeight + scrollY >= document.documentElement.scrollHeight - 40",
                Callback<ICoreWebView2ExecuteScriptCompletedHandler>([id](HRESULT, LPCWSTR result) -> HRESULT {
                    if (Tab* t = FindTab(id)) {
                        t->follow = result && !wcscmp(result, L"true");
                        t->view->Reload();
                    }
                    return S_OK;
                }).Get());
        } else {
            t.view->Reload();
        }
    }
}

// The hidden window that gets messages from other threads and processes.
static LRESULT CALLBACK AppProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case kFolderChanged:
        SetTimer(w, 1, 100, nullptr);  // wait until writing settles
        return 0;
    case WM_TIMER:
        KillTimer(w, wp);
        if (wp == 2) {
            if (g_copiedTab) SetCopyLabel(FindTab(g_copiedTab), g_copied, L"Copy");
            g_copiedTab = 0;
        } else {
            RefreshAll();
        }
        return 0;
    case kRevealFile: {
        std::unique_ptr<fs::path> p((fs::path*)lp);
        RevealFile(*p);
        return 0;
    }
    case kMenu:
        ChangeMenu(wp != 0);
        return 0;
    case kRegister:
        ChangeRegistration(wp != 0);
        return 0;
    case kOpenIn:
        SetOpenIn(wp != 0);
        return 0;
    case kOpenPage: {
        Tab* t = FindTab((int)lp);
        OpenPage(t ? t->frame : g_lastActive, (Page)wp);
        return 0;
    }
    case kAction:
        DoAction(FindTab((int)lp), (Act)wp);
        return 0;
    case kFound: {
        std::unique_ptr<std::wstring> json((std::wstring*)lp);
        if (Tab* t = FindTab((int)wp); t && (t->big || t->hex) && t->view) t->view->PostWebMessageAsJson(json->c_str());
        return 0;
    }
    case kOpenTab: {
        std::unique_ptr<fs::path> p((fs::path*)lp);
        if (Tab* t = FindTab((int)wp)) {
            auto& v = t->frame->tabs;
            OpenTab(t->frame, *p, (int)(std::find(v.begin(), v.end(), t) - v.begin()) + 1, false);
        }
        return 0;
    }
    case kOpenDropped: {
        std::unique_ptr<fs::path> p((fs::path*)lp);
        Tab* t = FindTab((int)wp);
        OpenFromOutside(*p, t ? t->frame : nullptr, true);
        return 0;
    }
    case WM_COPYDATA: {  // a file opened in Explorer while Downlook is running
        auto* cd = (const COPYDATASTRUCT*)lp;
        if (g_quitting || cd->dwData != kOpenFileData || cd->cbData % 2 || cd->cbData > 65536) return FALSE;
        std::wstring file((const wchar_t*)cd->lpData, cd->cbData / 2);
        file.resize(wcsnlen(file.c_str(), file.size()));
        OpenFromOutside(file, nullptr, false);
        return TRUE;
    }
    }
    return DefWindowProcW(w, m, wp, lp);
}

// ---------------------------------------------------------------------------
// One process for all windows

static std::wstring DataFolder() {
    wchar_t v[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER", v, ARRAYSIZE(v));
    if (n && n < ARRAYSIZE(v)) return v;
    wchar_t data[MAX_PATH];
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, data);
    return (fs::path(data) / L"Downlook").wstring();
}

// Processes that share the WebView2 data folder share one Downlook process.
static std::wstring InstanceKey(std::wstring data) {
    CharLowerBuffW(data.data(), (DWORD)data.size());
    unsigned long long h = 1469598103934665603ull;
    for (wchar_t c : data) {
        h ^= c;
        h *= 1099511628211ull;
    }
    wchar_t s[40];
    swprintf_s(s, L"Downlook-%016llx", h);
    return s;
}

// Gives the file to a Downlook process that is already running. False if there is none.
static bool SendToRunning(const std::wstring& key, const std::wstring& file) {
    CreateMutexW(nullptr, FALSE, (L"Local\\" + key).c_str());  // kept until the process ends
    if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
    for (int i = 0; i < 40; i++) {  // it may just be starting
        if (HWND h = FindWindowExW(HWND_MESSAGE, nullptr, kAppClass, key.c_str())) {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            AllowSetForegroundWindow(pid);
            COPYDATASTRUCT cd{kOpenFileData, (DWORD)((file.size() + 1) * sizeof(wchar_t)), (void*)file.c_str()};
            DWORD_PTR result = 0;
            return SendMessageTimeoutW(h, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 5000, &result) && result == TRUE;
        }
        Sleep(50);
    }
    return false;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    g_inst = inst;
    int argc; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::error_code ec;
    // Used by the installer
    if (argc == 2 && !wcscmp(argv[1], L"--register")) return install::Register(HKEY_CURRENT_USER) ? 0 : 1;
    if (argc == 2 && !wcscmp(argv[1], L"--register-all")) return install::Register(HKEY_LOCAL_MACHINE) ? 0 : 1;
    if (argc == 2 && !wcscmp(argv[1], L"--unregister")) {
        if (install::GetState(HKEY_CURRENT_USER) == install::State::Yes) install::Unregister(HKEY_CURRENT_USER);  // leave other copies alone
        if (install::MenuState() == install::State::Yes) install::RemoveMenu();
        return 0;
    }
    if (argc == 2 && !wcscmp(argv[1], L"--unregister-all")) {
        if (install::GetState(HKEY_LOCAL_MACHINE) == install::State::Yes) install::Unregister(HKEY_LOCAL_MACHINE);
        if (install::MenuState() == install::State::Yes) install::RemoveMenu();  // for the user who uninstalls
        return 0;
    }
    fs::path file;
    if (argc > 1) file = fs::absolute(argv[1], ec).lexically_normal();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const std::wstring data = DataFolder(), key = InstanceKey(data);
    if (SendToRunning(key, file.wstring())) return 0;

    g_dark = DarkMode();
    DWORD showIndex = 1, size = sizeof showIndex;
    RegGetValueW(HKEY_CURRENT_USER, kRegKey, L"ShowIndex", RRF_RT_REG_DWORD, nullptr, &showIndex, &size);
    g_toc = showIndex != 0;
    DWORD newWindow = 0;
    size = sizeof newWindow;
    RegGetValueW(HKEY_CURRENT_USER, kRegKey, L"NewWindow", RRF_RT_REG_DWORD, nullptr, &newWindow, &size);
    g_newWindow = newWindow != 0;
    ULONG_PTR gdiplus;
    Gdiplus::GdiplusStartupInput gdiplusInput;
    Gdiplus::GdiplusStartup(&gdiplus, &gdiplusInput, nullptr);
    WNDCLASSW wc{};
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpfnWndProc = FrameProc; wc.hInstance = inst; wc.lpszClassName = kFrameClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(g_dark ? RGB(30, 30, 30) : RGB(255, 255, 255));
    RegisterClassW(&wc);
    WNDCLASSW app{};
    app.lpfnWndProc = AppProc; app.hInstance = inst; app.lpszClassName = kAppClass;
    RegisterClassW(&app);
    g_app = CreateWindowExW(0, kAppClass, key.c_str(), 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);

    Frame* f = CreateFrame(nullptr);
    g_lastActive = f;
    ShowPlaced(f, show);
    UpdateWindow(f->wnd);
    g_windowMs = MsSinceProcessStart();
    OpenTab(f, file, 0, true);

    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, data.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            if (FAILED(hr)) { Fail(hr); return hr; }
            Stage("env");
            g_env = env;
            for (auto& t : g_tabs) CreateView(t.get());
            return S_OK;
        }).Get());
    if (FAILED(hr)) Fail(hr);
    if (install::GetState(HKEY_CURRENT_USER) == install::State::Yes && !install::HasText(HKEY_CURRENT_USER))
        install::Register(HKEY_CURRENT_USER);  // registered by an older version: add .txt
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
