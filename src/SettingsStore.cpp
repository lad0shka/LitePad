#include "SettingsStore.h"
#include <shlobj.h>
#include <cstdio>

namespace litepad::settings {
namespace {

const wchar_t* kRegKey = L"Software\\LitePad";
const wchar_t* kIniSection = L"LitePad";

struct StorePaths {
    bool initialized = false;
    bool portable = false;
    std::wstring exeDir;
    std::wstring iniPath;
};

const StorePaths& GetStore() {
    static StorePaths s;
    if (!s.initialized) {
        s.initialized = true;
        wchar_t buf[MAX_PATH]{};
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        std::wstring p(buf);
        size_t sl = p.find_last_of(L"\\/");
        s.exeDir = (sl != std::wstring::npos) ? p.substr(0, sl) : L".";
        s.iniPath = s.exeDir + L"\\LitePad.ini";
        DWORD attr = GetFileAttributesW(s.iniPath.c_str());
        s.portable = (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
    }
    return s;
}

}  // namespace

bool IsPortable() {
    return GetStore().portable;
}

DWORD ReadDword(const wchar_t* name, DWORD defVal) {
    const auto& st = GetStore();
    if (st.portable) {
        return static_cast<DWORD>(GetPrivateProfileIntW(kIniSection, name, static_cast<INT>(defVal), st.iniPath.c_str()));
    }
    HKEY k = nullptr;
    DWORD val = defVal;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD sz = sizeof(val);
        RegQueryValueExW(k, name, nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &sz);
        RegCloseKey(k);
    }
    return val;
}

void WriteDword(const wchar_t* name, DWORD val) {
    const auto& st = GetStore();
    if (st.portable) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%lu", static_cast<unsigned long>(val));
        WritePrivateProfileStringW(kIniSection, name, buf, st.iniPath.c_str());
        return;
    }
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
        RegCloseKey(k);
    }
}

std::wstring ReadString(const wchar_t* name, const wchar_t* defVal) {
    const auto& st = GetStore();
    if (st.portable) {
        wchar_t buf[1024]{};
        GetPrivateProfileStringW(kIniSection, name, defVal ? defVal : L"", buf, 1024, st.iniPath.c_str());
        return buf;
    }
    HKEY k = nullptr;
    std::wstring out = defVal ? defVal : L"";
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[1024]{};
        DWORD sz = sizeof(buf);
        DWORD type = 0;
        if (RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ)) {
            out = buf;
        }
        RegCloseKey(k);
    }
    return out;
}

void WriteString(const wchar_t* name, const std::wstring& val) {
    const auto& st = GetStore();
    if (st.portable) {
        WritePrivateProfileStringW(kIniSection, name, val.c_str(), st.iniPath.c_str());
        return;
    }
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

std::wstring GetBackupDir() {
    const auto& st = GetStore();
    if (st.portable) {
        return st.exeDir + L"\\backups";
    }
    wchar_t appData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appData))) {
        return std::wstring(appData) + L"\\LitePad\\backups";
    }
    return st.exeDir + L"\\backups";
}

}  // namespace litepad::settings
