#pragma once

#include <stdint.h>
#include <stddef.h>

#define CF_GAME_ABI_VERSION 1u

struct CF_GameHostContext
{
	float dt;
};

struct CF_GameAPI
{
	uint32_t abi_version;
	size_t state_size;
	void (*on_load)(void* state, bool first_load);
	void (*on_update)(void* state, const CF_GameHostContext* host);
	void (*on_unload)(void* state);
};

extern "C"
{
	const CF_GameAPI* cf_game_get_api();
}
