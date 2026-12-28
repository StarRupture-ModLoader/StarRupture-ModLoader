#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// ---------------------------------------------------------------------------
// Key mode rules (v85)
//
// Pure functions on mode names: no state, no windows.h, so the Keys page, the
// tests and a later dispatcher read one rule. A mode name is a lowercase dotted
// path ("camera.editor", "menu.map"); the part before the last dot is its parent.
// An empty name means "always".
// ---------------------------------------------------------------------------

namespace Hooks::Input::KeyModes
{
	constexpr size_t kMaxNameLength = 48;

	enum class RootKind { Loader, Shared, Mod };

	// What two uses of one key combination come to.
	enum class Overlap
	{
		Never,   // the two modes cannot be on together: no mark
		Clash,   // both can be on and neither wins
		AWins,   // A is on top of B while it is on
		BWins
	};

	// a-z 0-9 _ - and dots between parts, 1..48 characters, no empty part.
	inline bool IsValidName(std::string_view name)
	{
		if (name.empty() || name.size() > kMaxNameLength)
			return false;
		bool partStart = true;
		for (const char c : name)
		{
			if (c == '.')
			{
				if (partStart) return false;
				partStart = true;
				continue;
			}
			const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
			if (!ok) return false;
			partStart = false;
		}
		return !partStart;
	}

	// "building.replace" -> "building"; a root -> "".
	inline std::string ParentOf(std::string_view name)
	{
		const size_t dot = name.rfind('.');
		return dot == std::string_view::npos ? std::string() : std::string(name.substr(0, dot));
	}

	inline std::string RootOf(std::string_view name)
	{
		return std::string(name.substr(0, name.find('.')));
	}

	// True when `ancestor` is a strict ancestor of `name` ("building" of "building.drag").
	inline bool IsAncestor(std::string_view ancestor, std::string_view name)
	{
		return !ancestor.empty() && name.size() > ancestor.size()
			&& name.compare(0, ancestor.size(), ancestor) == 0 && name[ancestor.size()] == '.';
	}

	// True when `a` is a strict descendant of `b`: a is the more specific one.
	inline bool MoreSpecific(std::string_view a, std::string_view b)
	{
		return IsAncestor(b, a);
	}

	inline RootKind RootKindOf(std::string_view name)
	{
		const std::string root = RootOf(name);
		if (root == "world" || root == "pause" || root == "menu" || root == "build-menu" || root == "overlay" || root == "loader")
			return RootKind::Loader;
		if (root == "building" || root == "drone")
			return RootKind::Shared;
		return RootKind::Mod;
	}

	// World, pause, menu*, build-menu and overlay are conditions a key needs;
	// every other mode is a takeover of the keys it names.
	inline bool IsPlainState(std::string_view name)
	{
		return !name.empty() && RootKindOf(name) == RootKind::Loader;
	}

	// Whether two modes can be on at the same time. An empty mode is "always".
	// owner is the plugin's name, "" for the loader. A mode being on counts its
	// parents on, so an ancestor and its descendant are together by nature. Two
	// modes of one plugin under one parent switch each other off; anything else
	// can overlap.
	inline bool CanBeOnTogether(std::string_view modeA, std::string_view ownerA,
	                            std::string_view modeB, std::string_view ownerB)
	{
		if (modeA.empty() || modeB.empty() || modeA == modeB)
			return true;
		if (IsAncestor(modeA, modeB) || IsAncestor(modeB, modeA))
			return true;
		if (ownerA != ownerB || ownerA.empty())
			return true;   // another plugin's, or the loader's own bits, which it sets one by one
		// Find the first part where they differ; the parts below a shared parent are exclusive siblings.
		size_t i = 0;
		while (i < modeA.size() && i < modeB.size() && modeA[i] == modeB[i]) ++i;
		// A shared parent exists when the common text holds a dot.
		const size_t boundary = modeA.substr(0, i).rfind('.');
		return boundary == std::string_view::npos;   // no shared parent: two roots of one plugin
	}

	// What two rows on one combination come to: the rule the page and the
	// dispatcher share. A takeover mode (not a plain state) that is on wins over
	// an always key and over a plain-state key; a descendant wins over its ancestor.
	inline Overlap Relate(std::string_view modeA, std::string_view ownerA,
	                      std::string_view modeB, std::string_view ownerB)
	{
		if (!CanBeOnTogether(modeA, ownerA, modeB, ownerB))
			return Overlap::Never;
		if (modeA == modeB)
			return Overlap::Clash;
		const bool modalA = !modeA.empty() && !IsPlainState(modeA);
		const bool modalB = !modeB.empty() && !IsPlainState(modeB);
		if (modalA && !modalB) return Overlap::AWins;
		if (modalB && !modalA) return Overlap::BWins;
		if (MoreSpecific(modeA, modeB)) return Overlap::AWins;
		if (MoreSpecific(modeB, modeA)) return Overlap::BWins;
		return Overlap::Clash;
	}
}
