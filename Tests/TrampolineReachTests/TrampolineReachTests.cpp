// Where a hook's trampoline goes, and whether the stolen bytes still work from there.
// The tests feed byte strings to the loader's RelocateStolen, a fake memory map to
// FindNearestBlocks, and put one real patch on a function in a page of their own.

#include "hooks/hooks_common.h"
#include "hooks/trampoline_reach.h"
#include "logging/logger.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

using namespace Hooks;

// Warnings the loader logged, counted and the last format kept, so a test can say
// "this form produced exactly one WARN".
static int          g_warns = 0;
static std::wstring g_lastWarn;

namespace ModLoaderLogger
{
	void LogDebug(const wchar_t*, ...) {}
	void LogInfo(const wchar_t*, ...) {}
	void LogWarn(const wchar_t* format, ...)
	{
		++g_warns;
		g_lastWarn = format;
	}
	void LogError(const wchar_t*, ...) {}
	void LogMessage(const wchar_t*, ...) {}
}

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(x) Check((x), #x, __LINE__)
static void Check(bool ok, const char* what, int line)
{
	++g_checks;
	if (!ok)
	{
		++g_failures;
		printf("  FAIL line %d: %s\n", line, what);
	}
}

// --- Byte strings ------------------------------------------------------------

using Bytes = std::vector<uint8_t>;

static void Put32(Bytes& v, int32_t d)
{
	for (int i = 0; i < 4; ++i)
		v.push_back(static_cast<uint8_t>(static_cast<uint32_t>(d) >> (8 * i)));
}

static void Append(Bytes& to, const Bytes& more)
{
	to.insert(to.end(), more.begin(), more.end());
}

static int32_t DispTo(uintptr_t instrEnd, uintptr_t absTarget)
{
	return static_cast<int32_t>(static_cast<int64_t>(absTarget) - static_cast<int64_t>(instrEnd));
}

// mov rax, [rip+d] at `at`, reaching `abs` (7 bytes)
static Bytes MovRaxRip(uintptr_t at, uintptr_t abs)
{
	Bytes b{ 0x48, 0x8B, 0x05 };
	Put32(b, DispTo(at + 7, abs));
	return b;
}

// lea rcx, [rip+d] at `at`, reaching `abs` (7 bytes)
static Bytes LeaRcxRip(uintptr_t at, uintptr_t abs)
{
	Bytes b{ 0x48, 0x8D, 0x0D };
	Put32(b, DispTo(at + 7, abs));
	return b;
}

static int32_t I32At(const uint8_t* p, size_t off)
{
	int32_t v;
	memcpy(&v, p + off, sizeof(v));
	return v;
}

constexpr uintptr_t kSrc = 0x140001000;   // where the stolen bytes were read, as in the game's image

static RelocResult Reloc(const Bytes& src, uintptr_t srcAddr, uintptr_t tramp, uint8_t* out)
{
	return RelocateStolen(src.data(), src.size(), srcAddr, tramp, out);
}

static bool Reaches(const Bytes& src, uintptr_t srcAddr, uintptr_t tramp)
{
	uint8_t out[256]{};
	return Reloc(src, srcAddr, tramp, out).ok;
}

// --- The 32-bit range ----------------------------------------------------------

static void Test_FitsInt32AndAlignment()
{
	CHECK(FitsInt32(0));
	CHECK(FitsInt32(INT32_MAX));
	CHECK(FitsInt32(INT32_MIN));
	CHECK(!FitsInt32(static_cast<int64_t>(INT32_MAX) + 1));
	CHECK(!FitsInt32(static_cast<int64_t>(INT32_MIN) - 1));

	CHECK(AlignUpTo(0x10000, 0x10000) == 0x10000);
	CHECK(AlignUpTo(0x10001, 0x10000) == 0x20000);
	CHECK(AlignDownTo(0x1FFFF, 0x10000) == 0x10000);
	CHECK(AlignDownTo(0x20000, 0x10000) == 0x20000);
}

// --- RelocateStolen: operands that reach ---------------------------------------

static void Test_RipOperandIsRewrittenForTheNewAddress()
{
	const uintptr_t abs = kSrc + 0x2000;
	const Bytes src = MovRaxRip(kSrc, abs);
	for (uintptr_t tramp : { kSrc + 0x10000, kSrc + 0x70000000, kSrc - 0x70000000 })
	{
		uint8_t out[256]{};
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(r.ok);
		CHECK(r.written == 7);
		CHECK(r.rewritten == 1);
		CHECK(r.gaps == GapNone);
		CHECK(memcmp(out, src.data(), 3) == 0);
		CHECK(I32At(out, 3) == DispTo(tramp + 7, abs));
	}

	// Second instruction: the displacement is measured from the end of its own copy.
	Bytes two{ 0x90 };
	Append(two, MovRaxRip(kSrc + 1, abs));
	uint8_t out[256]{};
	const uintptr_t tramp = kSrc + 0x20000;
	const RelocResult r = Reloc(two, kSrc, tramp, out);
	CHECK(r.ok);
	CHECK(r.written == 8);
	CHECK(out[0] == 0x90);
	CHECK(I32At(out, 4) == DispTo(tramp + 8, abs));
}

static void Test_TheEdgeOfTheRange()
{
	const uintptr_t abs = kSrc + 0x2000;
	const Bytes src = MovRaxRip(kSrc, abs);
	// disp = abs - (tramp + 7). Pick tramp so that disp is exactly INT32_MAX.
	const uintptr_t tramp = abs - 7 - static_cast<uintptr_t>(INT32_MAX);
	uint8_t out[256]{};
	CHECK(Reloc(src, kSrc, tramp, out).ok);
	CHECK(I32At(out, 3) == INT32_MAX);

	uint8_t out2[256]{};
	const RelocResult over = Reloc(src, kSrc, tramp - 1, out2);
	CHECK(!over.ok);
	CHECK(over.tooLow);
	CHECK(over.shift == 1);

	// The other end: disp exactly INT32_MIN.
	const uintptr_t low = abs - 7 - static_cast<uintptr_t>(static_cast<int64_t>(INT32_MIN));
	uint8_t out3[256]{};
	CHECK(Reloc(src, kSrc, low, out3).ok);
	CHECK(I32At(out3, 3) == INT32_MIN);
	uint8_t out4[256]{};
	const RelocResult under = Reloc(src, kSrc, low + 1, out4);
	CHECK(!under.ok);
	CHECK(!under.tooLow);
	CHECK(under.shift == 1);
}

static void Test_BranchesAreRewrittenAndGrow()
{
	const uintptr_t tramp = kSrc + 0x1000000;
	uint8_t out[256]{};

	// EB rel8 -> E9 rel32
	{
		const Bytes src{ 0xEB, 0x10 };
		const uintptr_t abs = kSrc + 2 + 0x10;
		memset(out, 0, sizeof(out));
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(r.ok);
		CHECK(r.written == 5);
		CHECK(r.rewritten == 1);
		CHECK(out[0] == 0xE9);
		CHECK(I32At(out, 1) == DispTo(tramp + 5, abs));
	}
	// 74 rel8 (backwards: 75 F0) -> 0F 84 / 0F 85 rel32
	{
		const Bytes src{ 0x74, 0x05 };
		memset(out, 0, sizeof(out));
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(r.ok);
		CHECK(r.written == 6);
		CHECK(out[0] == 0x0F && out[1] == 0x84);
		CHECK(I32At(out, 2) == DispTo(tramp + 6, kSrc + 2 + 5));

		const Bytes back{ 0x75, 0xF0 };
		memset(out, 0, sizeof(out));
		const RelocResult b = Reloc(back, kSrc, tramp, out);
		CHECK(b.ok);
		CHECK(out[0] == 0x0F && out[1] == 0x85);
		CHECK(I32At(out, 2) == DispTo(tramp + 6, kSrc + 2 - 0x10));
	}
	// E8 call, E9 jmp: same length, new displacement
	for (uint8_t op : { 0xE8, 0xE9 })
	{
		const Bytes src{ op, 0x00, 0x01, 0x00, 0x00 };
		memset(out, 0, sizeof(out));
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(r.ok);
		CHECK(r.written == 5);
		CHECK(out[0] == op);
		CHECK(I32At(out, 1) == DispTo(tramp + 5, kSrc + 5 + 0x100));
	}
	// 0F 85 rel32
	{
		const Bytes src{ 0x0F, 0x85, 0x00, 0x00, 0x10, 0x00 };
		memset(out, 0, sizeof(out));
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(r.ok);
		CHECK(r.written == 6);
		CHECK(out[0] == 0x0F && out[1] == 0x85);
		CHECK(I32At(out, 2) == DispTo(tramp + 6, kSrc + 6 + 0x100000));
	}
	// A short branch grows, so what follows it moves: jmp short, then a rip load.
	{
		Bytes src{ 0xEB, 0x04 };
		const uintptr_t abs = kSrc + 0x3000;
		Append(src, MovRaxRip(kSrc + 2, abs));
		memset(out, 0, sizeof(out));
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(r.ok);
		CHECK(r.written == 12);
		CHECK(r.rewritten == 2);
		CHECK(I32At(out, 5 + 3) == DispTo(tramp + 12, abs));
	}
}

static void Test_BytesWithNoRelativeOperandAreCopiedWherever()
{
	Bytes src;
	for (const Bytes& i : {
		Bytes{ 0x48, 0x89, 0x5C, 0x24, 0x08 },                  // mov [rsp+8], rbx
		Bytes{ 0x57 },                                           // push rdi
		Bytes{ 0x48, 0x83, 0xEC, 0x20 },                         // sub rsp, 20h
		Bytes{ 0x48, 0x8B, 0xC4 },                               // mov rax, rsp
		Bytes{ 0x48, 0x8B, 0x45, 0xF8 },                         // mov rax, [rbp-8]
		Bytes{ 0x8B, 0x04, 0x25, 0x10, 0x00, 0x00, 0x00 },       // mov eax, [10h]: SIB absolute, not rip
		Bytes{ 0x66, 0x0F, 0x38, 0x00, 0xC1 },                   // pshufb xmm0, xmm1
	})
		Append(src, i);

	for (uintptr_t tramp : { uintptr_t(0x10000), kSrc + 0x7FFFFFFF0000 })
	{
		uint8_t out[256]{};
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(r.ok);
		CHECK(r.written == src.size());
		CHECK(r.rewritten == 0);
		CHECK(r.gaps == GapNone);
		CHECK(memcmp(out, src.data(), src.size()) == 0);
	}
}

// --- RelocateStolen: operands that do not reach --------------------------------

static void Test_AnOperandOutOfRangeFailsAndSaysWhichWay()
{
	const uintptr_t abs = kSrc + 0x2000;
	const Bytes src = MovRaxRip(kSrc, abs);

	// A trampoline far above the operand: lower addresses reach.
	{
		const uintptr_t tramp = kSrc + 0x90000000;
		uint8_t out[256]{};
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(!r.ok);
		CHECK(r.kind == RelocKind::RipRelative);
		CHECK(r.offset == 0);
		CHECK(r.length == 7);
		CHECK(r.absTarget == abs);
		CHECK(!r.tooLow);
		CHECK(r.shift != 0);
		CHECK(Reaches(src, kSrc, tramp - r.shift));
		CHECK(!Reaches(src, kSrc, tramp - r.shift + 1));
	}
	// Far below: higher addresses reach.
	{
		const uintptr_t tramp = kSrc - 0x90000000;
		uint8_t out[256]{};
		const RelocResult r = Reloc(src, kSrc, tramp, out);
		CHECK(!r.ok);
		CHECK(r.kind == RelocKind::RipRelative);
		CHECK(r.tooLow);
		CHECK(r.shift != 0);
		CHECK(Reaches(src, kSrc, tramp + r.shift));
		CHECK(!Reaches(src, kSrc, tramp + r.shift - 1));
	}
	// The instruction named is the one that failed, not the first.
	{
		Bytes two{ 0x90, 0x48, 0x89, 0xD8 };       // nop; mov rax, rbx
		Append(two, MovRaxRip(kSrc + 4, abs));
		uint8_t out[256]{};
		const RelocResult r = Reloc(two, kSrc, kSrc + 0x90000000, out);
		CHECK(!r.ok);
		CHECK(r.offset == 4);
		CHECK(r.length == 7);
	}
}

static void Test_EveryBranchKindFailsClosed()
{
	const uintptr_t farTramp = kSrc + 0x90000000;
	struct Case { const char* name; Bytes bytes; RelocKind kind; uintptr_t abs; };
	const Case cases[] = {
		{ "EB",       { 0xEB, 0x10 },                          RelocKind::ShortJmp,    kSrc + 2 + 0x10 },
		{ "74",       { 0x74, 0x10 },                          RelocKind::ShortJcc,    kSrc + 2 + 0x10 },
		{ "E8",       { 0xE8, 0x00, 0x01, 0x00, 0x00 },        RelocKind::Rel32Branch, kSrc + 5 + 0x100 },
		{ "E9",       { 0xE9, 0x00, 0x01, 0x00, 0x00 },        RelocKind::Rel32Branch, kSrc + 5 + 0x100 },
		{ "0F 84",    { 0x0F, 0x84, 0x00, 0x01, 0x00, 0x00 },  RelocKind::Rel32Jcc,    kSrc + 6 + 0x100 },
	};
	for (const Case& c : cases)
	{
		uint8_t out[256]{};
		const RelocResult r = Reloc(c.bytes, kSrc, farTramp, out);
		if (r.ok || r.kind != c.kind || r.absTarget != c.abs || r.offset != 0 || r.length != c.bytes.size())
		{
			printf("  %s did not fail closed as expected\n", c.name);
			CHECK(false);
		}
		else
			CHECK(true);
		CHECK(Reaches(c.bytes, kSrc, r.tooLow ? farTramp + r.shift : farTramp - r.shift));
	}
}

// --- RelocateStolen: forms the decoder does not handle -------------------------

static void Test_DecoderGapFormsAreCopiedAndFlagged()
{
	// mayChange: the decoder cuts this form wrongly, so a later piece can read like a [rip+disp32]
	// operand and is rewritten when the new displacement fits (as before the reach check existed).
	struct Case { const char* name; Bytes bytes; unsigned gap; bool mayChange = false; };
	Bytes pshufbRip{ 0x66, 0x0F, 0x38, 0x00, 0x05 };
	Put32(pshufbRip, 0x1000);
	Bytes vmovsdRip{ 0xC5, 0xFB, 0x10, 0x05 };
	Put32(vmovsdRip, 0x1000);
	const Case cases[] = {
		{ "vzeroupper",         { 0xC5, 0xF8, 0x77 },                         GapVex },
		{ "vmovsd [rip+d]",     vmovsdRip,                                    GapVex, true },
		{ "loop",               { 0xE2, 0xFE },                               GapLoop },
		{ "jrcxz",              { 0xE3, 0x05 },                               GapLoop },
		{ "cmp al, imm8",       { 0x3C, 0x41 },                               GapAccumulatorImm },
		{ "add eax, imm32",     { 0x05, 0x00, 0x01, 0x00, 0x00 },             GapAccumulatorImm },
		{ "test al, imm8",      { 0xA8, 0x01 },                               GapAccumulatorImm },
		{ "mov eax, moffs",     { 0xA1, 1, 2, 3, 4, 5, 6, 7, 8 },             GapMoffs },
		{ "pshufb xmm0,[rip+d]", pshufbRip,                                    GapThreeByteRip },
	};

	for (const Case& c : cases)
	{
		for (uintptr_t tramp : { kSrc + 0x10000, kSrc + 0x7FFFFFFF0000 })
		{
			uint8_t out[256]{};
			const RelocResult r = Reloc(c.bytes, kSrc, tramp, out);
			// The decoder gets the length of most of these wrong, so the flag may be GapBadLength
			// instead of the form's own; what matters is that it is flagged, never refused, and copied.
			const bool same = memcmp(out, c.bytes.data(), c.bytes.size()) == 0;
			const bool good = r.ok && (r.gaps & (c.gap | GapBadLength)) && r.gapOffset == 0
			                  && r.written == c.bytes.size() && (same || c.mayChange);
			if (!good)
				printf("  %s: ok=%d gaps=%x written=%zu\n", c.name, r.ok, r.gaps, r.written);
			CHECK(good);
		}
	}
}

static void Test_AnImmediateThatReadsLikeRipIsNotAnOperand()
{
	// mov eax, 5: the bytes 05 00 00 00 look like a [rip+disp32] ModRM and displacement.
	// It is flagged, never fails the hook, and is left alone when the rewrite would not fit.
	const Bytes src{ 0xB8, 0x05, 0x00, 0x00, 0x00 };
	{
		uint8_t out[256]{};
		const RelocResult r = Reloc(src, kSrc, kSrc + 0x10000, out);
		CHECK(r.ok);
		CHECK(r.written == 5);
		CHECK(r.gaps & GapImmediateAsRip);
	}
	{
		uint8_t out[256]{};
		const RelocResult r = Reloc(src, kSrc, kSrc + 0x7FFFFFFF0000, out);
		CHECK(r.ok);
		CHECK(r.gaps & GapImmediateAsRip);
		CHECK(memcmp(out, src.data(), src.size()) == 0);
	}
}

static void Test_AnInstructionThatRunsPastTheStolenBytesIsCopied()
{
	const Bytes src{ 0x48, 0x8B, 0x05, 0x00, 0x00 };   // a rip load cut short after 5 bytes
	uint8_t out[256]{};
	const RelocResult r = Reloc(src, kSrc, kSrc + 0x10000, out);
	CHECK(r.ok);
	CHECK(r.gaps & GapBadLength);
	CHECK(r.written == src.size());
	CHECK(memcmp(out, src.data(), src.size()) == 0);
}

static void Test_ARealFailureAfterAFormWithAKnownLengthStillFails()
{
	// pshufb xmm0, [rip+d] is flagged but its length is right, so what follows is read correctly.
	Bytes src{ 0x66, 0x0F, 0x38, 0x00, 0x05 };
	Put32(src, 0x100);
	Append(src, MovRaxRip(kSrc + 9, kSrc + 0x2000));
	uint8_t out[256]{};
	const RelocResult r = Reloc(src, kSrc, kSrc + 0x90000000, out);
	CHECK(!r.ok);
	CHECK(r.kind == RelocKind::RipRelative);
	CHECK(r.offset == 9);
	CHECK(r.gaps == GapThreeByteRip);
}

static void Test_AfterAFormWithAnUnreliableLengthNothingIsRefused()
{
	// The decoder cuts the bytes after cmp al, imm8 in the wrong places, so the rip load that
	// follows may not be one: it is copied as before, with a flag, and never refuses the hook.
	Bytes src{ 0x3C, 0x41 };
	Append(src, MovRaxRip(kSrc + 2, kSrc + 0x2000));
	uint8_t out[256]{};
	const RelocResult r = Reloc(src, kSrc, kSrc + 0x90000000, out);
	CHECK(r.ok);
	CHECK(r.gaps != GapNone);
	CHECK(r.written == src.size());

	// The first gap is the one reported.
	const Bytes many{ 0x90, 0x3C, 0x41, 0xC5, 0xF8, 0x77 };
	uint8_t out2[256]{};
	const RelocResult g = Reloc(many, kSrc, kSrc + 0x10000, out2);
	CHECK(g.ok);
	CHECK(g.gaps != GapNone);
	CHECK(g.gapOffset == 1);
	CHECK(g.firstGap != GapNone);
}

// --- FindNearestBlocks ----------------------------------------------------------

struct FakeMemory
{
	std::vector<MemRegion> regions;

	// Like VirtualQuery: the base is the page of `addr`, and the size counts forward from that
	// page to the end of the region, not from the start of the region.
	bool Query(uintptr_t addr, MemRegion& out) const
	{
		const uintptr_t page = addr & ~static_cast<uintptr_t>(0xFFF);
		for (const MemRegion& m : regions)
			if (addr >= m.base && addr - m.base < m.size)
			{
				out.base = page > m.base ? page : m.base;
				out.size = m.base + m.size - out.base;
				out.free = m.free;
				return true;
			}
		return false;
	}

	bool FreeBlock(uintptr_t c, size_t size) const
	{
		MemRegion r;
		return Query(c, r) && r.free && c + size <= r.base + r.size;
	}
};

static MemRegion Free(uintptr_t base, uintptr_t end) { return MemRegion{ base, static_cast<size_t>(end - base), true }; }
static MemRegion Used(uintptr_t base, uintptr_t end) { return MemRegion{ base, static_cast<size_t>(end - base), false }; }

// The check InstallRaw uses: a block is good when RelocateStolen can make the stolen bytes work from it.
struct StolenCheck
{
	const Bytes& stolen;
	uintptr_t    target;

	ReachResult operator()(uintptr_t block) const
	{
		uint8_t scratch[512]{};
		const RelocResult a = RelocateStolen(stolen.data(), stolen.size(), target, block, scratch);
		if (a.ok)
			return ReachResult{};
		return ReachResult{ a.tooLow ? Reach::TooLow : Reach::TooHigh, a.shift };
	}
};

static int Find(const FakeMemory& mem, uintptr_t target, size_t blockSize, const Bytes& stolen, uintptr_t (&out)[2])
{
	out[0] = out[1] = 0;
	return FindNearestBlocks(
		target, blockSize,
		[&](uintptr_t a, MemRegion& r) { return mem.Query(a, r); },
		StolenCheck{ stolen, target }, out);
}

// What the loader did before: the lowest free block at or above the bottom of the target's 2 GB window.
static uintptr_t OldChoice(const FakeMemory& mem, uintptr_t target, size_t blockSize)
{
	const uintptr_t lo = AlignUpTo(target - INT32_MAX, kBlockGranularity);
	for (const MemRegion& m : mem.regions)
	{
		const uintptr_t end = m.base + m.size;
		if (!m.free || end <= lo)
			continue;
		const uintptr_t c = AlignUpTo(m.base > lo ? m.base : lo, kBlockGranularity);
		if (c + blockSize <= end)
			return c;
	}
	return 0;
}

constexpr size_t kBlock = 100;

// A 64-bit image at 0x140000000 with the free space around it laid out like a PC with the
// address space below it taken, as seen on some AMD machines.
static FakeMemory AmdLike()
{
	FakeMemory m;
	m.regions = {
		Free(0x10000, 0xB0000000),
		Used(0xB0000000, 0xC1000000),
		Free(0xC1000000, 0x140000000),
		Used(0x140000000, 0x148000000),   // the game image
		Free(0x148000000, 0x7FFFFFFF0000),
	};
	return m;
}

static void Test_TheBlockNextToTheImageIsChosenNotTheFarthest()
{
	const FakeMemory mem = AmdLike();
	const uintptr_t abs = kSrc + 0x6000000;   // both operands sit well inside the image
	Bytes stolen = MovRaxRip(kSrc, abs);
	Append(stolen, LeaRcxRip(kSrc + 7, abs + 0x100));

	uintptr_t out[2];
	const int n = Find(mem, kSrc, kBlock, stolen, out);
	CHECK(n == 2);
	CHECK(out[0] == 0x13FFF0000);    // just below the image: nearest
	CHECK(out[1] == 0x148000000);    // just above it
	for (int i = 0; i < n; ++i)
	{
		CHECK(out[i] % kBlockGranularity == 0);
		CHECK(mem.FreeBlock(out[i], kBlock));
		CHECK(Reaches(stolen, kSrc, out[i]));
		CHECK(FitsInt32(static_cast<int64_t>(out[i]) - static_cast<int64_t>(kSrc)));
	}

	// The old choice sat at the bottom of the window, and the operands did not reach from it.
	const uintptr_t old = OldChoice(mem, kSrc, kBlock);
	CHECK(old == 0xC1000000);
	CHECK(!Reaches(stolen, kSrc, old));
}

static void Test_OnlyAboveWhenNothingBelowReaches()
{
	FakeMemory mem;
	mem.regions = {
		Free(0x10000, 0xB0000000),
		Used(0xB0000000, 0x148000000),   // everything from there through the image is taken
		Free(0x148000000, 0x7FFFFFFF0000),
	};
	const uintptr_t abs = kSrc + 0x6000000;
	const Bytes stolen = MovRaxRip(kSrc, abs);

	uintptr_t out[2];
	const int n = Find(mem, kSrc, kBlock, stolen, out);
	CHECK(n == 1);
	CHECK(out[0] == 0x148000000);
	CHECK(Reaches(stolen, kSrc, out[0]));
}

static void Test_OnlyBelowWhenNothingAboveIsFree()
{
	FakeMemory mem;
	mem.regions = {
		Free(0x10000, 0x140000000),
		Used(0x140000000, 0x7FFFFFFF0000),
	};
	const Bytes stolen = MovRaxRip(kSrc, kSrc + 0x100);

	uintptr_t out[2];
	const int n = Find(mem, kSrc, kBlock, stolen, out);
	CHECK(n == 1);
	CHECK(out[0] == 0x13FFF0000);
	CHECK(Reaches(stolen, kSrc, out[0]));
}

static void Test_ATargetDeepInsideTheImageStillFindsSpaceBelow()
{
	// VirtualQuery gives the page asked about, not the start of the region, so the walk down
	// has to cope with a target 96 MB into the image and nothing free above it.
	FakeMemory mem;
	mem.regions = {
		Free(0x10000, 0x140000000),
		Used(0x140000000, 0x7FFFFFFF0000),
	};
	const uintptr_t target = kSrc + 0x6000000;
	const Bytes stolen = MovRaxRip(target, target + 0x100);

	uintptr_t out[2];
	const int n = Find(mem, target, kBlock, stolen, out);
	CHECK(n == 1);
	CHECK(out[0] == 0x13FFF0000);
	CHECK(Reaches(stolen, target, out[0]));
}

static void Test_TheNearerSideComesFirst()
{
	FakeMemory mem;
	mem.regions = {
		Free(0x10000, 0x130000000),
		Used(0x130000000, 0x140000000),
		Used(0x140000000, 0x142000000),   // the image
		Free(0x142000000, 0x7FFFFFFF0000),
	};
	const Bytes stolen = MovRaxRip(kSrc, kSrc + 0x100);

	uintptr_t out[2];
	const int n = Find(mem, kSrc, kBlock, stolen, out);
	CHECK(n == 2);
	CHECK(out[0] == 0x142000000);    // 32 MB away
	CHECK(out[1] == 0x12FFF0000);    // 256 MB away
}

static void Test_OccupiedAndTooSmallRegionsAreSkipped()
{
	FakeMemory mem;
	mem.regions = {
		Used(0x10000, 0x140000000),
		Used(0x140000000, 0x148000000),
		Free(0x148000000, 0x148010000),   // 64 KB: too small for the block below
		Used(0x148010000, 0x149000000),
		Free(0x149000000, 0x7FFFFFFF0000),
	};
	const Bytes stolen = MovRaxRip(kSrc, kSrc + 0x100);

	uintptr_t out[2];
	const int n = Find(mem, kSrc, 0x20000, stolen, out);
	CHECK(n == 1);
	CHECK(out[0] == 0x149000000);
}

static void Test_ABlockThatDoesNotReachIsNotOffered()
{
	// The operand sits at the top of the target's window: the block just below the image is out of
	// its reach, the one above is not.
	FakeMemory mem;
	mem.regions = {
		Free(0x10000, 0x140000000),
		Used(0x140000000, 0x148000000),
		Free(0x148000000, 0x7FFFFFFF0000),
	};
	const uintptr_t abs = kSrc + 0x7FFFF000;
	const Bytes stolen = MovRaxRip(kSrc, abs);

	uintptr_t out[2];
	const int n = Find(mem, kSrc, kBlock, stolen, out);
	CHECK(n == 1);
	CHECK(out[0] == 0x148000000);
	CHECK(mem.FreeBlock(out[0], kBlock));
	CHECK(Reaches(stolen, kSrc, out[0]));
	CHECK(!Reaches(stolen, kSrc, 0x13FFF0000));
}

static void Test_NoCandidateWhenOnlyTheFunctionItselfReaches()
{
	const FakeMemory mem = AmdLike();
	// Operands at both ends of the 32-bit range: the only address that reaches both is the
	// function's own, which is taken.
	Bytes stolen = MovRaxRip(kSrc, kSrc + 7 + static_cast<uintptr_t>(static_cast<int64_t>(INT32_MIN)));
	Append(stolen, LeaRcxRip(kSrc + 7, kSrc + 14 + static_cast<uintptr_t>(INT32_MAX)));

	uintptr_t out[2];
	CHECK(Find(mem, kSrc, kBlock, stolen, out) == 0);
	CHECK(Reaches(stolen, kSrc, kSrc));
	CHECK(!Reaches(stolen, kSrc, kSrc + 1));
	CHECK(!Reaches(stolen, kSrc, kSrc - 1));
}

static void Test_NoCandidateWhenNothingIsFree()
{
	FakeMemory mem;
	mem.regions = { Used(0x10000, 0x7FFFFFFF0000) };
	const Bytes stolen = MovRaxRip(kSrc, kSrc + 0x100);

	uintptr_t out[2];
	CHECK(Find(mem, kSrc, kBlock, stolen, out) == 0);

	// A target near the bottom of memory: the window starts at the first granule, not below zero.
	FakeMemory low;
	low.regions = { Used(0x10000, 0x20000), Free(0x20000, 0x80000000) };
	uintptr_t out2[2];
	const Bytes plain{ 0x90 };
	const int n = Find(low, 0x10100, kBlock, plain, out2);
	CHECK(n == 1);
	CHECK(out2[0] == 0x20000);
}

// --- Hook::InstallRaw on real code ----------------------------------------------

using Fn = uint64_t (*)(uint64_t);
static Fn g_realOriginal = nullptr;
static uint64_t RealDetour(uint64_t x) { return g_realOriginal(x) * 2; }

static uint8_t* NewCodePage()
{
	uint8_t* page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
	memset(page, 0xCC, 4096);
	return page;
}

static void Test_InstallRawKeepsARipOperandWorking()
{
	uint8_t* page = NewCodePage();
	const uint64_t value = 1000;
	memcpy(page + 0x100, &value, sizeof(value));

	// uint64_t f(uint64_t x) { return value + x + 1; } with value in the same page
	Bytes code = MovRaxRip(reinterpret_cast<uintptr_t>(page), reinterpret_cast<uintptr_t>(page) + 0x100);
	Append(code, { 0x48, 0x01, 0xC8 });          // add rax, rcx
	Append(code, { 0x48, 0x83, 0xC0, 0x01 });    // add rax, 1
	code.push_back(0xC3);
	memcpy(page, code.data(), code.size());
	FlushInstructionCache(GetCurrentProcess(), page, 4096);

	const Fn fn = reinterpret_cast<Fn>(page);
	CHECK(fn(5) == 1006);

	g_warns = 0;
	Hook h;
	void* original = nullptr;
	const bool ok = h.InstallRaw(reinterpret_cast<uintptr_t>(page), reinterpret_cast<void*>(&RealDetour), &original,
	                             "TestPlugin", "RipFunction");
	CHECK(ok);
	CHECK(h.installed);
	CHECK(h.patchSize == 14);
	CHECK(g_warns == 0);
	if (ok)
	{
		const int64_t away = static_cast<int64_t>(reinterpret_cast<uintptr_t>(h.trampoline)) - static_cast<int64_t>(reinterpret_cast<uintptr_t>(page));
		CHECK(FitsInt32(away));
		CHECK(original == h.trampoline);

		g_realOriginal = reinterpret_cast<Fn>(original);
		CHECK(g_realOriginal(5) == 1006);   // the trampoline runs the stolen load
		CHECK(fn(5) == 2012);               // through the detour
		h.RemoveRaw();
		CHECK(fn(5) == 1006);
	}
	VirtualFree(page, 0, MEM_RELEASE);
}

static void Test_InstallRawFailsClosedWhenNoBlockReaches()
{
	uint8_t* page = NewCodePage();
	const uintptr_t at = reinterpret_cast<uintptr_t>(page);

	// Two operands at the very ends of the 32-bit range: the only address that reaches both is the
	// page itself, which is taken.
	Bytes code{ 0x48, 0x8B, 0x05 };
	Put32(code, INT32_MIN);                      // mov rax, [rip-2GB]
	Append(code, { 0x48, 0x8D, 0x0D });
	Put32(code, INT32_MAX);                      // lea rcx, [rip+2GB]
	code.push_back(0xC3);
	memcpy(page, code.data(), code.size());
	FlushInstructionCache(GetCurrentProcess(), page, 4096);
	uint8_t before[4096];
	memcpy(before, page, sizeof(before));

	g_warns = 0;
	g_lastWarn.clear();
	Hook h;
	void* original = nullptr;
	const bool ok = h.InstallRaw(at, reinterpret_cast<void*>(&RealDetour), &original, "TestPlugin", "FarOperands");
	CHECK(!ok);
	CHECK(!h.installed);
	CHECK(h.trampoline == nullptr);
	CHECK(original == nullptr);
	CHECK(memcmp(before, page, sizeof(before)) == 0);   // nothing written to the function
	CHECK(g_warns >= 1);
	CHECK(g_lastWarn.find(L"not hooking") != std::wstring::npos);
	VirtualFree(page, 0, MEM_RELEASE);
}

static void Test_InstallRawWarnsOnAFormItDoesNotRewrite()
{
	uint8_t* page = NewCodePage();
	// cmp al, 41h is an AL immediate form the relocator does not rewrite; it is copied as before.
	const Bytes code{ 0x3C, 0x41, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0xC3 };
	memcpy(page, code.data(), code.size());
	FlushInstructionCache(GetCurrentProcess(), page, 4096);

	g_warns = 0;
	g_lastWarn.clear();
	Hook h;
	void* original = nullptr;
	const bool ok = h.InstallRaw(reinterpret_cast<uintptr_t>(page), reinterpret_cast<void*>(&RealDetour), &original,
	                             "TestPlugin", "AlImmediate");
	CHECK(ok);
	CHECK(g_warns == 1);
	CHECK(g_lastWarn.find(L"does not rewrite") != std::wstring::npos);
	if (ok)
		h.RemoveRaw();
	VirtualFree(page, 0, MEM_RELEASE);
}

int main()
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	setvbuf(stdout, nullptr, _IONBF, 0);

	struct { const char* name; void (*run)(); } const kTests[] = {
#define T(f) { #f, f }
		T(Test_FitsInt32AndAlignment),
		T(Test_RipOperandIsRewrittenForTheNewAddress),
		T(Test_TheEdgeOfTheRange),
		T(Test_BranchesAreRewrittenAndGrow),
		T(Test_BytesWithNoRelativeOperandAreCopiedWherever),
		T(Test_AnOperandOutOfRangeFailsAndSaysWhichWay),
		T(Test_EveryBranchKindFailsClosed),
		T(Test_DecoderGapFormsAreCopiedAndFlagged),
		T(Test_AnImmediateThatReadsLikeRipIsNotAnOperand),
		T(Test_AnInstructionThatRunsPastTheStolenBytesIsCopied),
		T(Test_ARealFailureAfterAFormWithAKnownLengthStillFails),
		T(Test_AfterAFormWithAnUnreliableLengthNothingIsRefused),
		T(Test_TheBlockNextToTheImageIsChosenNotTheFarthest),
		T(Test_OnlyAboveWhenNothingBelowReaches),
		T(Test_OnlyBelowWhenNothingAboveIsFree),
		T(Test_ATargetDeepInsideTheImageStillFindsSpaceBelow),
		T(Test_TheNearerSideComesFirst),
		T(Test_OccupiedAndTooSmallRegionsAreSkipped),
		T(Test_ABlockThatDoesNotReachIsNotOffered),
		T(Test_NoCandidateWhenOnlyTheFunctionItselfReaches),
		T(Test_NoCandidateWhenNothingIsFree),
		T(Test_InstallRawKeepsARipOperandWorking),
		T(Test_InstallRawFailsClosedWhenNoBlockReaches),
		T(Test_InstallRawWarnsOnAFormItDoesNotRewrite),
#undef T
	};

	for (const auto& t : kTests)
	{
		printf("%s\n", t.name);
		t.run();
	}

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
