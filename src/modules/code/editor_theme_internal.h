// editor_theme_internal.h - shared by editor_theme.cpp (VS Code files, in elfilescode.dll) and editor_theme_builtin.cpp.
#pragma once
#include "editor_theme.h"

inline uint32_t with_alpha_et(uint32_t c, uint32_t a) { return (c & 0x00FFFFFFu) | ((a & 0xFFu) << 24); }
void fill_default_tokens(EditorTheme& t, bool dark, uint32_t fg);   // editor_theme_builtin.cpp
