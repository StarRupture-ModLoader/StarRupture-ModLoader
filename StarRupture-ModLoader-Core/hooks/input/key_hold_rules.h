#pragma once

#include "key_modes_rules.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// ---------------------------------------------------------------------------
// Key hold-back rules (v85)
//
// Whether the loader delivers a key to the plugin that registered it, or holds
// it back because of a key mode. Pure: no state, no windows.h, so the dispatcher,
// the blocking check and the tests read one rule. Owners are 64-bit ids (the
// module handle as a number); 0 is the loader. A View is built once per change
// and only read by Judge, which takes no lock and allocates nothing.
//
// Only a KNOWN-off declared mode of the key's own, or a mode that takes keys
// (a full takeover, or an ordinary takeover that has the same combination and only
// from a mod that declared that same combination itself),
// ever holds a key. Everything unknown, untracked or undeclared is delivered, except
// that a full takeover also holds keys its victims never declared.
// ---------------------------------------------------------------------------

namespace Hooks::Input::KeyHold
{
	struct Mode
	{
		std::string name;
		uint64_t    owner = 0;      // 0: the loader
		bool        on    = false;
		bool        known = false;  // its state has been reported at least once
		bool        full  = false;  // a full takeover (own or an ancestor's)
	};

	struct Use
	{
		uint64_t owner   = 0;
		uint32_t comboId = 0;
		int      mode    = -1;      // index into View::modes; -1 = always, or a mode nobody declared
	};

	struct Pair
	{
		uint64_t a = 0, b = 0;
		uint32_t comboId = 0;
	};

	struct View
	{
		bool                  enabled = true;   // the "Hold keys back" setting
		std::vector<Mode>     modes;
		std::vector<Use>      uses;
		std::vector<int>      fullOn;           // indexes into modes: full takeovers that are on
		std::vector<Pair>     shared;
		std::vector<uint64_t> tracked;          // plugins that have finished initialising
		std::vector<std::string> names;         // their names, parallel to tracked
		std::vector<uint64_t> denied;           // plugins the joined server turned off
	};

	enum class Reason { None, OwnModeOff, Takeover };

	struct Verdict
	{
		bool   held   = false;
		Reason reason = Reason::None;
		int    mode   = -1;   // index into View::modes: the mode that holds the key
	};

	namespace Detail
	{
		template <class V> inline bool Has(const V& list, uint64_t id)
		{
			for (const uint64_t x : list) if (x == id) return true;
			return false;
		}

		inline bool Shared(const View& v, uint64_t p, uint64_t q, uint32_t combo)
		{
			for (const Pair& s : v.shared)
				if (s.comboId == combo && ((s.a == p && s.b == q) || (s.a == q && s.b == p))) return true;
			return false;
		}

		inline bool PlainState(const View& v, int mode)
		{
			return mode >= 0 && KeyModes::IsPlainState(v.modes[static_cast<size_t>(mode)].name);
		}

		// True when p owns a full takeover that is on.
		inline bool OwnsFullOn(const View& v, uint64_t p)
		{
			for (const int f : v.fullOn)
				if (v.modes[static_cast<size_t>(f)].owner == p) return true;
			return false;
		}

		// The full takeover of another mod that holds the key from p, if any.
		inline Verdict FullTakeoverOver(const View& v, uint64_t p, uint32_t combo)
		{
			for (const int f : v.fullOn)
			{
				const uint64_t q = v.modes[static_cast<size_t>(f)].owner;
				if (q != p && !Has(v.denied, q) && !Shared(v, p, q, combo))
					return { true, Reason::Takeover, f };
			}
			return {};
		}

		// M beats a: a is "always" (-1), a plain state, or an ancestor of M.
		inline bool Beats(const View& v, int m, int a)
		{
			return a < 0 || PlainState(v, a)
				|| KeyModes::IsAncestor(v.modes[static_cast<size_t>(a)].name, v.modes[static_cast<size_t>(m)].name);
		}
	}

	inline char LowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }

	// The tracked plugin with this name (any case), or 0.
	inline uint64_t IdOfName(const View& v, std::string_view name)
	{
		for (size_t i = 0; i < v.names.size() && i < v.tracked.size(); ++i)
		{
			const std::string& n = v.names[i];
			if (n.size() != name.size()) continue;
			bool same = true;
			for (size_t c = 0; same && c < n.size(); ++c)
				same = LowerAscii(n[c]) == LowerAscii(name[c]);
			if (same) return v.tracked[i];
		}
		return 0;
	}

	// The verdict for plugin `p` getting the key combination `combo` (an id from the registry).
	inline Verdict Judge(const View& v, uint64_t p, uint32_t combo)
	{
		using namespace Detail;
		if (!v.enabled || p == 0 || !Has(v.tracked, p))
			return {};

		// The key's own declared uses: held only when every one of them is a known-off mode.
		bool any = false, allKnownOff = true;
		int firstMode = -1;
		for (const Use& u : v.uses)
		{
			if (u.owner != p || u.comboId != combo) continue;
			any = true;
			const bool knownOff = u.mode >= 0 && v.modes[static_cast<size_t>(u.mode)].known && !v.modes[static_cast<size_t>(u.mode)].on;
			if (knownOff && firstMode < 0) firstMode = u.mode;
			allKnownOff &= knownOff;
		}
		if (any && allKnownOff)
			return { true, Reason::OwnModeOff, firstMode };

		if (OwnsFullOn(v, p))
			return {};   // a full takeover's owner keeps its keys; they follow only their own declarations

		const Verdict full = FullTakeoverOver(v, p, combo);
		if (full.held)
			return full;

		// Ordinary takeovers that name this combination: held only from a mod that declared the same
		// combination itself, and only when they beat every use of it that is live.
		for (const Use& u : v.uses)
		{
			if (u.comboId != combo || u.owner == p || u.mode < 0) continue;
			const Mode& m = v.modes[static_cast<size_t>(u.mode)];
			if (!m.on || KeyModes::IsPlainState(m.name) || Has(v.denied, u.owner) || Shared(v, p, u.owner, combo)) continue;

			bool beatsAll = true, sawLive = false;
			for (const Use& mine : v.uses)
			{
				if (mine.owner != p || mine.comboId != combo) continue;
				const bool off = mine.mode >= 0 && v.modes[static_cast<size_t>(mine.mode)].known && !v.modes[static_cast<size_t>(mine.mode)].on;
				if (off) continue;
				sawLive = true;
				beatsAll &= Beats(v, u.mode, mine.mode);
			}
			if (!sawLive) continue;          // it never declared this key: an ordinary mode holds nothing from it
			if (beatsAll) return { true, Reason::Takeover, u.mode };
		}
		return {};
	}

	// The wheel reports each modifier by side (bit pairs: Ctrl 0-1, Shift 2-3, Alt 4-5, Win 6-7);
	// a combination folds the sides together (Ctrl 1, Shift 2, Alt 4) and has no Win.
	inline uint32_t FoldWheelMods(uint32_t sided)
	{
		return ((sided & 0x03u) ? 1u : 0u) | ((sided & 0x0Cu) ? 2u : 0u) | ((sided & 0x30u) ? 4u : 0u);
	}

	// The verdict for a wheel notch: `combo` is the wheel's id with the folded modifiers. The
	// horizontal wheel has no declared use, so only a full takeover holds it.
	inline Verdict JudgeWheel(const View& v, uint64_t p, uint32_t combo, bool horizontal)
	{
		if (!horizontal)
			return Judge(v, p, combo);
		// Only a full takeover holds it, whatever the mod's own modes say.
		if (!v.enabled || p == 0 || !Detail::Has(v.tracked, p) || Detail::OwnsFullOn(v, p))
			return {};
		return Detail::FullTakeoverOver(v, p, combo);
	}
}
