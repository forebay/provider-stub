#include "plugin_unload.h"
#include "spisor/json_allocation.h"

/**
 * @file
 * Installs cJSON's hooks once when the shared library loads, before any thread of the host can reach its cJSON, since
 * cJSON_InitHooks first resets them to malloc and free: installing them later could let one allocation and its free
 * use different allocators. A test that links the library's objects statically installs them on the first line of its
 * main instead. The unload frees what ended activations kept.
 */

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)instance;
    if (reason == DLL_PROCESS_ATTACH) {
        spisor_json_use_library_allocator();
    }
    int process_ends = reserved != NULL;
    if (reason == DLL_PROCESS_DETACH && !process_ends) {
        plugin_free_ended_activations();
    }
    return TRUE;
}

#else

__attribute__((constructor, used)) static void install_json_allocator(void) {
    spisor_json_use_library_allocator();
}

__attribute__((destructor, used)) static void free_what_ended_activations_kept(void) {
    plugin_free_ended_activations();
}

#endif
