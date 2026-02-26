#include "hot_reload_runtime.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <future>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#error "This sample host currently implements dynamic loading for macOS/Linux only."
#else
#include <dlfcn.h>
#endif

namespace
{
	using GetAPIProc = const CF_GameAPI* (*)();

	struct LoadedModule
	{
		void* handle = nullptr;
		const CF_GameAPI* api = nullptr;
		std::filesystem::path original_path;
		std::filesystem::path loaded_copy_path;
		std::filesystem::file_time_type source_write_time{};
	};

	struct AutoBuilder
	{
		std::filesystem::path source_root;
		std::filesystem::path build_dir;
		std::string module_target;
		std::future<int> build_future;
		std::unordered_map<std::string, std::filesystem::file_time_type> file_times;
		bool build_in_progress = false;
		bool pending_reload = false;
	};

	static std::filesystem::path executable_dir_from_argv0(const char* argv0)
	{
		std::filesystem::path p = argv0 ? std::filesystem::path(argv0) : std::filesystem::path();
		if (p.has_parent_path()) return p.parent_path();
		return std::filesystem::current_path();
	}

	static std::filesystem::path module_source_path(const std::filesystem::path& exe_dir, const std::string& module_filename)
	{
		return exe_dir / module_filename;
	}

	static std::filesystem::path make_temp_copy_path(const std::filesystem::path& exe_dir, const std::string& module_basename)
	{
#if defined(__APPLE__)
		const char* ext = ".dylib";
#else
		const char* ext = ".so";
#endif
		auto now = std::chrono::steady_clock::now().time_since_epoch();
		auto ticks = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
		return exe_dir / (std::string(".hot_") + module_basename + "_" + std::to_string(ticks) + ext);
	}

	static bool delete_copy_if_exists(const std::filesystem::path& path)
	{
		if (path.empty()) return true;
		std::error_code ec;
		std::filesystem::remove(path, ec);
		return !ec;
	}

	static bool load_module(LoadedModule* module, const std::filesystem::path& source_path, const std::filesystem::path& exe_dir, const std::string& module_basename)
	{
		if (!module) return false;
		if (!std::filesystem::exists(source_path))
		{
			printf("[hot] module not found: %s\n", source_path.string().c_str());
			return false;
		}

		std::filesystem::path copy_path = make_temp_copy_path(exe_dir, module_basename);
		std::error_code copy_ec;
		std::filesystem::copy_file(source_path, copy_path, std::filesystem::copy_options::overwrite_existing, copy_ec);
		if (copy_ec)
		{
			printf("[hot] copy failed: %s\n", copy_ec.message().c_str());
			return false;
		}

		void* handle = dlopen(copy_path.string().c_str(), RTLD_NOW);
		if (!handle)
		{
			printf("[hot] dlopen failed: %s\n", dlerror());
			delete_copy_if_exists(copy_path);
			return false;
		}

		dlerror();
		auto get_api = (GetAPIProc)dlsym(handle, "cf_game_get_api");
		const char* dlsym_error = dlerror();
		if (dlsym_error)
		{
			printf("[hot] dlsym failed: %s\n", dlsym_error);
			dlclose(handle);
			delete_copy_if_exists(copy_path);
			return false;
		}

		const CF_GameAPI* api = get_api ? get_api() : nullptr;
		if (!api)
		{
			printf("[hot] api is null\n");
			dlclose(handle);
			delete_copy_if_exists(copy_path);
			return false;
		}
		if (api->abi_version != CF_GAME_ABI_VERSION)
		{
			printf("[hot] abi mismatch. host=%u module=%u\n", CF_GAME_ABI_VERSION, api->abi_version);
			dlclose(handle);
			delete_copy_if_exists(copy_path);
			return false;
		}
		if (!api->on_load || !api->on_update || !api->on_unload)
		{
			printf("[hot] incomplete api callbacks\n");
			dlclose(handle);
			delete_copy_if_exists(copy_path);
			return false;
		}

		module->handle = handle;
		module->api = api;
		module->original_path = source_path;
		module->loaded_copy_path = copy_path;
		module->source_write_time = std::filesystem::last_write_time(source_path);
		printf("[hot] loaded %s\n", source_path.string().c_str());
		return true;
	}

	static void unload_module(LoadedModule* module)
	{
		if (!module) return;
		if (module->handle)
		{
			dlclose(module->handle);
		}
		delete_copy_if_exists(module->loaded_copy_path);
		*module = LoadedModule{};
	}

	static bool module_has_changed(const LoadedModule& module)
	{
		if (module.original_path.empty()) return false;
		if (!std::filesystem::exists(module.original_path)) return false;
		std::error_code ec;
		auto t = std::filesystem::last_write_time(module.original_path, ec);
		if (ec) return false;
		return t != module.source_write_time;
	}

	static bool has_source_extension(const std::filesystem::path& path)
	{
		std::string ext = path.extension().string();
		return ext == ".cpp" || ext == ".c" || ext == ".cc" || ext == ".cxx" || ext == ".h" || ext == ".hpp" || ext == ".hh";
	}

	static std::vector<std::filesystem::path> collect_source_files(const std::filesystem::path& source_root)
	{
		std::vector<std::filesystem::path> out;
		std::filesystem::path src_dir = source_root / "src";
		if (!std::filesystem::exists(src_dir)) return out;

		std::error_code ec;
		for (auto it = std::filesystem::recursive_directory_iterator(src_dir, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
		{
			if (ec) break;
			if (!it->is_regular_file()) continue;
			if (!has_source_extension(it->path())) continue;
			out.push_back(it->path());
		}
		return out;
	}

	static void auto_builder_init(AutoBuilder* builder)
	{
		auto files = collect_source_files(builder->source_root);
		for (const auto& file : files)
		{
			std::error_code ec;
			auto t = std::filesystem::last_write_time(file, ec);
			if (!ec)
			{
				builder->file_times[file.string()] = t;
			}
		}
	}

	static bool auto_builder_detect_changes(AutoBuilder* builder)
	{
		bool changed = false;
		auto files = collect_source_files(builder->source_root);
		for (const auto& file : files)
		{
			std::error_code ec;
			auto t = std::filesystem::last_write_time(file, ec);
			if (ec) continue;

			auto key = file.string();
			auto found = builder->file_times.find(key);
			if (found == builder->file_times.end())
			{
				builder->file_times[key] = t;
				changed = true;
			}
			else if (found->second != t)
			{
				found->second = t;
				changed = true;
			}
		}
		return changed;
	}

	static void auto_builder_start(AutoBuilder* builder)
	{
		if (builder->build_in_progress) return;
		builder->build_in_progress = true;

		std::string cmd = "cmake --build \"" + builder->build_dir.string() + "\" --target \"" + builder->module_target + "\" -j";
		printf("[hot] source changed, rebuilding module...\n");
		builder->build_future = std::async(std::launch::async, [cmd]() {
			return system(cmd.c_str());
		});
	}

	static void auto_builder_poll(AutoBuilder* builder)
	{
		if (!builder->build_in_progress) return;
		auto status = builder->build_future.wait_for(std::chrono::milliseconds(0));
		if (status != std::future_status::ready) return;

		int code = builder->build_future.get();
		builder->build_in_progress = false;
		if (code == 0)
		{
			builder->pending_reload = true;
			printf("[hot] module rebuild finished\n");
		}
		else
		{
			printf("[hot] module rebuild failed (code=%d)\n", code);
		}
	}
}

struct HotReloadRuntime::Impl
{
	HotReloadRuntimeConfig config;
	std::filesystem::path exe_dir;
	std::filesystem::path source_path;
	LoadedModule module;
	std::vector<unsigned char> game_state;
	AutoBuilder auto_builder;
	float elapsed_since_reload_poll = 0.0f;
	float elapsed_since_source_scan = 0.0f;
	bool loaded = false;
};

HotReloadRuntime::HotReloadRuntime(const HotReloadRuntimeConfig& config)
	: m_impl(std::make_unique<Impl>())
{
	m_impl->config = config;
	m_impl->exe_dir = executable_dir_from_argv0(m_impl->config.argv0.c_str());
	m_impl->source_path = module_source_path(m_impl->exe_dir, m_impl->config.module_filename);

	if (!load_module(&m_impl->module, m_impl->source_path, m_impl->exe_dir, m_impl->config.module_basename))
	{
		return;
	}

	m_impl->game_state.resize(m_impl->module.api->state_size);
	m_impl->module.api->on_load(m_impl->game_state.data(), true);

	m_impl->auto_builder.source_root = std::filesystem::path(m_impl->config.source_dir);
	m_impl->auto_builder.build_dir = std::filesystem::path(m_impl->config.build_dir);
	m_impl->auto_builder.module_target = m_impl->config.module_basename;
	auto_builder_init(&m_impl->auto_builder);

	m_impl->loaded = true;
}

HotReloadRuntime::~HotReloadRuntime()
{
	if (!m_impl) return;
	if (m_impl->loaded && m_impl->module.api)
	{
		m_impl->module.api->on_unload(m_impl->game_state.data());
	}
	unload_module(&m_impl->module);
}

bool HotReloadRuntime::is_loaded() const
{
	return m_impl && m_impl->loaded;
}

void HotReloadRuntime::tick(const CF_GameHostContext& host, bool force_reload_check)
{
	if (!is_loaded()) return;

	m_impl->module.api->on_update(m_impl->game_state.data(), &host);

	auto_builder_poll(&m_impl->auto_builder);
	m_impl->elapsed_since_source_scan += host.dt;
	if (m_impl->elapsed_since_source_scan >= m_impl->config.source_scan_interval_seconds)
	{
		m_impl->elapsed_since_source_scan = 0.0f;
		if (!m_impl->auto_builder.build_in_progress && auto_builder_detect_changes(&m_impl->auto_builder))
		{
			auto_builder_start(&m_impl->auto_builder);
		}
	}

	m_impl->elapsed_since_reload_poll += host.dt;
	bool requested_check = force_reload_check || m_impl->elapsed_since_reload_poll >= m_impl->config.reload_poll_interval_seconds || m_impl->auto_builder.pending_reload;
	if (!requested_check) return;

	m_impl->elapsed_since_reload_poll = 0.0f;
	m_impl->auto_builder.pending_reload = false;
	if (!module_has_changed(m_impl->module)) return;

	LoadedModule candidate;
	if (!load_module(&candidate, m_impl->source_path, m_impl->exe_dir, m_impl->config.module_basename)) return;

	size_t old_size = m_impl->game_state.size();
	if (candidate.api->state_size != old_size)
	{
		std::vector<unsigned char> resized(candidate.api->state_size);
		size_t to_copy = old_size < resized.size() ? old_size : resized.size();
		if (to_copy > 0) memcpy(resized.data(), m_impl->game_state.data(), to_copy);
		m_impl->game_state.swap(resized);
	}

	unload_module(&m_impl->module);
	m_impl->module = candidate;
	m_impl->module.api->on_load(m_impl->game_state.data(), false);
	printf("[hot] module reloaded\n");
}
