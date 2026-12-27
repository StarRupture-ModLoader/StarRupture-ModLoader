// Which object flags, and which FUObjectItem bit, keep an object from being
// handed out of GObjects.

#include "hooks/game/gobject_walk/object_liveness.h"

#include <cstdio>

using Hooks::GObjectWalk::IsDead;
using Hooks::GObjectWalk::IsUnreachable;
using Hooks::GObjectWalk::UnreachableBit;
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

	// The bit as a version map row places it: mask 0x10 of byte 0xB.
	const UnreachableBit row{ 0xB, 0x10 };
	const UnreachableBit noRow{};
	unsigned char item[24] = {};
	Check(!IsUnreachable(item, row), "a clear bit is reachable");
	item[0xB] = 0x10;
	Check(IsUnreachable(item, row), "the row's bit set is unreachable");
	Check(!IsUnreachable(item, noRow), "with no row nothing is unreachable");
	item[0xB] = 0xEF;
	item[0xA] = 0x10;
	Check(!IsUnreachable(item, row), "no other bit of the byte, and no other byte, counts");
	Check(!IsUnreachable(nullptr, row), "a missing item is not unreachable");

	std::printf("%d failed\n", s_failed);
	return s_failed ? 1 : 0;
}
