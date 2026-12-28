// term_api.h - elfilesterm.dll (modules\terminal): the screen model (vt.h), the shell in a pseudo console (conpty.h)
// and terminal.ini (term_config.h). Their functions marked TERM_API live in the library; what is drawn every frame
// (the cells, the cursor, the colors) is read straight from the objects by the inline functions of the headers.
//
// The objects are shared by both sides on the same terms as in modules\documents\edoc_api.h: C++ memory from the heap
// of the process (src\process_heap.cpp) and both sides built together (term_version). The program calls term_ready()
// before anything else here.
#pragma once
#include <stdint.h>

#if defined(TERM_BUILD_DLL)
#define TERM_API __declspec(dllexport)
#elif defined(TERM_STATIC)   // the sources are linked in (tests)
#define TERM_API
#else
#define TERM_API __declspec(dllimport)
#endif

extern "C" TERM_API uint32_t term_version();   // kTermVersion of the library (term_dll.cpp)
bool term_ready();   // loads the library the first time; false when it is missing or from another version
