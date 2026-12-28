#include "pch.h"
#include "key_modes.h"
#include "plugins/plugin_call_gate.h"
#include "plugins/plugin_guard.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <set>

// Client-only feature -- entire translation unit is a no-op on server/generic builds.
#ifdef MODLOADER_CLIENT_BUILD

namespace Hooks::Input::KeyModes
{
	namespace
	{
		struct Node
		{
			std::string      name;
			std::string      label;
			HMODULE          owner = nullptr;       // null: the loader
			bool             explicitOn = false;    // the owner's own switch
			std::set<HMODULE> votes;                // reports on a shared root
			bool             on = false;            // effective: switch, votes or a child
			bool             delivered = false;     // what callbacks were last told
			bool             dead = false;          // its plugin left; kept until the "off" is delivered
			bool             known = false;         // its state has been reported at least once (see ModeInfo::known)
			bool             full = false;          // declared a full takeover by its owner
			std::set<HMODULE> reporters;            // shared roots: every plugin that has reported it
		};

		struct Subscriber
		{
			uint64_t                   id;          // tells this registration from a later one with the same callback
			std::string                name;        // a mode name or "*"
			PluginModeChangedCallback  callback;
			void*                      userData;
			bool                       told;        // has heard its mode's state; a named one is told on its first tick, "*" never
		};

		struct Call
		{
			uint64_t                  id;
			PluginModeChangedCallback callback;
			void*                     userData;
			std::string               name;
			bool                      on;
		};

		std::mutex                          s_mutex;
		std::map<std::string, Node, std::less<>> s_nodes;
		std::vector<Subscriber>             s_subscribers;
		std::set<HMODULE>                   s_menuAskers;
		std::set<HMODULE>                   s_warned;
		std::atomic<uint32_t>               s_revision{ 0 };
		std::atomic<bool>                   s_menuWanted{ false };
		std::atomic<bool>                   s_delivering{ false };
		uint64_t                            s_nextSubscriber = 0;
		bool                                s_seeded = false;

		Node* Find(std::string_view name)
		{
			const auto it = s_nodes.find(name);
			return it == s_nodes.end() || it->second.dead ? nullptr : &it->second;
		}

		void Add(const char* name, const char* label, HMODULE owner)
		{
			Node& n = s_nodes[name];
			n.name = name; n.label = label; n.owner = owner; n.dead = false;
		}

		// Under s_mutex.
		void Seed()
		{
			if (s_seeded) return;
			s_seeded = true;
			Add("world", "In a world", nullptr);
			Add("pause", "Pause menu", nullptr);
			Add("menu", "A game menu", nullptr);
			Add("menu.map", "Full map", nullptr);
			Add("menu.inventory", "Inventory", nullptr);
			Add("menu.station", "Station screen", nullptr);
			Add("build-menu", "Build menu", nullptr);
			Add("overlay", "Loader window open", nullptr);
			Add("building", "Building", nullptr);
			Add("drone", "Drone out", nullptr);
		}

		HMODULE Warn(std::set<HMODULE>& warned, HMODULE who, Result& r)
		{
			r = warned.insert(who).second ? Result::RefusedFirst : Result::Refused;
			return who;
		}

		// Under s_mutex: every effective state from the switches and votes.
		void Recompute()
		{
			bool changed = false;
			std::vector<bool> before;
			before.reserve(s_nodes.size());
			for (auto& kv : s_nodes) { before.push_back(kv.second.on); kv.second.on = !kv.second.dead && (kv.second.explicitOn || !kv.second.votes.empty()); }
			for (auto& kv : s_nodes)
			{
				if (!kv.second.on) continue;
				for (std::string p = ParentOf(kv.first); !p.empty(); p = ParentOf(p))
				{
					const auto it = s_nodes.find(p);
					if (it != s_nodes.end()) it->second.on = true;
				}
			}
			size_t i = 0;
			for (auto& kv : s_nodes) changed |= (before[i++] != kv.second.on);
			if (changed) ++s_revision;
		}

		void ClearTree(const std::string& name)
		{
			for (auto& kv : s_nodes)
				if (kv.first == name || IsAncestor(name, kv.first))
					kv.second.explicitOn = false;
		}

		// A mode went on: its exclusive siblings, and those of each parent, go off.
		void SwitchedOn(const std::string& name)
		{
			for (std::string n = name; !n.empty(); n = ParentOf(n))
			{
				const std::string parent = ParentOf(n);
				const Node* self = Find(n);
				if (parent.empty() || !self || !self->owner) continue;
				std::vector<std::string> siblings;
				for (auto& kv : s_nodes)
					if (!kv.second.dead && kv.first != n && ParentOf(kv.first) == parent && kv.second.owner == self->owner)
						siblings.push_back(kv.first);
				for (const std::string& s : siblings) { ClearTree(s); s_nodes[s].known = true; }
			}
		}

		void RefreshMenuWanted() { s_menuWanted.store(!s_menuAskers.empty(), std::memory_order_relaxed); }

		// Under s_mutex: drops what a module owns or reported. Used when it leaves
		// or has been switched off.
		void DropState(HMODULE module)
		{
			for (auto& kv : s_nodes)
			{
				if (kv.second.owner == module) { kv.second.explicitOn = false; kv.second.known = false; kv.second.full = false; }
				kv.second.votes.erase(module);
				if (kv.second.reporters.erase(module) && kv.second.reporters.empty()) kv.second.known = false;
			}
			++s_revision;
		}
	}

	Result Declare(HMODULE owner, const char* name, const char* label)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		Seed();
		Result r = Result::Ok;
		if (!owner || !name || !IsValidName(name))
			return Warn(s_warned, owner, r), r;
		const std::string n = name;
		if (RootKindOf(n) == RootKind::Loader || (RootKindOf(n) == RootKind::Shared && n.find('.') == std::string::npos))
			return Warn(s_warned, owner, r), r;   // the loader's own names

		// Nobody else may declare under a name another plugin has taken.
		for (std::string p = n; !p.empty(); p = ParentOf(p))
		{
			if (p != n && RootKindOf(p) == RootKind::Shared && p.find('.') == std::string::npos) break;
			const Node* e = Find(p);
			if (e && e->owner != owner) return Warn(s_warned, owner, r), r;
		}
		size_t owned = 0;
		for (const auto& kv : s_nodes) if (!kv.second.dead && kv.second.owner == owner) ++owned;
		const bool exists = Find(n) != nullptr;
		if (!exists && owned >= kMaxModesPerPlugin)
			return Warn(s_warned, owner, r), r;

		std::string text = (label && *label) ? std::string(label, strnlen(label, kMaxLabelLength)) : std::string();
		for (std::string p = ParentOf(n); !p.empty(); p = ParentOf(p))
			if (!Find(p)) { Node& pn = s_nodes[p]; pn.name = p; pn.owner = owner; pn.dead = false; pn.label.clear(); }
		Node& node = s_nodes[n];
		const bool changed = !exists || node.owner != owner || (!text.empty() && node.label != text);
		node.name = n; node.owner = owner; node.dead = false;
		if (!text.empty() || !exists) node.label = text;   // a bare re-declare keeps the label
		if (changed) ++s_revision;                          // and does not make the page rebuild
		return Result::Ok;
	}

	Result Set(HMODULE owner, const char* name, bool on)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		Seed();
		Result r = Result::Ok;
		Node* node = (owner && name) ? Find(name) : nullptr;
		if (!node) return Warn(s_warned, owner, r), r;
		if (RootKindOf(node->name) == RootKind::Shared && node->name.find('.') == std::string::npos)
		{
			if (on) node->votes.insert(owner); else node->votes.erase(owner);
			const bool newReporter = node->reporters.insert(owner).second;
			if (newReporter || !node->known) ++s_revision;   // "known off" has to reach the view
			node->known = true;
		}
		else if (node->owner == owner && owner)
		{
			node->explicitOn = on;
			if (!node->known) ++s_revision;
			node->known = true;
			if (on) SwitchedOn(node->name);
		}
		else
			return Warn(s_warned, owner, r), r;
		Recompute();
		return r;
	}

	Result DeclareFull(HMODULE owner, const char* name)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		Seed();
		Result r = Result::Ok;
		Node* node = (owner && name) ? Find(name) : nullptr;
		const bool bareShared = node && RootKindOf(node->name) == RootKind::Shared && node->name.find('.') == std::string::npos;
		if (!node || node->owner != owner || RootKindOf(node->name) == RootKind::Loader || bareShared)
			return Warn(s_warned, owner, r), r;
		if (!node->full) { node->full = true; ++s_revision; }
		return r;
	}

	bool IsActive(const char* name, HMODULE asker)
	{
		if (!name || !*name) return false;
		if (std::string_view(name) == kHoldsKeysName) return true;   // answers on every loader with the hold-back slots
		std::lock_guard<std::mutex> lock(s_mutex);
		Seed();
		if (asker && IsMenuName(name) && s_menuAskers.insert(asker).second) RefreshMenuWanted();
		const auto it = s_nodes.find(std::string_view(name));
		return it != s_nodes.end() && it->second.on && !it->second.dead;
	}

	void RegisterChanged(const char* name, PluginModeChangedCallback callback, void* userData)
	{
		if (!callback || !name || !*name) return;
		std::lock_guard<std::mutex> lock(s_mutex);
		for (const Subscriber& s : s_subscribers)
			if (s.callback == callback && s.userData == userData && s.name == name) return;
		const bool all = std::string_view(name) == "*";
		s_subscribers.push_back({ ++s_nextSubscriber, name, callback, userData, all });
		if (IsMenuName(name) && !all)   // "*" hears the menu modes only while another asker has the layer read
		{
			// Keyed by the plugin the callback lives in; a callback in the loader or in no plugin asks for nothing.
			if (const HMODULE module = PluginGuard::TrackedModuleOf(reinterpret_cast<const void*>(callback)))
			{
				s_menuAskers.insert(module);
				RefreshMenuWanted();
			}
		}
	}

	void UnregisterChanged(PluginModeChangedCallback callback, void* userData)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		s_subscribers.erase(std::remove_if(s_subscribers.begin(), s_subscribers.end(),
			[&](const Subscriber& s) { return s.callback == callback && s.userData == userData; }), s_subscribers.end());
	}

	void NoteMenuUse(HMODULE module)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		if (module && s_menuAskers.insert(module).second) RefreshMenuWanted();
	}

	bool MenuReadWanted() { return s_menuWanted.load(std::memory_order_relaxed); }

	void FeedLoaderState(uint64_t bits, bool menuBitsRead, bool overlayOpen)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		Seed();
		const auto set = [](const char* n, bool v) { s_nodes.find(std::string_view(n))->second.explicitOn = v; };
		const bool menu = menuBitsRead;
		set("world", (bits & PLUGIN_UI_IN_GAMEPLAY) != 0);
		set("pause", (bits & PLUGIN_UI_PAUSE_MENU) != 0);
		set("menu", menu && (bits & PLUGIN_UI_ANY_MENU) != 0);
		set("menu.map", menu && (bits & PLUGIN_UI_MAP) != 0);
		set("menu.inventory", menu && (bits & PLUGIN_UI_INVENTORY) != 0);
		set("menu.station", menu && (bits & PLUGIN_UI_STATION_MENU) != 0);
		set("build-menu", menu && (bits & PLUGIN_UI_BUILD_MENU) != 0);
		set("overlay", overlayOpen);
		// world, pause and overlay are known from the first feed; the menu ones only while the layer is read.
		bool known = false;
		for (const char* n : { "world", "pause", "overlay" }) { Node& nd = s_nodes.find(std::string_view(n))->second; known |= !nd.known; nd.known = true; }
		for (const char* n : { "menu", "menu.map", "menu.inventory", "menu.station", "build-menu" })
		{ Node& nd = s_nodes.find(std::string_view(n))->second; known |= (nd.known != menuBitsRead); nd.known = menuBitsRead; }
		if (known) ++s_revision;
		Recompute();
	}

	void Tick()
	{
		if (s_delivering.exchange(true)) return;   // a callback asked for a tick inside one
		struct Done { ~Done() { s_delivering.store(false); } } done;

		const PluginCallGate::Scope gate;   // before the table is read, as the gate's rule says
		std::vector<Call> calls;
		{
			std::lock_guard<std::mutex> lock(s_mutex);
			Seed();
			std::set<HMODULE> owners;
			for (const auto& kv : s_nodes) { if (kv.second.owner) owners.insert(kv.second.owner); owners.insert(kv.second.votes.begin(), kv.second.votes.end()); }
			bool dropped = false;
			for (HMODULE m : owners)
				if (PluginGuard::IsOff(m)) { DropState(m); dropped = true; }
			if (dropped) Recompute();

			for (auto it = s_nodes.begin(); it != s_nodes.end();)
			{
				Node& n = it->second;
				if (n.on != n.delivered)
				{
					n.delivered = n.on;
					for (Subscriber& s : s_subscribers)
						if (s.name == "*" || s.name == n.name)
						{
							s.told = true;
							calls.push_back({ s.id, s.callback, s.userData, n.name, n.on });
						}
				}
				if (n.dead && !n.on && !n.delivered) it = s_nodes.erase(it); else ++it;
			}

			// A callback registered while its mode was already on has seen no change:
			// tell it the state once, on its first tick. Only "on" is news; off is where it starts.
			for (Subscriber& s : s_subscribers)
			{
				if (s.told) continue;
				s.told = true;
				const auto node = s_nodes.find(std::string_view(s.name));
				if (node != s_nodes.end() && !node->second.dead && node->second.on)
					calls.push_back({ s.id, s.callback, s.userData, s.name, true });
			}
		}
		if (calls.empty()) return;

		for (const Call& c : calls)
		{
			{
				// An earlier callback may have unregistered this one (and freed its userData):
				// ask again just before each call.
				std::lock_guard<std::mutex> lock(s_mutex);
				const bool live = std::any_of(s_subscribers.begin(), s_subscribers.end(), [&](const Subscriber& s) { return s.id == c.id; });
				if (!live) continue;
			}
			try { PluginGuard::Invoke(c.callback, "mode callback", c.name.c_str(), c.on, c.userData); }
			catch (...) {}
		}
	}

	void ForgetModule(HMODULE module)
	{
		if (!module) return;
		std::lock_guard<std::mutex> lock(s_mutex);
		DropState(module);
		for (auto& kv : s_nodes)
			if (kv.second.owner == module) kv.second.dead = true;
		PluginGuard::ForgetModule(s_subscribers, module, [](const Subscriber& s) { return s.callback; });
		s_menuAskers.erase(module);
		s_warned.erase(module);
		RefreshMenuWanted();
		Recompute();
		for (auto it = s_nodes.begin(); it != s_nodes.end();)
			if (it->second.dead && !it->second.delivered) it = s_nodes.erase(it); else ++it;
		++s_revision;
	}

	std::vector<ModeInfo> Snapshot()
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		Seed();
		std::vector<ModeInfo> out;
		for (const auto& kv : s_nodes)
		{
			if (kv.second.dead) continue;
			ModeInfo m;
			m.name   = kv.first;
			m.label  = kv.second.label.empty() ? kv.first : kv.second.label;
			m.parent = ParentOf(kv.first);
			m.owner  = kv.second.owner;
			m.kind   = RootKindOf(kv.first);
			m.on     = kv.second.on;
			m.known  = kv.second.known;
			m.full   = kv.second.full;
			for (std::string p = kv.first; !m.full && !p.empty(); p = ParentOf(p))
			{
				const auto it = s_nodes.find(p);
				m.full = it != s_nodes.end() && !it->second.dead && it->second.full;
			}
			std::string chain = m.label;
			for (std::string p = m.parent; !p.empty(); p = ParentOf(p))
			{
				const auto it = s_nodes.find(p);
				chain = (it == s_nodes.end() || it->second.label.empty() ? p : it->second.label) + " > " + chain;
			}
			m.labelChain = chain;
			out.push_back(std::move(m));
		}
		return out;
	}

	uint32_t Revision() { return s_revision.load(); }
}

#endif // MODLOADER_CLIENT_BUILD
