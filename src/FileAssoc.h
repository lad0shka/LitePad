#pragma once
#include <string>

// Registers/unregisters HKCU file associations and Explorer "Open with LitePad" context menu (no UAC required).
bool RegisterFileAssociations();
bool UnregisterFileAssociations();

// Checks or toggles the Windows FILE_ATTRIBUTE_READONLY flag on disk.
bool IsFileReadOnly(const std::wstring& path);
bool ToggleFileReadOnlyAttr(const std::wstring& path);
