#pragma once
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <string>

// Registers Downlook with Windows for the current user (HKEY_CURRENT_USER) or for all users
// (HKEY_LOCAL_MACHINE, needs administrator rights), so that it can be chosen as the
// default app. Windows only lets the user make the final choice, in Settings.
namespace install {

inline const wchar_t* kProgId = L"Downlook.md";
inline const wchar_t* kExtensions[] = {L".md", L".markdown", L".mdown", L".mkd"};
inline const wchar_t* kTextProgId = L"Downlook.txt";
// Other formats Downlook can show: offered under "Open with", never taken over
inline const wchar_t* kTextExtensions[] = {L".txt", L".log", L".json", L".yaml", L".yml", L".toml", L".ini", L".cfg", L".conf",
                                           L".xml", L".csv", L".tsv", L".mmd", L".mermaid", L".diff", L".patch",
                                           L".s19", L".s28", L".s37", L".srec", L".sx", L".mot", L".hex", L".ihex", L".ihx", L".bin"};

inline std::wstring ExePath() {
    std::wstring s(32768, 0);
    s.resize(GetModuleFileNameW(nullptr, s.data(), (DWORD)s.size()));
    return s;
}

inline std::wstring Command() { return L"\"" + ExePath() + L"\" \"%1\""; }

inline bool Set(HKEY root, const std::wstring& key, PCWSTR name, const std::wstring& value) {
    return !RegSetKeyValueW(root, key.c_str(), name, REG_SZ, value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
}

enum class State { No, Yes, OtherLocation };

inline State GetState(HKEY root) {
    std::wstring cmd(33000, 0);
    DWORD size = (DWORD)(cmd.size() * sizeof(wchar_t));
    if (RegGetValueW(root, (std::wstring(L"Software\\Classes\\") + kProgId + L"\\shell\\open\\command").c_str(),
                     nullptr, RRF_RT_REG_SZ, nullptr, cmd.data(), &size)) return State::No;
    return _wcsicmp(cmd.c_str(), Command().c_str()) ? State::OtherLocation : State::Yes;
}

inline bool Register(HKEY root) {
    const std::wstring prog = std::wstring(L"Software\\Classes\\") + kProgId, caps = L"Software\\Downlook\\Capabilities";
    const std::wstring icon = L"\"" + ExePath() + L"\",0";
    bool ok = Set(root, prog, nullptr, L"Markdown document") && Set(root, prog + L"\\DefaultIcon", nullptr, icon) &&
              Set(root, prog + L"\\shell\\open\\command", nullptr, Command()) &&
              Set(root, caps, L"ApplicationName", L"Downlook") && Set(root, caps, L"ApplicationIcon", icon) &&
              Set(root, caps, L"ApplicationDescription", L"A small, fast Markdown viewer");
    for (auto e : kExtensions)
        ok = ok && Set(root, caps + L"\\FileAssociations", e, kProgId) &&
             Set(root, std::wstring(L"Software\\Classes\\") + e + L"\\OpenWithProgids", kProgId, L"");
    const std::wstring text = std::wstring(L"Software\\Classes\\") + kTextProgId;
    ok = ok && Set(root, text, nullptr, L"Text document") && Set(root, text + L"\\DefaultIcon", nullptr, icon) &&
         Set(root, text + L"\\shell\\open\\command", nullptr, Command());
    for (auto e : kTextExtensions)
        ok = ok && Set(root, caps + L"\\FileAssociations", e, kTextProgId) &&
             Set(root, std::wstring(L"Software\\Classes\\") + e + L"\\OpenWithProgids", kTextProgId, L"");
    ok = ok && Set(root, L"Software\\RegisteredApplications", L"Downlook", caps);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

inline void Unregister(HKEY root) {
    RegDeleteKeyValueW(root, L"Software\\RegisteredApplications", L"Downlook");
    RegDeleteTreeW(root, L"Software\\Downlook\\Capabilities");
    for (auto e : kExtensions)
        RegDeleteKeyValueW(root, (std::wstring(L"Software\\Classes\\") + e + L"\\OpenWithProgids").c_str(), kProgId);
    RegDeleteTreeW(root, (std::wstring(L"Software\\Classes\\") + kProgId).c_str());
    for (auto e : kTextExtensions)
        RegDeleteKeyValueW(root, (std::wstring(L"Software\\Classes\\") + e + L"\\OpenWithProgids").c_str(), kTextProgId);
    RegDeleteTreeW(root, (std::wstring(L"Software\\Classes\\") + kTextProgId).c_str());
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

inline std::string Escape(const std::wstring& w) {
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0), out;
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
    for (char c : s) out += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : std::string(1, c);
    return out;
}

// Asks Windows which program opens .md files, so this is what a double-click really does.
inline std::string CurrentProgram() {
    auto ask = [](ASSOCSTR what) {
        wchar_t s[2048];
        DWORD n = ARRAYSIZE(s);
        return SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, what, L".md", L"open", s, &n)) ? std::wstring(s) : std::wstring();
    };
    std::wstring exe = ask(ASSOCSTR_EXECUTABLE);
    if (exe.empty()) exe = ask(ASSOCSTR_FRIENDLYAPPNAME);  // store apps have no exe path
    if (exe.empty() || !_wcsicmp(PathFindFileNameW(exe.c_str()), L"OpenWith.exe"))
        return "<p>No program is chosen for <code>.md</code> files.</p>";
    if (!_wcsicmp(exe.c_str(), ExePath().c_str()))
        return "<p>&#10003; <code>.md</code> files open with this copy of Downlook:<br><code>" + Escape(exe) + "</code></p>";
    return "<p><code>.md</code> files now open with:<br><code>" + Escape(exe) + "</code></p>";
}

// Registrations from before Downlook could show other formats lack them.
inline bool HasText(HKEY root) {
    return !RegGetValueW(root, L"Software\\Downlook\\Capabilities\\FileAssociations", L".s19", RRF_RT_REG_SZ, nullptr, nullptr, nullptr);
}

// "View with Downlook" in the right-click menu of every file, for the current user.
// On Windows 11 it is under "Show more options", like the entries of other programs that are not store apps.
inline const wchar_t* kMenuKey = L"Software\\Classes\\*\\shell\\Downlook";

inline State MenuState() {
    std::wstring cmd(33000, 0);
    DWORD size = (DWORD)(cmd.size() * sizeof(wchar_t));
    if (RegGetValueW(HKEY_CURRENT_USER, (std::wstring(kMenuKey) + L"\\command").c_str(), nullptr, RRF_RT_REG_SZ, nullptr, cmd.data(), &size))
        return State::No;
    return _wcsicmp(cmd.c_str(), Command().c_str()) ? State::OtherLocation : State::Yes;
}

inline bool AddMenu() {
    const std::wstring key = kMenuKey;
    return Set(HKEY_CURRENT_USER, key, nullptr, L"View with Downlook") &&
           Set(HKEY_CURRENT_USER, key, L"Icon", L"\"" + ExePath() + L"\",0") &&
           Set(HKEY_CURRENT_USER, key + L"\\command", nullptr, Command());
}

inline void RemoveMenu() { RegDeleteTreeW(HKEY_CURRENT_USER, kMenuKey); }

inline std::string MenuHtml() {
    std::string s = "<p>Adds <b>View with Downlook</b> to the right-click menu of every file in Explorer, "
                    "so that any file can be opened here. On Windows 11 it is under <b>Show more options</b>.</p><p>";
    switch (MenuState()) {
    case State::Yes:
        return s + "&#10003; It is in the menu.</p><p><a class=\"mdv-button\" href=\"/__menu_remove__\">Remove from the menu</a></p>";
    case State::OtherLocation:
        return s + "It is in the menu, for a copy of Downlook in another folder.</p><p>"
                   "<a class=\"mdv-button\" href=\"/__menu_add__\">Use this copy instead</a> "
                   "<a class=\"mdv-button\" href=\"/__menu_remove__\">Remove from the menu</a></p>";
    default:
        return s + "</p><p><a class=\"mdv-button\" href=\"/__menu_add__\">Add to the menu</a></p>";
    }
}

// True if this copy was registered for all users by the installer.
inline bool ForAllUsers() {
    return GetState(HKEY_CURRENT_USER) == State::No && GetState(HKEY_LOCAL_MACHINE) == State::Yes;
}

// The status and buttons on the built-in page.
inline std::string Html() {
    const std::string now = "<h3>Status</h3>" + CurrentProgram();
    const char* reg = "<a class=\"mdv-button\" href=\"/__register__\">";
    const char* del = " <a class=\"mdv-button\" href=\"/__unregister__\">Remove registration</a>";
    if (ForAllUsers())
        return now + std::string("<p>&#10003; Downlook is installed for all users.</p><p>") + reg + "Open Windows Settings</a></p>";
    switch (GetState(HKEY_CURRENT_USER)) {
    case State::Yes:
        return now + std::string("<p>&#10003; Downlook is registered in Windows.</p><p>") + reg + "Open Windows Settings</a>" + del + "</p>"
               "<p>If you remove the registration, Windows may open .md files with another program. You can choose which one in Windows Settings.</p>";
    case State::OtherLocation:
        return now + std::string("<p>Downlook is registered in Windows from another folder.</p><p>") + reg + "Use this copy instead</a>" + del + "</p>";
    default:
        return now + std::string("<p>") + reg + "Register Downlook</a></p>";
    }
}

}  // namespace install
