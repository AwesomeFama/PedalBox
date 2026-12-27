// Thin CLAP entry point compiled separately for each wrapped format (CLAP, VST3, ...) by clap-wrapper.
#include "clap.h"

#ifdef _WIN32
#define CLAP_EXPORT __declspec(dllexport)
#else
#define CLAP_EXPORT __attribute__((visibility("default")))
#endif

extern "C" bool pedal_clap_init(const char* path);
extern "C" void pedal_clap_deinit();
extern "C" const void* pedal_clap_get_factory(const char* id);

extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry = {{1, 2, 0}, pedal_clap_init, pedal_clap_deinit, pedal_clap_get_factory};
