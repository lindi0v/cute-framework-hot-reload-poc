#include <cute.h>
#include <stdio.h>

#include "hot_reload_api.h"

using namespace Cute;

enum ScaleMode
{
	SCALE_MODE_LETTERBOX,
	SCALE_MODE_CROP,
	SCALE_MODE_STRETCH,
	SCALE_MODE_COUNT,
};

static const char* k_scale_mode_names[] = {
	"Letterbox",
	"Crop",
	"Stretch",
};

struct GameState
{
	int game_w;
	int game_h;
	ScaleMode scale_mode;
	CF_Canvas canvas;
	bool initialized;
	float pulse;
};

static CF_V2 calculate_dest_size(int game_w, int game_h, int window_w, int window_h, ScaleMode scale_mode)
{
	float game_aspect = (float)game_w / (float)game_h;
	float window_aspect = (float)window_w / (float)window_h;

	float dest_w = (float)window_w;
	float dest_h = (float)window_h;

	switch (scale_mode)
	{
	case SCALE_MODE_STRETCH:
		dest_w = (float)window_w;
		dest_h = (float)window_h;
		break;
	case SCALE_MODE_LETTERBOX:
		if (window_aspect > game_aspect)
		{
			dest_h = (float)window_h;
			dest_w = dest_h * game_aspect;
		}
		else
		{
			dest_w = (float)window_w;
			dest_h = dest_w / game_aspect;
		}
		break;
	case SCALE_MODE_CROP:
		if (window_aspect > game_aspect)
		{
			dest_w = (float)window_w;
			dest_h = dest_w / game_aspect;
		}
		else
		{
			dest_h = (float)window_h;
			dest_w = dest_h * game_aspect;
		}
		break;
	default:
		break;
	}

	return V2(dest_w, dest_h);
}

static void game_on_load(void* raw_state, bool first_load)
{
	GameState* state = (GameState*)raw_state;
	if (first_load || !state->initialized)
	{
		int window_w = 0;
		int window_h = 0;
		app_get_size(&window_w, &window_h);
		if (window_w <= 0) window_w = 1280;
		if (window_h <= 0) window_h = 720;

		state->game_w = window_w;
		state->game_h = window_h;
		state->scale_mode = SCALE_MODE_LETTERBOX;
		state->canvas = make_canvas(canvas_defaults(state->game_w, state->game_h));
		state->initialized = true;
	}
}

static void game_on_update(void* raw_state, const CF_GameHostContext* host)
{
	GameState* state = (GameState*)raw_state;
	state->pulse += host->dt;

	int window_w = 0;
	int window_h = 0;
	app_get_size(&window_w, &window_h);
	bool size_or_dpi_changed = app_was_resized() || app_dpi_scale_was_changed();
	if (size_or_dpi_changed && window_w > 0 && window_h > 0 && (window_w != state->game_w || window_h != state->game_h))
	{
		destroy_canvas(state->canvas);
		state->game_w = window_w;
		state->game_h = window_h;
		state->canvas = make_canvas(canvas_defaults(state->game_w, state->game_h));
	}

	if (key_just_pressed(CF_KEY_SPACE))
	{
		state->scale_mode = (ScaleMode)((state->scale_mode + 1) % SCALE_MODE_COUNT);
	}

	float hw = state->game_w / 2.0f;
	float hh = state->game_h / 2.0f;
	float radius = 40.0f + 12.0f * sinf(state->pulse * 2.0f);

	draw_projection(ortho_2d(0, 0, (float)state->game_w, (float)state->game_h));
	draw_push_color(color_grey());
	draw_box(CF_Aabb{-hw, -hh, hw, hh}, 4.0f, 0);
	draw_pop_color();
	draw_circle(V2(0, 0), radius, 5.0f);
	draw_line(V2(-hw, -hh), V2(hw, hh), 2.0f);
	draw_line(V2(hw, -hh), V2(-hw, hh), 2.0f);

	draw_push_color(color_white());
	char mode_buf[128];
	snprintf(mode_buf, sizeof(mode_buf), "Mode: %s", k_scale_mode_names[state->scale_mode]);
	draw_text(mode_buf, V2(-hw + 10, hh - 20.0f), -1);
	draw_text("Press to cycle modes", V2(-hw + 10, hh - 40.0f), -1);
	draw_text("Edit game_module.cpp to hot-reload", V2(-hw + 10, hh - 60.0f), -1);
	draw_pop_color();

	render_to(state->canvas, true);

	app_set_canvas_size(window_w, window_h);
	CF_V2 dest = calculate_dest_size(state->game_w, state->game_h, window_w, window_h, state->scale_mode);

	draw_projection(ortho_2d(0, 0, (float)window_w, (float)window_h));
	draw_canvas(state->canvas, V2(0, 0), dest);
}

static void game_on_unload(void* raw_state)
{
	GameState* state = (GameState*)raw_state;
	if (state->initialized)
	{
		destroy_canvas(state->canvas);
		state->initialized = false;
	}
}

static CF_GameAPI k_game_api = {
	CF_GAME_ABI_VERSION,
	sizeof(GameState),
	game_on_load,
	game_on_update,
	game_on_unload,
};

extern "C" const CF_GameAPI* cf_game_get_api()
{
	return &k_game_api;
}
