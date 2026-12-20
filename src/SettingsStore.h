#pragma once
#include <windows.h>
#include <string>

namespace litepad::settings {

bool IsPortable();
DWORD ReadDword(const wchar_t* name, DWORD defVal);
void WriteDword(const wchar_t* name, DWORD val);
std::wstring ReadString(const wchar_t* name, const wchar_t* defVal = L"");
void WriteString(const wchar_t* name, const std::wstring& val);
std::wstring GetBackupDir();

}  // namespace litepad::settings
