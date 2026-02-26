#include <cute.h>

#include "hot_reload_runtime.h"

using namespace Cute;

#ifndef HOT_RELOAD_MODULE_FILENAME
	#if defined(__APPLE__)
		#define HOT_RELOAD_MODULE_FILENAME "libmygame_game.dylib"
	#else
		#define HOT_RELOAD_MODULE_FILENAME "libmygame_game.so"
	#endif
#endif

#ifndef HOT_RELOAD_MODULE_BASENAME
	#define HOT_RELOAD_MODULE_BASENAME "mygame_game"
#endif

#ifndef HOT_RELOAD_SOURCE_DIR
	#define HOT_RELOAD_SOURCE_DIR "."
#endif

#ifndef HOT_RELOAD_BUILD_DIR
	#define HOT_RELOAD_BUILD_DIR "build_bash"
#endif

int main(int argc, char* argv[])
{
	const int window_w = 640;
	const int window_h = 480;
	CF_Result result = make_app(
		"Cute Framework Hot Reload",
		0,
		0,
		0,
		window_w,
		window_h,
		CF_APP_OPTIONS_WINDOW_POS_CENTERED_BIT | CF_APP_OPTIONS_RESIZABLE_BIT,
		argv[0]
	);
	if (is_error(result)) return -1;

	HotReloadRuntimeConfig runtime_config{};
	runtime_config.argv0 = argv[0] ? argv[0] : "";
	runtime_config.module_filename = HOT_RELOAD_MODULE_FILENAME;
	runtime_config.module_basename = HOT_RELOAD_MODULE_BASENAME;
	runtime_config.source_dir = HOT_RELOAD_SOURCE_DIR;
	runtime_config.build_dir = HOT_RELOAD_BUILD_DIR;

	HotReloadRuntime runtime(runtime_config);
	if (!runtime.is_loaded())
	{
		destroy_app();
		return -2;
	}

	while (app_is_running())
	{
		app_update();

		CF_GameHostContext host{};
		host.dt = CF_DELTA_TIME;
		runtime.tick(host, key_just_pressed(CF_KEY_F5));
		app_draw_onto_screen(true);
	}

	destroy_app();
	return 0;
}
