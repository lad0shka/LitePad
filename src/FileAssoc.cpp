#include "FileAssoc.h"
#include <windows.h>
#include <shlobj.h>
#include <cwchar>

namespace {

bool RegSetStr(HKEY root, const wchar_t* subKey, const wchar_t* valName, const std::wstring& val) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(root, subKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(k, valName, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(val.c_str()),
                            static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

const wchar_t* kDefaultExts[] = {
    L".txt", L".log", L".md", L".ini", L".cfg", L".conf", L".toml",
    L".xml", L".xsd", L".xsl", L".config",
    L".py", L".pyw", L".pyi",
    L".c", L".cpp", L".cc", L".h", L".hpp", L".cs", L".java",
    L".js", L".ts", L".jsx", L".tsx", L".json", L".lua",
    L".css", L".sql", L".yml", L".yaml", L".sh", L".go", L".rs"
};

const wchar_t* kOpenWithOnlyExts[] = {
    L".html", L".htm", L".svg"
};

const wchar_t* kNeverAssocExts[] = {
    L".bat", L".cmd", L".ps1", L".psm1", L".reg"
};

void CleanupExtAssoc(const wchar_t* ext) {
    std::wstring extKey = std::wstring(L"Software\\Classes\\") + ext;
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, extKey.c_str(), 0, KEY_READ | KEY_WRITE, &hk) == ERROR_SUCCESS) {
        wchar_t cur[256]{};
        DWORD cb = sizeof(cur);
        if (RegQueryValueExW(hk, nullptr, nullptr, nullptr, reinterpret_cast<LPBYTE>(cur), &cb) == ERROR_SUCCESS &&
            wcscmp(cur, L"LitePad.File") == 0) {
            wchar_t bak[256]{};
            DWORD cbBak = sizeof(bak);
            if (RegQueryValueExW(hk, L"LitePadBackup", nullptr, nullptr, reinterpret_cast<LPBYTE>(bak), &cbBak) == ERROR_SUCCESS && bak[0]) {
                RegSetValueExW(hk, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(bak),
                               static_cast<DWORD>((wcslen(bak) + 1) * sizeof(wchar_t)));
            } else {
                RegDeleteValueW(hk, nullptr);
            }
        }
        RegDeleteValueW(hk, L"LitePadBackup");
        RegCloseKey(hk);
    }

    std::wstring owKey = extKey + L"\\OpenWithProgids";
    HKEY hOw = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, owKey.c_str(), 0, KEY_WRITE, &hOw) == ERROR_SUCCESS) {
        RegDeleteValueW(hOw, L"LitePad.File");
        RegCloseKey(hOw);
    }
    RegDeleteKeyW(HKEY_CURRENT_USER, owKey.c_str());
    RegDeleteKeyW(HKEY_CURRENT_USER, extKey.c_str());

    HKEY hSup = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\LitePad.exe\\SupportedTypes", 0, KEY_WRITE, &hSup) == ERROR_SUCCESS) {
        RegDeleteValueW(hSup, ext);
        RegCloseKey(hSup);
    }
}

} // namespace

bool RegisterFileAssociations() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring exe(exePath);
    std::wstring cmd = L"\"" + exe + L"\" \"%1\"";
    std::wstring icon = L"\"" + exe + L"\",0";

    if (!RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\LitePad.File", nullptr, L"LitePad Document")) return false;
    RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\LitePad.File\\DefaultIcon", nullptr, icon);
    RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\LitePad.File\\shell\\open\\command", nullptr, cmd);

    RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\LitePad.exe", L"FriendlyAppName", L"LitePad");
    RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\LitePad.exe\\shell\\open\\command", nullptr, cmd);

    RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\*\\shell\\OpenWithLitePad", nullptr, L"Open with LitePad");
    RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\*\\shell\\OpenWithLitePad", L"Icon", icon);
    RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\*\\shell\\OpenWithLitePad\\command", nullptr, cmd);

    for (const wchar_t* ext : kDefaultExts) {
        std::wstring extKey = std::wstring(L"Software\\Classes\\") + ext;
        std::wstring owKey = extKey + L"\\OpenWithProgids";
        RegSetStr(HKEY_CURRENT_USER, owKey.c_str(), L"LitePad.File", L"");
        RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\LitePad.exe\\SupportedTypes", ext, L"");

        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, extKey.c_str(), 0, KEY_READ, &hk) == ERROR_SUCCESS) {
            wchar_t prev[256]{};
            DWORD cb = sizeof(prev);
            if (RegQueryValueExW(hk, nullptr, nullptr, nullptr, reinterpret_cast<LPBYTE>(prev), &cb) == ERROR_SUCCESS &&
                prev[0] && wcscmp(prev, L"LitePad.File") != 0) {
                RegSetStr(HKEY_CURRENT_USER, extKey.c_str(), L"LitePadBackup", prev);
            }
            RegCloseKey(hk);
        }
        RegSetStr(HKEY_CURRENT_USER, extKey.c_str(), nullptr, L"LitePad.File");
    }

    for (const wchar_t* ext : kOpenWithOnlyExts) {
        std::wstring owKey = std::wstring(L"Software\\Classes\\") + ext + L"\\OpenWithProgids";
        RegSetStr(HKEY_CURRENT_USER, owKey.c_str(), L"LitePad.File", L"");
        RegSetStr(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\LitePad.exe\\SupportedTypes", ext, L"");
    }

    for (const wchar_t* ext : kNeverAssocExts) {
        CleanupExtAssoc(ext);
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

bool UnregisterFileAssociations() {
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\LitePad.File");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\LitePad.exe");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\*\\shell\\OpenWithLitePad");

    for (const wchar_t* ext : kDefaultExts) CleanupExtAssoc(ext);
    for (const wchar_t* ext : kOpenWithOnlyExts) CleanupExtAssoc(ext);
    for (const wchar_t* ext : kNeverAssocExts) CleanupExtAssoc(ext);

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

bool IsFileReadOnly(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_READONLY) != 0);
}

bool ToggleFileReadOnlyAttr(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return false;
    if (attr & FILE_ATTRIBUTE_READONLY) attr &= ~FILE_ATTRIBUTE_READONLY;
    else attr |= FILE_ATTRIBUTE_READONLY;
    return SetFileAttributesW(path.c_str(), attr) != 0;
}
