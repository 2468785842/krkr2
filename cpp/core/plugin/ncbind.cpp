#include "ncbind.hpp"
#include <set>

// static変数の実体

// auto register 先頭ポインタ
ncbAutoRegister::ThisClassT const*
ncbAutoRegister::_top[ncbAutoRegister::LINE_COUNT] = NCB_INNER_AUTOREGISTER_LINES_INSTANCE;

std::map<ttstr, ncbAutoRegister::INTERNAL_PLUGIN_LISTS > ncbAutoRegister::_internal_plugins;

bool ncbAutoRegister::LoadModule(const ttstr &_name)
{
	ttstr name = _name.AsLowerCase();
	// already load
    if (TVPRegisteredPlugins.find(name) != TVPRegisteredPlugins.end())
		return true;
	auto it = _internal_plugins.find(name);
	if (it != _internal_plugins.end()) {
		for (const auto & plugin_list : it->second.lists) {
            for (auto i : plugin_list) {
				i->Regist();
			}
		}
		TVPRegisteredPlugins.insert(name);
		return true;
	}
	return false;
}

void ncbAutoRegister::UnloadAllModules()
{
	for (const ttstr &name : TVPRegisteredPlugins) {
		auto it = _internal_plugins.find(name);
		if (it == _internal_plugins.end())
			continue;
		for (int line = LINE_COUNT - 1; line >= 0; --line) {
			for (auto i : it->second.lists[line]) {
				try { i->Unregist(); } catch (...) {}
			}
		}
	}
	TVPRegisteredPlugins.clear();
}

void TVPUnloadInternalPlugins() { ncbAutoRegister::UnloadAllModules(); }

void ncbAutoRegister::EnumModules(const std::function<void(const ttstr &)> &cb)
{
	for (const auto & entry : _internal_plugins) {
		cb(entry.first);
	}
}
