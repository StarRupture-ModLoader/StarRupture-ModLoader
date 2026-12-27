#pragma once

#include <cstddef>
#include <cstdint>

// ---------------------------------------------------------------------------
// Where a hook's trampoline may sit, and whether the bytes stolen from the
// hooked function still work from there.
//
// The trampoline runs the instructions the patch overwrote, so every
// instruction whose operand is relative to its own address (a branch, a call,
// a [rip+disp32] access) has to be rewritten for its new address, and the new
// 32-bit displacement has to reach the same place. These helpers only compute;
// the Windows calls (VirtualQuery, VirtualAlloc) stay in Hook::InstallRaw.
// ---------------------------------------------------------------------------

namespace Hooks
{
	constexpr bool FitsInt32(int64_t v)
	{
		return v >= INT32_MIN && v <= INT32_MAX;
	}

	// ----- Relocating the stolen bytes ---------------------------------------

	enum class RelocKind
	{
		None,
		ShortJmp,    // EB rel8, rewritten as E9 rel32
		ShortJcc,    // 7x rel8, rewritten as 0F 8x rel32
		Rel32Branch, // E8 call / E9 jmp
		Rel32Jcc,    // 0F 8x
		RipRelative, // a ModRM [rip+disp32] operand
	};

	// Forms of instruction the length decoder or the relocator does not handle
	// (see GetInstructionLength). They are copied as they are, which is what
	// happened before the check existed; the hook installs, and the log says so.
	enum RelocGap : unsigned
	{
		GapNone            = 0,
		GapBadLength       = 1 << 0, // length unknown, or the instruction runs past the stolen bytes
		GapVex             = 1 << 1, // VEX / EVEX (C4, C5, 62)
		GapLoop            = 1 << 2, // loop / jrcxz (E0-E3)
		GapAccumulatorImm  = 1 << 3, // op AL/eAX, imm (04, 05, 0C, 0D, ... 3C, 3D, A8, A9)
		GapMoffs           = 1 << 4, // mov with a moffs operand (A0-A3)
		GapThreeByteRip    = 1 << 5, // 0F 38 / 0F 3A with a [rip+disp32] operand
		GapImmediateAsRip  = 1 << 6, // an immediate that reads like a [rip+disp32] ModRM
	};

	struct RelocResult
	{
		bool       ok = true;      // false: an operand cannot reach from this trampoline address
		size_t     written = 0;    // bytes written to `out`, the JMP back not included
		int        rewritten = 0;  // instructions given a new displacement

		// When !ok: the instruction that did not fit.
		RelocKind  kind = RelocKind::None;
		size_t     offset = 0;     // into the stolen bytes
		size_t     length = 0;
		uintptr_t  absTarget = 0;  // where its operand points
		bool       tooLow = false; // true: a higher trampoline address would reach it
		uint64_t   shift = 0;      // by how much the trampoline address has to move

		// First instruction of a form listed in RelocGap, and every kind seen.
		unsigned   gaps = GapNone;
		size_t     gapOffset = 0;
		size_t     gapLength = 0;
		unsigned   firstGap = GapNone;
	};

	// Writes the stolen bytes (`patchSize` bytes read from `srcAddr`, held in
	// `src`) as they have to run from `trampolineAddr`, into `out`, which must be
	// zeroed and hold at least 3 * patchSize + 16 bytes. Short branches grow:
	// EB to 5 bytes, 7x to 6.
	RelocResult RelocateStolen(const uint8_t* src, size_t patchSize, uintptr_t srcAddr,
	                           uintptr_t trampolineAddr, uint8_t* out);

	const char* RelocKindName(RelocKind kind);
	const char* RelocGapName(unsigned gap);

	// ----- Choosing the block ------------------------------------------------

	struct MemRegion
	{
		uintptr_t base = 0;
		size_t    size = 0;
		bool      free = false;
	};

	enum class Reach { Ok, TooLow, TooHigh };

	struct ReachResult
	{
		Reach    reach = Reach::Ok;
		uint64_t shift = 0; // the distance the block address has to move, when not Ok
	};

	constexpr uintptr_t kBlockGranularity = 64 * 1024;

	constexpr uintptr_t AlignDownTo(uintptr_t v, uintptr_t unit) { return v - v % unit; }
	constexpr uintptr_t AlignUpTo(uintptr_t v, uintptr_t unit) { return AlignDownTo(v + unit - 1, unit); }

	// Finds the free block nearest to `target` that is within int32 reach of it
	// and that `check` accepts, searching up from the target and down from it.
	// Writes up to two addresses, nearest first (one per direction), and returns
	// how many. The caller allocates; if the first fails it tries the second.
	//
	//   query(addr, region)  fills `region` with the pages from addr's page to the
	//                        end of the run that shares its state, as VirtualQuery
	//                        does (its base is not the start of the whole region);
	//                        false when there is none (past the address space)
	//   check(addr)          ReachResult for a block starting at addr: Ok, or
	//                        which way to move it (TooLow: higher addresses
	//                        reach, TooHigh: lower ones) and by how much
	//
	// Going up, the search ends when `check` says the other way, since every
	// block further along is worse; no more than 1000 regions are asked about.
	// Going down it walks up from the lowest reachable address, at most 20000 regions.
	template <class Query, class Check>
	int FindNearestBlocks(uintptr_t target, size_t blockSize, Query&& query, Check&& check, uintptr_t (&out)[2])
	{
		constexpr uintptr_t kReach = INT32_MAX;
		constexpr int kMaxRegions = 1000;
		constexpr int kMaxScanRegions = 20000;
		const uintptr_t lo = target > kReach + kBlockGranularity
			? AlignUpTo(target - kReach, kBlockGranularity) : kBlockGranularity;
		const uintptr_t hi = AlignDownTo(target + kReach, kBlockGranularity);

		uintptr_t up = 0;
		uintptr_t down = 0;
		MemRegion r;

		// Up: free regions in address order, the lowest fitting block of each.
		if (query(target, r))
		{
			uintptr_t addr = r.base + r.size;
			for (int i = 0; i < kMaxRegions && addr <= hi && addr > target && query(addr, r); ++i)
			{
				const uintptr_t end = r.base + r.size;
				if (r.free)
				{
					uintptr_t c = AlignUpTo(r.base > lo ? r.base : lo, kBlockGranularity);
					bool wrongWay = false;
					while (c <= hi && c + blockSize <= end)
					{
						const ReachResult rr = check(c);
						if (rr.reach == Reach::Ok)
						{
							up = c;
							break;
						}
						if (rr.reach == Reach::TooHigh)
						{
							wrongWay = true;
							break;
						}
						const uintptr_t next = AlignUpTo(c + static_cast<uintptr_t>(rr.shift), kBlockGranularity);
						c = next > c ? next : c + kBlockGranularity;
					}
					if (up || wrongWay)
						break;
				}
				if (end <= addr)
					break;
				addr = end;
			}
		}

		// Down: VirtualQuery reports the page it was given, not the start of the region, so the
		// regions are walked upward from the lowest address that reaches; the last free block
		// below the target that `check` accepts is the nearest one.
		uintptr_t addr = lo;
		for (int i = 0; i < kMaxScanRegions && addr < target && query(addr, r); ++i)
		{
			const uintptr_t end = r.base + r.size;
			if (r.free && end >= blockSize)
			{
				const uintptr_t lowest = AlignUpTo(r.base > lo ? r.base : lo, kBlockGranularity);
				uintptr_t c = AlignDownTo(end - blockSize, kBlockGranularity);
				while (c >= lowest)
				{
					const ReachResult rr = check(c);
					if (rr.reach == Reach::Ok)
					{
						down = c;
						break;
					}
					if (rr.reach == Reach::TooLow)
						break;
					const uintptr_t step = AlignUpTo(static_cast<uintptr_t>(rr.shift), kBlockGranularity);
					if (step == 0 || step > c - lowest)
						break;
					c -= step;
				}
			}
			if (end <= addr)
				break;
			addr = end;
		}

		int n = 0;
		if (up && down)
		{
			const bool upFirst = (up - target) <= (target - down);
			out[0] = upFirst ? up : down;
			out[1] = upFirst ? down : up;
			n = 2;
		}
		else if (up || down)
		{
			out[0] = up ? up : down;
			n = 1;
		}
		return n;
	}
}
