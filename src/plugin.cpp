// Module entry. Built without /arch:AVX2, see cpu.cpp.
#include <obs-module.h>

static obs_module_t *module_ptr;

extern "C" {
MODULE_EXPORT void obs_module_set_pointer(obs_module_t *module) { module_ptr = module; }
obs_module_t *obs_current_module(void) { return module_ptr; }
// OBS rejects plugins that report a newer libobs than its own. Only API that
// already exists in 31.1 is used, so report that instead of the header version.
MODULE_EXPORT uint32_t obs_module_ver(void) { return MAKE_SEMANTIC_VERSION(31, 1, 0); }
}

OBS_MODULE_USE_DEFAULT_LOCALE("obs-face-framing", "en-US")

MODULE_EXPORT const char *obs_module_name(void) { return obs_module_text("FaceFraming"); }
MODULE_EXPORT const char *obs_module_description(void) { return obs_module_text("Description"); }

namespace ft {
bool cpu_supported();
}
void register_face_framing_filter();

bool obs_module_load(void)
{
	if (!ft::cpu_supported()) {
		blog(LOG_WARNING, "[face-framing] this CPU has no AVX2/FMA; plugin disabled");
		return false;
	}
	register_face_framing_filter();
	blog(LOG_INFO, "[face-framing] version " PLUGIN_VERSION " loaded");
	return true;
}
