#pragma once

#include "Basic.hpp"
#include <atomic>
#include <cstdint>

namespace Hooks::GObjectWalk
{
	// True for an object that was marked as garbage (a destroyed actor or
	// component, until the GC frees it) or has started being destroyed. The
	// engine can assert in ProcessEvent on such an object, so nothing that picks
	// objects out of GObjects to hand out or call into may use one.
	//
	// These flags are the object's own. An object the GC has found unreachable
	// that nothing marked as garbage carries none of them: that state is in its
	// FUObjectItem (below).
	inline bool IsDead(SDK::EObjectFlags flags)
	{
		constexpr uint32_t kDead = static_cast<uint32_t>(SDK::EObjectFlags::BeginDestroyed)
			| static_cast<uint32_t>(SDK::EObjectFlags::FinishDestroyed)
			| static_cast<uint32_t>(SDK::EObjectFlags::MirroredGarbage);
		return (static_cast<uint32_t>(flags) & kDead) != 0;
	}

	// Where an FUObjectItem says its object is unreachable: the bit `mask` of
	// the byte `offset` into the item. It is the version object map's
	// FUObjectItem::Unreachable row for the running build. mask 0 = the map has
	// no row for the build, and unreachable objects are not told apart.
	struct UnreachableBit
	{
		int32_t offset = 0;
		uint8_t mask   = 0;
	};

	// Set once, before any plugin loads (ResolveUnreachableBit).
	inline std::atomic<UnreachableBit> g_unreachableBit{};

	inline bool IsUnreachable(const void* item, UnreachableBit bit)
	{
		return item && (static_cast<const uint8_t*>(item)[bit.offset] & bit.mask) != 0;
	}
}
