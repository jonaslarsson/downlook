#include <windows.h>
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
#include "WebView2.h"
#include "md4c-html.h"
#include "copy.h"
#include "install.h"
#include "toc.h"

using namespace Microsoft::WRL;
namespace fs = std::filesystem;

static const wchar_t* kHost = L"https://doc.example/";
static const UINT kFolderChanged = WM_APP + 1;
static const UINT kRevealFile = WM_APP + 2;
static const UINT kRegister = WM_APP + 3;
static fs::path g_file;  // empty: the built-in README is shown
static bool g_dark;
static std::string g_html;
static HWND g_wnd;
static double g_windowMs;
static ComPtr<ICoreWebView2Environment> g_env;
static ComPtr<ICoreWebView2Controller> g_controller;
static ComPtr<ICoreWebView2> g_view;

static const wchar_t* kTogglePage = L"https://doc.example/__toggle_index__";
static const wchar_t* kCopyPage = L"https://doc.example/__copy__/";
static const wchar_t* kReadmePage = L"https://doc.example/__readme__";
static const wchar_t* kRegKey = L"Software\\Downlook";
static bool g_toc = true;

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
            std::string text;
            for (char c : md.substr(start, p - start))
                text += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : std::string(1, c);
            md.erase(0, std::min(eol + 1, md.size()));
            return "<pre class=\"front-matter\">" + text + "</pre>";
        }
        if (p == start && line.find(':') == std::string::npos) return {};  // a plain divider, not front matter
        p = eol + 1;
    }
    return {};
}

// Returns false if the file could not be read.
static bool Render() {
    static const std::string head = kHead + Resource(9) + Resource(1) + "</style></head><body>";
    std::string md;
    bool ok = true;
    if (g_file.empty()) {
        md = Resource(11);
    } else {
        std::ifstream in(g_file, std::ios::binary);
        ok = in.is_open();
        md.assign(std::istreambuf_iterator<char>(in), {});
    }
    if (!ok) {
        if (!g_html.empty()) return false;  // keep showing the last good version
        md = "# Could not open the file";
    }
    std::string body = TakeFrontMatter(md);
    md_html(md.data(), (MD_SIZE)md.size(),
        [](const MD_CHAR* s, MD_SIZE n, void* p) { static_cast<std::string*>(p)->append(s, n); },
        &body, MD_DIALECT_GITHUB | MD_FLAG_LATEXMATHSPANS, MD_HTML_FLAG_SKIP_UTF8_BOM);
    if (g_file.empty()) {
        static const std::string mark = "<!-- register buttons -->";
        if (size_t at = body.find(mark); at != std::string::npos) body.replace(at, mark.size(), install::Html());
    }
    std::string links = toc::Build(body);
    body = copybutton::Add(body);
    g_html = head;
    if (!links.empty())
        g_html += "<a id=\"mdv-toggle\" href=\"/__toggle_index__\" title=\"Show or hide the index (F9)\">&#9776;</a>"
                  "<nav id=\"mdv-toc\">" + links + "</nav>";
    g_html += "<main>" + body + "</main></body></html>";
    return ok;
}

static void ToggleIndex() {
    g_toc = !g_toc;
    DWORD v = g_toc;
    RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, L"ShowIndex", REG_DWORD, &v, sizeof v);
    g_view->ExecuteScript(g_toc ? L"document.documentElement.classList.add('toc')"
                                : L"document.documentElement.classList.remove('toc')", nullptr);
}

static std::wstring Wide(const std::string& s) {
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}

// Runs our own scripts on the page; the Content-Security-Policy blocks scripts in the document itself.
// Page scripting is off completely unless the document has a diagram, since Mermaid needs timers.
static void Enhance() {
    if (g_html.find("class=\"language-") != std::string::npos) {
        static const std::wstring js = Wide(Resource(2) + "\n" + Resource(3));
        g_view->ExecuteScript(js.c_str(), nullptr);
    }
    if (g_html.find("<x-equation") != std::string::npos || g_html.find("class=\"language-math\"") != std::string::npos) {
        static const std::wstring js = Wide(Resource(7) + "\n" + Resource(8));
        g_view->ExecuteScript(js.c_str(), nullptr);
    }
    if (g_html.find("class=\"language-mermaid\"") != std::string::npos) {
        static const std::wstring js = Wide(Resource(4) + "\n" + Resource(5));
        g_view->ExecuteScript(js.c_str(), nullptr);
    }
}

static bool SetClipboard(const std::wstring& text) {
    std::wstring s;
    for (wchar_t c : text) {
        if (c == L'\n' && (s.empty() || s.back() != L'\r')) s += L'\r';
        s += c;
    }
    if (s.ends_with(L"\r\n")) s.resize(s.size() - 2);
    if (!OpenClipboard(g_wnd)) return false;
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

static void SetCopyLabel(const std::wstring& id, PCWSTR label) {
    g_view->ExecuteScript((L"document.querySelector('#mdv-code-" + id + L" > .mdv-copy').textContent='" + label + L"'").c_str(), nullptr);
}

// Copies code block number `id` to the clipboard.
static std::wstring g_copied;
static void CopyCode(const std::wstring& id) {
    ComPtr<ICoreWebView2_21> v21;
    if (id.empty() || id.find_first_not_of(L"0123456789") != std::wstring::npos || FAILED(g_view.As(&v21))) return;
    v21->ExecuteScriptWithResult((L"document.querySelector('#mdv-code-" + id + L" > pre').textContent").c_str(),
        Callback<ICoreWebView2ExecuteScriptWithResultCompletedHandler>([id](HRESULT hr, ICoreWebView2ExecuteScriptResult* r) -> HRESULT {
            if (FAILED(hr) || !r) return S_OK;
            LPWSTR text = nullptr;
            BOOL isString = FALSE;
            if (FAILED(r->TryGetResultAsString(&text, &isString))) return S_OK;
            if (isString) {
                if (!g_copied.empty()) SetCopyLabel(g_copied, L"Copy");
                g_copied = id;
                SetCopyLabel(id, SetClipboard(text) ? L"Copied" : L"Failed");
                SetTimer(g_wnd, 2, 1500, nullptr);
            }
            CoTaskMemFree(text);
            return S_OK;
        }).Get());
}

// Opens the license notices built into the program, as a text file.
static void ShowNotices() {
    std::error_code ec;
    fs::path file = fs::temp_directory_path(ec) / L"Downlook licenses.txt";
    std::string text = Resource(10);
    std::ofstream(file, std::ios::binary).write(text.data(), text.size());
    ShellExecuteW(g_wnd, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static void ChangeRegistration(bool add) {
    if (!add) {
        install::Unregister(HKEY_CURRENT_USER);
    } else if (!install::ForAllUsers() && !install::Register(HKEY_CURRENT_USER)) {
        MessageBoxW(g_wnd, L"Downlook could not be registered.", L"Downlook", MB_ICONERROR);
    } else if (!GetEnvironmentVariableW(L"MDV_BENCH", nullptr, 0)) {
        ShellExecuteW(g_wnd, L"open", install::ForAllUsers() ? L"ms-settings:defaultapps?registeredAppMachine=Downlook"
                                                             : L"ms-settings:defaultapps?registeredAppUser=Downlook", nullptr, nullptr, SW_SHOWNORMAL);
    }
    Render();
    g_view->Reload();
}

static void SavePlacement() {
    WINDOWPLACEMENT p{sizeof p};
    if (GetWindowPlacement(g_wnd, &p))
        RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, L"Window", REG_BINARY, &p, sizeof p);
}

// Shows the window where it was last time, or a bit lower if another viewer is already there.
static void ShowPlaced(int show) {
    WINDOWPLACEMENT p{};
    DWORD size = sizeof p;
    if (RegGetValueW(HKEY_CURRENT_USER, kRegKey, L"Window", RRF_RT_REG_BINARY, nullptr, &p, &size) || size != sizeof p ||
        p.length != sizeof p || p.rcNormalPosition.right - p.rcNormalPosition.left < 200 ||
        p.rcNormalPosition.bottom - p.rcNormalPosition.top < 150 || !MonitorFromRect(&p.rcNormalPosition, MONITOR_DEFAULTTONULL)) {
        ShowWindow(g_wnd, show);
        return;
    }
    for (bool moved = true; moved;) {
        moved = false;
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"Downlook", nullptr));) {
            WINDOWPLACEMENT o{sizeof o};
            if (w == g_wnd || !IsWindowVisible(w) || !GetWindowPlacement(w, &o)) continue;
            if (o.rcNormalPosition.left == p.rcNormalPosition.left && o.rcNormalPosition.top == p.rcNormalPosition.top) {
                int d = MulDiv(30, GetDpiForWindow(g_wnd), 96);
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
    SetWindowPlacement(g_wnd, &p);
}

// Tells the window whenever something in the document's folder changes.
static DWORD WINAPI WatchFolder(void* folder) {
    HANDLE h = FindFirstChangeNotificationW(((fs::path*)folder)->c_str(), FALSE,
        FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE);
    if (h == INVALID_HANDLE_VALUE) return 1;
    while (WaitForSingleObject(h, INFINITE) == WAIT_OBJECT_0) {
        PostMessageW(g_wnd, kFolderChanged, 0, 0);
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
    MessageBoxW(g_wnd, msg, L"Downlook", MB_ICONERROR);
    DestroyWindow(g_wnd);
}

static void OpenExternal(PCWSTR uri) {
    if (!_wcsnicmp(uri, L"https://", 8) || !_wcsnicmp(uri, L"http://", 7) || !_wcsnicmp(uri, L"mailto:", 7))
        ShellExecuteW(g_wnd, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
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

// The reverse of FileUrl; empty if the URL is not an allowed file.
// Network paths are only allowed on the document's own share, so that a document
// cannot make Windows contact (and sign in to) some other server.
static fs::path LocalFile(const std::wstring& uri) {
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
    if (unc) {
        auto share = [](const fs::path& f) { return f.root_name() / *f.relative_path().begin(); };
        if (p.relative_path().empty() || g_file.relative_path().empty() ||
            _wcsicmp(share(p).c_str(), share(g_file).c_str())) return {};
    }
    return p;
}

static bool IsMarkdown(const fs::path& p) {
    for (auto e : {L".md", L".markdown", L".mdown", L".mkd"})
        if (!_wcsicmp(p.extension().c_str(), e)) return true;
    return false;
}

static void UpdateScriptSetting() {
    ComPtr<ICoreWebView2Settings> settings;
    if (g_view && SUCCEEDED(g_view->get_Settings(&settings)))
        settings->put_IsScriptEnabled(g_html.find("class=\"language-mermaid\"") != std::string::npos);
}

static void SetFile(const fs::path& file) {
    static std::set<std::wstring> watched;
    g_file = file;
    g_html.clear();
    SetWindowTextW(g_wnd, g_file.empty() ? L"Downlook" : g_file.filename().c_str());
    if (!g_file.empty() && watched.insert(g_file.parent_path()).second) {
        auto* folder = new fs::path(g_file.parent_path());
        if (HANDLE h = CreateThread(nullptr, 0, WatchFolder, folder, 0, nullptr)) CloseHandle(h);
    }
    Render();
}

// Handles a click on a link to a file that the viewer does not show itself.
// The file is shown in Explorer and never run, since it could be a program.
static void RevealFile(const fs::path& p) {
    if (PIDLIST_ABSOLUTE id = ILCreateFromPathW(p.c_str())) {
        SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
        ILFree(id);
    } else {
        MessageBoxW(g_wnd, (L"File not found:\n" + p.wstring()).c_str(), L"Downlook", MB_ICONINFORMATION);
    }
}

static void SetupView() {
    RECT r; GetClientRect(g_wnd, &r);
    g_controller->put_Bounds(r);
    ComPtr<ICoreWebView2Controller2> c2;
    if (SUCCEEDED(g_controller.As(&c2)))
        c2->put_DefaultBackgroundColor(g_dark ? COREWEBVIEW2_COLOR{255, 30, 30, 30} : COREWEBVIEW2_COLOR{255, 255, 255, 255});
    ComPtr<ICoreWebView2Settings> settings;
    g_view->get_Settings(&settings);
    UpdateScriptSetting();
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);

    EventRegistrationToken t;
    g_view->AddWebResourceRequestedFilter(L"https://doc.example/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    g_view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
        [](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) -> HRESULT {
            ComPtr<ICoreWebView2WebResourceRequest> req;
            a->get_Request(&req);
            LPWSTR raw; req->get_Uri(&raw);
            std::wstring uri = raw;
            CoTaskMemFree(raw);
            uri.resize(std::min(uri.size(), uri.find_first_of(L"?#")));
            ComPtr<IStream> s;
            int status = 404;
            PCWSTR headers = L"";
            fs::path p = LocalFile(uri);
            COREWEBVIEW2_WEB_RESOURCE_CONTEXT context;
            a->get_ResourceContext(&context);
            if (context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT) {
                Stage("request");
                std::string page = (g_toc ? "<!doctype html><html class=\"toc\">" : "<!doctype html><html>") + g_html;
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
        }).Get(), &t);
    g_view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
            LPWSTR uri; a->get_Uri(&uri);
            BOOL user = FALSE; a->get_IsUserInitiated(&user);
            fs::path p = LocalFile(uri);
            std::error_code ec;
            bool readme = !std::wstring(uri).substr(0, wcscspn(uri, L"?#")).compare(kReadmePage);
            if (readme ? g_file.empty() : !p.empty() && !_wcsicmp(p.c_str(), g_file.c_str())) {
                // reload, or a link within the page
            } else if (readme) {
                SetFile({});
                UpdateScriptSetting();
            } else if (IsMarkdown(p) && fs::is_regular_file(p, ec)) {
                SetFile(p);
                UpdateScriptSetting();
            } else {
                a->put_Cancel(TRUE);
                size_t copy = wcslen(kCopyPage);
                if (user && !wcscmp(uri, kTogglePage)) ToggleIndex();
                else if (user && (!wcscmp(uri, L"https://doc.example/LICENSE") ||
                                  !wcscmp(uri, L"https://doc.example/THIRD_PARTY_NOTICES.txt"))) ShowNotices();  // links in the built-in README
                // Only the built-in page may do this, never a document
                else if (user && g_file.empty() && !wcscmp(uri, L"https://doc.example/__register__")) PostMessageW(g_wnd, kRegister, 1, 0);
                else if (user && g_file.empty() && !wcscmp(uri, L"https://doc.example/__unregister__")) PostMessageW(g_wnd, kRegister, 0, 0);
                else if (user && !wcsncmp(uri, kCopyPage, copy)) CopyCode(uri + copy);
                else if (user && !p.empty()) PostMessageW(g_wnd, kRevealFile, 0, (LPARAM)new fs::path(p));
                else if (user) OpenExternal(uri);
            }
            CoTaskMemFree(uri);
            return S_OK;
        }).Get(), &t);
    g_view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
            a->put_Handled(TRUE);
            BOOL user = FALSE; a->get_IsUserInitiated(&user);
            LPWSTR uri; a->get_Uri(&uri);
            fs::path p = LocalFile(uri);
            std::error_code ec;
            if (user && IsMarkdown(p) && fs::is_regular_file(p, ec)) {  // Ctrl+click or middle click
                wchar_t exe[MAX_PATH];
                GetModuleFileNameW(nullptr, exe, MAX_PATH);
                ShellExecuteW(g_wnd, L"open", exe, (L"\"" + p.wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            } else if (user && !p.empty()) {
                PostMessageW(g_wnd, kRevealFile, 0, (LPARAM)new fs::path(p));
            } else if (user) {
                OpenExternal(uri);
            }
            CoTaskMemFree(uri);
            return S_OK;
        }).Get(), &t);
    g_controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
        [](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a) -> HRESULT {
            UINT key; a->get_VirtualKey(&key);
            COREWEBVIEW2_KEY_EVENT_KIND kind; a->get_KeyEventKind(&kind);
            if (key == VK_ESCAPE && kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) {
                a->put_Handled(TRUE);
                PostMessageW(g_wnd, WM_CLOSE, 0, 0);
            }
            if (key == VK_F1 && kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) {
                a->put_Handled(TRUE);
                ShowNotices();
            }
            if (key == VK_F9 && kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) {
                a->put_Handled(TRUE);
                ToggleIndex();
            }
            return S_OK;
        }).Get(), &t);
    ComPtr<ICoreWebView2_2> v2;
    if (SUCCEEDED(g_view.As(&v2)))
        v2->add_DOMContentLoaded(Callback<ICoreWebView2DOMContentLoadedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2DOMContentLoadedEventArgs*) -> HRESULT { Stage("dom"); Enhance(); Stage("enhanced"); return S_OK; }).Get(), &t);
    g_view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
            wchar_t log[MAX_PATH];
            if (GetEnvironmentVariableW(L"MDV_BENCH", log, MAX_PATH)) {
                BOOL ok = FALSE; a->get_IsSuccess(&ok);
                std::ofstream(log, std::ios::app) << "ok=" << ok << " window=" << g_windowMs << " content=" << MsSinceProcessStart() << g_stages << "\n";
                if (!GetEnvironmentVariableW(L"MDV_STAY", log, MAX_PATH)) PostMessageW(g_wnd, WM_CLOSE, 0, 0);
            }
            g_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return S_OK;
        }).Get(), &t);
    Stage("navigate");
    g_view->Navigate(g_file.empty() ? kReadmePage : FileUrl(g_file).c_str());
}

static LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SIZE:
        if (g_controller) g_controller->put_Bounds({0, 0, LOWORD(lp), HIWORD(lp)});
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && g_file.empty() && g_view) SetTimer(w, 1, 100, nullptr);  // back from Settings
        break;
    case kFolderChanged:
        SetTimer(w, 1, 100, nullptr);  // wait until writing settles
        return 0;
    case kRevealFile: {
        std::unique_ptr<fs::path> p((fs::path*)lp);
        RevealFile(*p);
        return 0;
    }
    case kRegister:
        ChangeRegistration(wp != 0);
        return 0;
    case WM_TIMER: {
        KillTimer(w, wp);
        if (wp == 2) {
            SetCopyLabel(g_copied, L"Copy");
            g_copied.clear();
            return 0;
        }
        std::string old = g_html;
        if (Render() && g_html != old && g_view) {
            UpdateScriptSetting();
            g_view->Reload();
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        SavePlacement();
        if (g_controller) g_controller->Close();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    int argc; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::error_code ec;
    // Used by the installer
    if (argc == 2 && !wcscmp(argv[1], L"--register")) return install::Register(HKEY_CURRENT_USER) ? 0 : 1;
    if (argc == 2 && !wcscmp(argv[1], L"--register-all")) return install::Register(HKEY_LOCAL_MACHINE) ? 0 : 1;
    if (argc == 2 && !wcscmp(argv[1], L"--unregister")) {
        if (install::GetState(HKEY_CURRENT_USER) == install::State::Yes) install::Unregister(HKEY_CURRENT_USER);  // leave other copies alone
        return 0;
    }
    if (argc == 2 && !wcscmp(argv[1], L"--unregister-all")) {
        if (install::GetState(HKEY_LOCAL_MACHINE) == install::State::Yes) install::Unregister(HKEY_LOCAL_MACHINE);
        return 0;
    }
    if (argc > 1) g_file = fs::absolute(argv[1], ec).lexically_normal();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    BOOL dark = g_dark = DarkMode();
    DWORD showIndex = 1, size = sizeof showIndex;
    RegGetValueW(HKEY_CURRENT_USER, kRegKey, L"ShowIndex", RRF_RT_REG_DWORD, nullptr, &showIndex, &size);
    g_toc = showIndex != 0;
    WNDCLASSW wc{};
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = L"Downlook";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(g_dark ? RGB(30, 30, 30) : RGB(255, 255, 255));
    RegisterClassW(&wc);
    UINT dpi = GetDpiForSystem();
    g_wnd = CreateWindowW(wc.lpszClassName, L"Downlook", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        MulDiv(1200, dpi, 96), MulDiv(800, dpi, 96), nullptr, nullptr, inst, nullptr);
    DwmSetWindowAttribute(g_wnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    ShowPlaced(show); UpdateWindow(g_wnd);
    g_windowMs = MsSinceProcessStart();

    wchar_t data[MAX_PATH];
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, data);
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, (fs::path(data) / L"Downlook").c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            if (FAILED(hr)) { Fail(hr); return hr; }
            Stage("env");
            g_env = env;
            return env->CreateCoreWebView2Controller(g_wnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                    if (FAILED(hr)) { if (hr != E_ABORT) Fail(hr); return hr; }
                    Stage("controller");
                    g_controller = c;
                    c->get_CoreWebView2(&g_view);
                    SetupView();
                    return S_OK;
                }).Get());
        }).Get());
    if (FAILED(hr)) Fail(hr);
    SetFile(g_file);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
