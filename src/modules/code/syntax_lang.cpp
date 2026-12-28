// syntax_lang.cpp - the language of a file by its extension and of a code block by its name. Stays in the program: Markdown is told by it, with or
// without elfilescode.dll.
#include "syntax.h"
#include "text_doc.h"

#include <initializer_list>

namespace {

wchar_t lower_ch(wchar_t c) {
    if (c >= L'A' && c <= L'Z') return static_cast<wchar_t>(c + (L'a' - L'A'));
    return c;
}

struct FileKind {
    const wchar_t* ext;    // between spaces; with a dot in front: the whole name of the file
    const wchar_t* name;
    TextComment comment;
};

const TextComment kSlashes = {L"//", L"/*", L"*/"}, kHash = {L"#", L"", L""}, kSemicolon = {L";", L"", L""},
                  kDashes = {L"--", L"", L""}, kTags = {L"", L"<!--", L"-->"}, kNoComment = {};

const FileKind kKinds[] = {
    {L" c ", L"C", kSlashes}, {L" h cpp cc cxx hpp hh hxx inl ", L"C++", kSlashes}, {L" cs ", L"C#", kSlashes},
    {L" java ", L"Java", kSlashes}, {L" go ", L"Go", kSlashes}, {L" rs ", L"Rust", kSlashes},
    {L" swift ", L"Swift", kSlashes}, {L" kt kts ", L"Kotlin", kSlashes},
    {L" hlsl fx ", L"HLSL", kSlashes}, {L" glsl vert frag ", L"GLSL", kSlashes}, {L" m mm ", L"Objective-C", kSlashes},
    {L" dart ", L"Dart", kSlashes}, {L" scala ", L"Scala", kSlashes}, {L" zig ", L"Zig", kSlashes},
    {L" js mjs cjs jsx ", L"JavaScript", kSlashes}, {L" ts tsx ", L"TypeScript", kSlashes},
    {L" py pyw pyi ", L"Python", kHash}, {L" sh bash zsh ", L"Shell", kHash}, {L" ps1 psm1 psd1 ", L"PowerShell", kHash},
    {L" bat cmd ", L"Batch", {L"rem", L"", L""}}, {L" ini cfg reg ", L"INI", kSemicolon},
    {L" conf properties editorconfig gitconfig env ", L"Settings", kHash}, {L" toml ", L"TOML", kHash},
    {L" yaml yml ", L"YAML", kHash}, {L" json geojson ", L"JSON", kNoComment}, {L" jsonc ", L"JSON", kSlashes},
    {L" xml xaml csproj vcxproj props targets plist resx ", L"XML", kTags}, {L" html htm xhtml ", L"HTML", kTags},
    {L" svg ", L"SVG", kTags}, {L" css ", L"CSS", {L"", L"/*", L"*/"}}, {L" scss ", L"SCSS", kSlashes},
    {L" less ", L"Less", kSlashes}, {L" sql ", L"SQL", kDashes}, {L" lua ", L"Lua", kDashes},
    {L" md markdown ", L"Markdown", kNoComment}, {L" cmake .cmakelists.txt ", L"CMake", kHash},
    {L" .makefile mk ", L"Makefile", kHash}, {L" .dockerfile ", L"Dockerfile", kHash},
    {L" gitignore gitattributes dockerignore ", L"Text", kHash}, {L" csv ", L"CSV", kNoComment}, {L" log ", L"Log", kNoComment},
};

const FileKind* kind_of(const std::wstring& path) {
    std::wstring name = path.substr(path.find_last_of(L"\\/") + 1);
    for (wchar_t& c : name) c = lower_ch(c);
    if (name.find(L' ') != std::wstring::npos) name = name.substr(name.rfind(L' ') + 1);   // the list is told apart by spaces
    const std::wstring whole = L" ." + name + L" ";
    const size_t dot = name.rfind(L'.');
    const std::wstring ext = dot == std::wstring::npos ? std::wstring() : L" " + name.substr(dot + 1) + L" ";
    for (const FileKind& k : kKinds) {
        if (std::wstring(k.ext).find(whole) != std::wstring::npos) return &k;
    }
    for (const FileKind& k : kKinds) {
        if (ext.size() > 2 && std::wstring(k.ext).find(ext) != std::wstring::npos) return &k;
    }
    return nullptr;
}

}  // namespace

TextComment syn_comment_for_path(const std::wstring& path) {
    const FileKind* k = kind_of(path);
    return k ? k->comment : TextComment();
}

const wchar_t* syn_name_for_path(const std::wstring& path) {
    const FileKind* k = kind_of(path);
    return k ? k->name : L"Text";
}

SynLang syn_lang_for_path(const std::wstring& path) {
    std::wstring name = path.substr(path.find_last_of(L"\\/") + 1);
    for (wchar_t& c : name) c = lower_ch(c);
    if (name == L"makefile" || name == L"dockerfile" || name == L"cmakelists.txt") return LANG_SHELL;
    const size_t dot = path.rfind(L'.');
    if (dot == std::wstring::npos || dot + 1 >= path.size()) return LANG_NONE;
    std::wstring ext;
    ext.reserve(path.size() - dot - 1);
    for (size_t i = dot + 1; i < path.size(); ++i) ext.push_back(lower_ch(path[i]));
    auto in = [&ext](std::initializer_list<const wchar_t*> list) {
        for (const wchar_t* e : list) {
            if (ext == e) return true;
        }
        return false;
    };
    if (in({L"c", L"h", L"cpp", L"cc", L"cxx", L"hpp", L"hh", L"hxx", L"inl",
            L"swift", L"kt", L"kts", L"hlsl", L"fx", L"glsl", L"vert", L"frag", L"m", L"mm", L"dart",
            L"scala", L"zig"})) {
        return LANG_C;
    }
    if (in({L"cs"})) return LANG_CS;
    if (in({L"java"})) return LANG_JAVA;
    if (in({L"go"})) return LANG_GO;
    if (in({L"rs"})) return LANG_RUST;
    if (in({L"yaml", L"yml"})) return LANG_YAML;
    if (in({L"js", L"mjs", L"cjs", L"ts", L"tsx", L"jsx"})) return LANG_JS;
    if (in({L"py", L"pyw", L"pyi"})) return LANG_PY;
    if (in({L"sh", L"bash", L"zsh", L"mk", L"cmake", L"gitignore", L"gitattributes", L"dockerignore"})) return LANG_SHELL;
    if (in({L"ps1", L"psm1", L"psd1"})) return LANG_PS;
    if (in({L"bat", L"cmd"})) return LANG_BAT;
    if (in({L"ini", L"cfg", L"conf", L"toml", L"properties", L"reg", L"editorconfig", L"gitconfig", L"env"})) {
        return LANG_INI;
    }
    if (in({L"json", L"jsonc", L"geojson"})) return LANG_JSON;
    if (in({L"xml", L"html", L"htm", L"xhtml", L"svg", L"xaml", L"csproj", L"vcxproj", L"props", L"targets",
            L"plist", L"resx"})) {
        return LANG_XML;
    }
    if (in({L"css", L"scss", L"less"})) return LANG_CSS;
    if (in({L"sql"})) return LANG_SQL;
    if (in({L"lua"})) return LANG_LUA;
    if (in({L"md", L"markdown"})) return LANG_MD;
    return LANG_NONE;
}

SynLang syn_lang_for_name(const std::wstring& info) {
    const size_t from = info.find_first_not_of(L" \t{.");
    if (from == std::wstring::npos) return LANG_NONE;
    const size_t to = info.find_first_of(L" \t,:;{}", from);
    std::wstring name = info.substr(from, to == std::wstring::npos ? to : to - from);
    for (wchar_t& c : name) c = lower_ch(c);
    const SynLang by_ext = syn_lang_for_path(L"a." + name);
    if (by_ext != LANG_NONE) return by_ext;

    static const struct {
        const wchar_t* name;
        SynLang lang;
    } kNames[] = {
        {L"c++", LANG_C}, {L"cplusplus", LANG_C}, {L"c#", LANG_CS}, {L"csharp", LANG_CS}, {L"objc", LANG_C},
        {L"objectivec", LANG_C}, {L"objective-c", LANG_C}, {L"objective-c++", LANG_C}, {L"rust", LANG_RUST},
        {L"golang", LANG_GO}, {L"kotlin", LANG_C}, {L"arduino", LANG_C},
        {L"javascript", LANG_JS}, {L"typescript", LANG_JS}, {L"javascriptreact", LANG_JS},
        {L"typescriptreact", LANG_JS}, {L"node", LANG_JS}, {L"nodejs", LANG_JS},
        {L"python", LANG_PY}, {L"python2", LANG_PY}, {L"python3", LANG_PY}, {L"py3", LANG_PY},
        {L"shell", LANG_SHELL}, {L"shellscript", LANG_SHELL}, {L"shell-session", LANG_SHELL},
        {L"shellsession", LANG_SHELL}, {L"console", LANG_SHELL},
        {L"powershell", LANG_PS}, {L"pwsh", LANG_PS}, {L"posh", LANG_PS},
        {L"batch", LANG_BAT}, {L"batchfile", LANG_BAT}, {L"dos", LANG_BAT},
        {L"dosini", LANG_INI}, {L"dotenv", LANG_INI}, {L"env", LANG_INI},
        {L"json5", LANG_JSON},
        {L"sass", LANG_CSS},
        {L"mysql", LANG_SQL}, {L"postgresql", LANG_SQL}, {L"postgres", LANG_SQL}, {L"sqlite", LANG_SQL},
        {L"tsql", LANG_SQL}, {L"plsql", LANG_SQL},
    };
    for (const auto& n : kNames) {
        if (name == n.name) return n.lang;
    }
    return LANG_NONE;
}
