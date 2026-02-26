#pragma once

#include <memory>
#include <string>

#include "hot_reload_api.h"

struct HotReloadRuntimeConfig
{
	std::string argv0;
	std::string module_filename;
	std::string module_basename;
	std::string source_dir;
	std::string build_dir;
	float source_scan_interval_seconds = 0.25f;
	float reload_poll_interval_seconds = 0.25f;
};

class HotReloadRuntime
{
public:
	explicit HotReloadRuntime(const HotReloadRuntimeConfig& config);
	~HotReloadRuntime();

	bool is_loaded() const;
	void tick(const CF_GameHostContext& host, bool force_reload_check);

private:
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};
