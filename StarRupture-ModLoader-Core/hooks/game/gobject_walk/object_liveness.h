#pragma once

#include "Basic.hpp"
#include <cstdint>

namespace Hooks::GObjectWalk
{
	// True for an object that was marked as garbage (a destroyed actor or
	// component, until the GC frees it) or has started being destroyed. The
	// engine can assert in ProcessEvent on such an object, so nothing that picks
	// objects out of GObjects to hand out or call into may use one.
	//
	// The same three flags as the Plugin SDK's ObjectRef. They do not cover an
	// object the GC has found unreachable that nothing marked as garbage: that
	// state is in FUObjectItem's internal flags, which the SDK does not name.
	inline bool IsDead(SDK::EObjectFlags flags)
	{
		constexpr uint32_t kDead = static_cast<uint32_t>(SDK::EObjectFlags::BeginDestroyed)
			| static_cast<uint32_t>(SDK::EObjectFlags::FinishDestroyed)
			| static_cast<uint32_t>(SDK::EObjectFlags::MirroredGarbage);
		return (static_cast<uint32_t>(flags) & kDead) != 0;
	}
}
