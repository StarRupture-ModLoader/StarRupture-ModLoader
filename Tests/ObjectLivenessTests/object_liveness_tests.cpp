// Which object flags keep an object from being handed out of GObjects.

#include "hooks/game/gobject_walk/object_liveness.h"

#include <cstdio>

using Hooks::GObjectWalk::IsDead;
using Flags = SDK::EObjectFlags;

static int s_failed = 0;

static void Check(bool ok, const char* what)
{
	if (!ok)
		++s_failed;
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

static Flags Both(Flags a, Flags b)
{
	return static_cast<Flags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

int main()
{
	Check(!IsDead(Flags::NoFlags), "no flags is live");
	Check(!IsDead(Flags::ClassDefaultObject), "a class default object is live");
	Check(!IsDead(Both(Flags::Public, Flags::Transactional)), "ordinary flags are live");
	Check(IsDead(Flags::BeginDestroyed), "BeginDestroyed is dead");
	Check(IsDead(Flags::FinishDestroyed), "FinishDestroyed is dead");
	Check(IsDead(Flags::MirroredGarbage), "marked as garbage is dead");
	Check(IsDead(Both(Flags::Public, Flags::MirroredGarbage)), "garbage among other flags is dead");

	std::printf("%d failed\n", s_failed);
	return s_failed ? 1 : 0;
}
