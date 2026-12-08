#include "hooks/hooks_common.h"
#include "hooks/hook_broker.h"
#include "hooks/trampoline_reach.h"
#include <cstring>
#include <malloc.h>
#include <cstdio>
#include "logging/logger.h"  // Add ModLoader logger

// ---------------------------------------------------------------------------
// Lightweight x64 instruction length decoder
// Based on length disassembly engine (LDE) principles
// ---------------------------------------------------------------------------

namespace Hooks
{
	// Check if byte is a legacy prefix
	static bool IsLegacyPrefix(uint8_t b)
	{
		return (b == 0xF0 || b == 0xF2 || b == 0xF3 || // LOCK, REPNE, REP
			b == 0x2E || b == 0x36 || b == 0x3E || // Segment overrides
			b == 0x26 || b == 0x64 || b == 0x65 ||
			b == 0x66 || b == 0x67); // Operand/Address size
	}

	// Check if byte is a REX prefix (0x40-0x4F)
	static bool IsRex(uint8_t b)
	{
		return (b >= 0x40 && b <= 0x4F);
	}

	size_t GetInstructionLength(const uint8_t* code, InstrLayout* layout)
	{
		if (layout)
			*layout = InstrLayout{};

		if (!code)
		{
			ModLoaderLogger::LogMessage(L"[Hooks] GetInstructionLength: null code pointer");
			return 0;
		}

		const uint8_t* start = code;
		size_t len = 0;
		bool hasRexW = false;

		// Skip legacy prefixes
		while (len < 15 && IsLegacyPrefix(*code))
		{
			code++;
			len++;
		}

		// Skip REX prefix (x64) and check for REX.W
		if (len < 15 && IsRex(*code))
		{
			hasRexW = (*code & 0x08) != 0; // REX.W bit
			code++;
			len++;
		}

		if (len >= 15)
		{
			ModLoaderLogger::LogMessage(L"[Hooks] GetInstructionLength: too many prefixes (>15 bytes)");
			return 15;
		}

		// Read opcode
		uint8_t opcode = *code++;
		len++;

		bool hasModRM = false;
		size_t immSize = 0;
		size_t dispSize = 0;

		// Two-byte opcode (0F xx)
		if (opcode == 0x0F)
		{
			if (len >= 15)
			{
				ModLoaderLogger::LogMessage(L"[Hooks] GetInstructionLength: instruction too long");
				return 15;
			}

			opcode = *code++;
			len++;

			// Three-byte opcode (0F 38 xx or 0F 3A xx)
			if (opcode == 0x38 || opcode == 0x3A)
			{
				if (len >= 15)
				{
					ModLoaderLogger::LogMessage(L"[Hooks] GetInstructionLength: instruction too long");
					return 15;
				}

				code++;
				len++;
				hasModRM = true;
				if (opcode == 0x3A)
					immSize = 1; // Most 0F 3A instructions have imm8
			}
			else if (opcode >= 0x80 && opcode <= 0x8F)
			{
				// Two-byte Jcc rel32: 0F 80..0F 8F — 4-byte immediate, NO ModRM
				hasModRM = false;
				immSize = 4;
			}
			else
			{
				// Most 0F xx instructions have ModR/M
				hasModRM = true;
			}
		}
		else
		{
			// Single-byte opcode - determine if it has ModR/M
			switch (opcode)
			{
			// Instructions WITHOUT ModR/M
			case 0x50:
			case 0x51:
			case 0x52:
			case 0x53: // PUSH r64
			case 0x54:
			case 0x55:
			case 0x56:
			case 0x57:
			case 0x58:
			case 0x59:
			case 0x5A:
			case 0x5B: // POP r64
			case 0x5C:
			case 0x5D:
			case 0x5E:
			case 0x5F:
			case 0x90:
			case 0x91:
			case 0x92:
			case 0x93: // XCHG, NOP
			case 0x94:
			case 0x95:
			case 0x96:
			case 0x97:
			case 0x98:
			case 0x99:
			case 0x9C:
			case 0x9D: // CBW, CWD, PUSHF, POPF
			case 0x9E:
			case 0x9F: // SAHF, LAHF
			case 0xC3:
			case 0xC9:
			case 0xCC:
			case 0xF4: // RET, LEAVE, INT3, HLT
			case 0xC2: // RET imm16
				if (opcode == 0xC2)
					immSize = 2;
				hasModRM = false;
				break;

			// Instructions with immediate values (no ModR/M)
			case 0xB0:
			case 0xB1:
			case 0xB2:
			case 0xB3: // MOV r8, imm8
			case 0xB4:
			case 0xB5:
			case 0xB6:
			case 0xB7:
				immSize = 1;
				hasModRM = false;
				break;

			case 0xB8:
			case 0xB9:
			case 0xBA:
			case 0xBB: // MOV r32/r64, imm32/imm64
			case 0xBC:
			case 0xBD:
			case 0xBE:
			case 0xBF:
				// With REX.W: imm64 (8 bytes), without: imm32 (4 bytes)
				immSize = hasRexW ? 8 : 4;
				hasModRM = false;
				break;

			case 0x6A: // PUSH imm8
				immSize = 1;
				hasModRM = false;
				break;

			case 0x68: // PUSH imm32
				immSize = 4;
				hasModRM = false;
				break;

			case 0xE8:
			case 0xE9: // CALL, JMP rel32
				immSize = 4;
				hasModRM = false;
				break;

			case 0xEB: // JMP rel8
			case 0x70:
			case 0x71:
			case 0x72:
			case 0x73: // Jcc rel8
			case 0x74:
			case 0x75:
			case 0x76:
			case 0x77:
			case 0x78:
			case 0x79:
			case 0x7A:
			case 0x7B:
			case 0x7C:
			case 0x7D:
			case 0x7E:
			case 0x7F:
				immSize = 1;
				hasModRM = false;
				break;

			// Arithmetic/logic with immediate operands (have ModR/M + immediate)
			case 0x80:
			case 0x82: // ADD/OR/ADC/SBB/AND/SUB/XOR/CMP r/m8, imm8
				hasModRM = true;
				immSize = 1;
				break;

			case 0x81: // ADD/OR/ADC/SBB/AND/SUB/XOR/CMP r/m32/64, imm32
				hasModRM = true;
				immSize = 4;
				break;

			case 0x83: // ADD/OR/ADC/SBB/AND/SUB/XOR/CMP r/m32/64, imm8 (sign-extended)
				hasModRM = true;
				immSize = 1;
				break;

			case 0xC0:
			case 0xC1: // Shift/rotate r/m by imm8
				hasModRM = true;
				immSize = 1;
				break;

			case 0xC6: // MOV r/m8, imm8
				hasModRM = true;
				immSize = 1;
				break;

			case 0xC7: // MOV r/m32/64, imm32
				hasModRM = true;
				immSize = 4;
				break;

			case 0x69: // IMUL r32/64, r/m32/64, imm32
				hasModRM = true;
				immSize = 4;
				break;

			case 0x6B: // IMUL r32/64, r/m32/64, imm8
				hasModRM = true;
				immSize = 1;
				break;

			case 0xF6: // TEST/NOT/NEG/MUL/IMUL/DIV/IDIV r/m8
			case 0xF7: // TEST/NOT/NEG/MUL/IMUL/DIV/IDIV r/m32/64
				// reg field of ModRM determines whether there's an immediate:
				// /0 (TEST) and /1 (TEST) have an immediate; /2-/7 do not.
				// We must peek at the ModRM byte to decide.
				hasModRM = true;
				if (len < 15)
				{
					uint8_t modrm_peek = code[0]; // next byte is ModRM
					uint8_t reg_field = (modrm_peek >> 3) & 0x07;
					if (reg_field == 0 || reg_field == 1) // TEST
						immSize = (opcode == 0xF6) ? 1 : 4;
				}
				break;

			// Most other opcodes have ModR/M (no immediate)
			default:
				hasModRM = true;
				break;
			}
		}

		// Process ModR/M byte
		if (hasModRM)
		{
			if (len >= 15)
			{
				ModLoaderLogger::LogMessage(L"[Hooks] GetInstructionLength: instruction too long");
				return 15;
			}

			if (layout)
			{
				layout->hasModRM = true;
				layout->modrmOffset = static_cast<size_t>(code - start);
			}

			uint8_t modrm = *code++;
			len++;

			uint8_t mod = (modrm >> 6) & 0x03;
			uint8_t rm = modrm & 0x07;

			// Check for SIB byte (when mod != 11 and rm == 100)
			if (mod != 0x03 && rm == 0x04)
			{
				if (len >= 15)
				{
					ModLoaderLogger::LogMessage(L"[Hooks] GetInstructionLength: instruction too long");
					return 15;
				}

				uint8_t sib = *code++;
				len++;

				// Special case: SIB with base = 101 and mod = 00 means disp32
				uint8_t base = sib & 0x07;
				if (mod == 0x00 && base == 0x05)
					dispSize = 4;
			}

			// Displacement size based on mod
			if (mod == 0x00 && rm == 0x05)
				dispSize = 4; // [rip+disp32]
			else if (mod == 0x01)
				dispSize = 1; // disp8
			else if (mod == 0x02)
				dispSize = 4; // disp32
		}

		// Add displacement
		len += dispSize;

		// Add immediate
		len += immSize;

		if (len > 15)
		{
			ModLoaderLogger::LogMessage(L"[Hooks] GetInstructionLength: instruction exceeds 15 bytes, capping at 15");
			return 15;
		}

		return len;
	}

	size_t CalculateStolenBytes(const uint8_t* code, size_t minBytes)
	{
		size_t totalLen = 0;
		size_t instrCount = 0;

		ModLoaderLogger::LogDebug(L"[Hooks] CalculateStolenBytes: calculating bytes needed (minimum: %zu)", minBytes);

		while (totalLen < minBytes && totalLen < 64)
		{
			size_t instrLen = GetInstructionLength(code + totalLen);

			if (instrLen == 0 || instrLen > 15)
			{
				ModLoaderLogger::LogDebug(
					L"[Hooks] CalculateStolenBytes: invalid instruction at offset %zu (length=%zu)",
					totalLen, instrLen);
				return 0;
			}

			ModLoaderLogger::LogDebug(L"[Hooks]   Instruction #%zu at offset %zu: %zu bytes",
			                          instrCount + 1, totalLen, instrLen);

			totalLen += instrLen;
			instrCount++;
		}

		ModLoaderLogger::LogDebug(
			L"[Hooks] CalculateStolenBytes: stealing %zu bytes (%zu instructions) to cover minimum %zu bytes",
			totalLen, instrCount, minBytes);

		return totalLen;
	}

	// ---------------------------------------------------------------------------
	// Memory patching helpers
	// ---------------------------------------------------------------------------

	bool Patch(uintptr_t address, const uint8_t* data, size_t size)
	{
		ModLoaderLogger::LogDebug(L"[Hooks] Patch: writing %zu bytes at 0x%llX", size,
		                          static_cast<unsigned long long>(address));

		// Read the current bytes first for the log
		uint8_t oldBytes[64]{};
		size_t readSize = (size <= sizeof(oldBytes)) ? size : sizeof(oldBytes);
		SIZE_T bytesRead = 0;
		if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
		                      oldBytes, readSize, &bytesRead))
		{
			ModLoaderLogger::LogDebug(L"[Hooks] Bytes before patch: [...]");
		}

		DWORD oldProtect = 0;
		ModLoaderLogger::LogDebug(L"[Hooks] Patch: calling VirtualProtect(0x%llX, %zu, PAGE_EXECUTE_READWRITE)",
		                          static_cast<unsigned long long>(address), size);

		if (!VirtualProtect(reinterpret_cast<void*>(address), size, PAGE_EXECUTE_READWRITE, &oldProtect))
		{
			ModLoaderLogger::LogMessage(L"[Hooks] ERROR: Patch: VirtualProtect failed at 0x%llX (error %lu)",
			                            static_cast<unsigned long long>(address), GetLastError());
			return false;
		}

		ModLoaderLogger::LogDebug(L"[Hooks] Patch: previous protection was 0x%lX", oldProtect);

		memcpy(reinterpret_cast<void*>(address), data, size);

		DWORD temp = 0;
		VirtualProtect(reinterpret_cast<void*>(address), size, oldProtect, &temp);
		ModLoaderLogger::LogDebug(L"[Hooks] Patch: protection restored to 0x%lX", oldProtect);

		FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), size);
		ModLoaderLogger::LogDebug(L"[Hooks] Patch: instruction cache flushed");

		// Verify the write
		uint8_t verifyBuf[64]{};
		if (readSize <= sizeof(verifyBuf) &&
			ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
			                  verifyBuf, readSize, &bytesRead))
		{
			bool verified = (memcmp(verifyBuf, data, readSize) == 0);
			if (verified)
				ModLoaderLogger::LogDebug(L"[Hooks] Patch: write verified OK at 0x%llX",
				                          static_cast<unsigned long long>(address));
			else
			{
				ModLoaderLogger::LogMessage(L"[Hooks] ERROR: Patch: VERIFICATION FAILED at 0x%llX – bytes don't match!",
				                            static_cast<unsigned long long>(address));
			}
		}

		return true;
	}

	bool Nop(uintptr_t address, size_t size)
	{
		ModLoaderLogger::LogDebug(L"[Hooks] NOP: filling %zu bytes with 0x90 at 0x%llX",
		                          size, static_cast<unsigned long long>(address));

		auto* nops = static_cast<uint8_t*>(_alloca(size));
		memset(nops, 0x90, size);
		bool result = Patch(address, nops, size);

		if (result)
			ModLoaderLogger::LogDebug(L"[Hooks] NOP: success at 0x%llX (%zu bytes)",
			                          static_cast<unsigned long long>(address), size);
		else
			ModLoaderLogger::LogMessage(L"[Hooks] ERROR: NOP: failed at 0x%llX",
			                            static_cast<unsigned long long>(address));

		return result;
	}

	bool ReadMemory(uintptr_t address, void* buffer, size_t size)
	{
		ModLoaderLogger::LogDebug(L"[Hooks] ReadMemory: reading %zu bytes from 0x%llX",
		                          size, static_cast<unsigned long long>(address));

		SIZE_T bytesRead = 0;
		bool success = ReadProcessMemory(
			GetCurrentProcess(),
			reinterpret_cast<const void*>(address),
			buffer,
			size,
			&bytesRead) && bytesRead == size;

		if (success)
			ModLoaderLogger::LogDebug(L"[Hooks] ReadMemory: read %llu bytes successfully",
			                          static_cast<unsigned long long>(bytesRead));
		else
		{
			ModLoaderLogger::LogMessage(
				L"[Hooks] ERROR: ReadMemory: failed at 0x%llX (requested %zu, got %llu, error %lu)",
				static_cast<unsigned long long>(address), size,
				static_cast<unsigned long long>(bytesRead), GetLastError());
		}

		return success;
	}

	// ---------------------------------------------------------------------------
	// Inline hook – 14 byte absolute JMP for x64
	// Uses dynamic instruction length detection to steal complete instructions
	// ---------------------------------------------------------------------------

	static constexpr size_t kJmpSize = 14; // 6 (jmp [rip+0]) + 8 (address)

	// Install one link on `target`, creating the chain if this is the first.
	// Everything about the prologue patch lives in InstallRaw below, which only
	// the broker calls.
	bool Hook::Install(uintptr_t targetAddr, void* detourFunc, void** originalFunc,
		   const char* owner, const char* name, HMODULE module)
	{
		if (installed)
		{
			ModLoaderLogger::LogWarn(L"[Hooks] Hook::Install: this Hook is already installed at 0x%llX -- aborting",
				static_cast<unsigned long long>(target));
			return false;
		}

		const Broker::LinkId id = Broker::Attach(targetAddr, detourFunc, originalFunc, owner, name, module);
		if (!id.Valid())
			return false;

		target    = targetAddr;
		detour    = reinterpret_cast<uintptr_t>(detourFunc);
		linkId    = id.value;
		installed = true;
		return true;
	}

	void Hook::Remove()
	{
		if (!installed)
			return;

		Broker::Detach(Broker::LinkId{ linkId });
		linkId    = 0;
		installed = false;
	}

	const char* RelocKindName(RelocKind kind)
	{
		switch (kind)
		{
		case RelocKind::ShortJmp:    return "short jump";
		case RelocKind::ShortJcc:    return "short conditional jump";
		case RelocKind::Rel32Branch: return "call or jump";
		case RelocKind::Rel32Jcc:    return "conditional jump";
		case RelocKind::RipRelative: return "[rip+disp32] operand";
		default:                     return "instruction";
		}
	}

	const char* RelocGapName(unsigned gap)
	{
		switch (gap)
		{
		case GapBadLength:      return "an instruction of unknown length";
		case GapVex:            return "a VEX/EVEX instruction";
		case GapLoop:           return "a loop/jrcxz instruction";
		case GapAccumulatorImm: return "an AL/eAX immediate instruction";
		case GapMoffs:          return "a moffs instruction";
		case GapThreeByteRip:   return "a 0F 38/3A instruction with a [rip+disp32] operand";
		case GapImmediateAsRip: return "an immediate that reads like a [rip+disp32] operand";
		default:                return "an instruction";
		}
	}

	RelocResult RelocateStolen(const uint8_t* src, size_t patchSize, uintptr_t srcAddr,
	                           uintptr_t trampolineAddr, uint8_t* out)
	{
		RelocResult r;
		size_t w = 0;      // write cursor in `out`; grows past the offset when a short branch is expanded
		size_t offset = 0; // offset into `src`

		// Past a form whose length the decoder gets wrong, the bytes that follow are cut at the
		// wrong places, so what looks like a branch or a [rip+disp32] operand may be neither.
		// From there the bytes are treated as before the reach check existed: rewritten when the
		// new displacement fits, copied as they are when it does not, and never a reason to refuse.
		bool unsynced = false;
		constexpr unsigned kLengthUnreliable = GapBadLength | GapVex | GapLoop | GapAccumulatorImm | GapMoffs;

		auto noteGap = [&](unsigned gap, size_t at, size_t len)
		{
			if (gap & kLengthUnreliable)
				unsynced = true;
			if (r.gaps == GapNone)
			{
				r.firstGap = gap;
				r.gapOffset = at;
				r.gapLength = len;
			}
			r.gaps |= gap;
		};

		// The 32-bit displacement that makes an instruction ending `newEnd` bytes
		// into the trampoline reach `absTarget`; false when it does not fit.
		auto displacement = [&](uintptr_t absTarget, size_t newEnd, int64_t& disp)
		{
			disp = static_cast<int64_t>(absTarget) - static_cast<int64_t>(trampolineAddr + newEnd);
			return FitsInt32(disp);
		};

		// Records the instruction that does not fit, and which way the trampoline would have to move.
		auto fail = [&](RelocKind kind, size_t len, uintptr_t absTarget, int64_t disp)
		{
			r.ok = false;
			r.kind = kind;
			r.offset = offset;
			r.length = len;
			r.absTarget = absTarget;
			r.tooLow = disp > INT32_MAX;
			r.shift = r.tooLow ? static_cast<uint64_t>(disp - INT32_MAX)
			                   : static_cast<uint64_t>(static_cast<int64_t>(INT32_MIN) - disp);
		};

		while (offset < patchSize)
		{
			const uint8_t* s = src + offset;
			InstrLayout layout;
			const size_t len = GetInstructionLength(s, &layout);

			if (len == 0 || len > 15 || offset + len > patchSize)
			{
				// No length to trust: copy what is left as it is.
				const size_t remaining = patchSize - offset;
				noteGap(GapBadLength, offset, remaining);
				memcpy(out + w, s, remaining);
				w += remaining;
				break;
			}

			const uint8_t* end = s + len;
			const uint8_t* p = s;
			auto copyAsIs = [&]()
			{
				memcpy(out + w, s, len);
				w += len;
				offset += len;
			};
			while (p < end && IsLegacyPrefix(*p))
				p++;
			if (p < end && IsRex(*p))
				p++;

			if (p >= end)
			{
				// Prefixes only
				memcpy(out + w, s, len);
				w += len;
				offset += len;
				continue;
			}

			const uintptr_t instrEnd = srcAddr + offset + len;
			const uint8_t opcode = *p++;
			int64_t disp64 = 0;

			if (opcode == 0xC4 || opcode == 0xC5 || opcode == 0x62)
				noteGap(GapVex, offset, len);
			else if (opcode >= 0xE0 && opcode <= 0xE3)
				noteGap(GapLoop, offset, len);
			else if (opcode >= 0xA0 && opcode <= 0xA3)
				noteGap(GapMoffs, offset, len);
			else if (opcode == 0xA8 || opcode == 0xA9 || (opcode < 0x40 && ((opcode & 7) == 4 || (opcode & 7) == 5)))
				noteGap(GapAccumulatorImm, offset, len);

			// EB rel8: short JMP, grown to E9 rel32 so it still reaches
			if (opcode == 0xEB)
			{
				const uintptr_t absTarget = instrEnd + static_cast<intptr_t>(static_cast<int8_t>(s[len - 1]));
				if (!displacement(absTarget, w + 5, disp64))
				{
					if (unsynced)
					{
						copyAsIs();
						continue;
					}
					fail(RelocKind::ShortJmp, len, absTarget, disp64);
					return r;
				}
				const int32_t disp = static_cast<int32_t>(disp64);
				out[w] = 0xE9;
				memcpy(out + w + 1, &disp, sizeof(disp));
				w += 5;
				r.rewritten++;
				offset += len;
				continue;
			}

			// 7x rel8: short Jcc, grown to 0F 8x rel32
			if (opcode >= 0x70 && opcode <= 0x7F)
			{
				const uintptr_t absTarget = instrEnd + static_cast<intptr_t>(static_cast<int8_t>(s[len - 1]));
				if (!displacement(absTarget, w + 6, disp64))
				{
					if (unsynced)
					{
						copyAsIs();
						continue;
					}
					fail(RelocKind::ShortJcc, len, absTarget, disp64);
					return r;
				}
				const int32_t disp = static_cast<int32_t>(disp64);
				out[w] = 0x0F;
				out[w + 1] = static_cast<uint8_t>(0x80 + (opcode - 0x70));
				memcpy(out + w + 2, &disp, sizeof(disp));
				w += 6;
				r.rewritten++;
				offset += len;
				continue;
			}

			// E8 CALL rel32, E9 JMP rel32, 0F 8x Jcc rel32: same length, new displacement
			const bool jcc32 = opcode == 0x0F && p < end && *p >= 0x80 && *p <= 0x8F;
			if (opcode == 0xE8 || opcode == 0xE9 || jcc32)
			{
				memcpy(out + w, s, len);
				const size_t dispOff = w + static_cast<size_t>((jcc32 ? p + 1 : p) - s);
				int32_t origDisp;
				memcpy(&origDisp, out + dispOff, sizeof(origDisp));
				const uintptr_t absTarget = instrEnd + static_cast<intptr_t>(origDisp);
				if (!displacement(absTarget, w + len, disp64))
				{
					if (unsynced)
					{
						w += len;
						offset += len;
						continue;
					}
					fail(jcc32 ? RelocKind::Rel32Jcc : RelocKind::Rel32Branch, len, absTarget, disp64);
					return r;
				}
				const int32_t disp = static_cast<int32_t>(disp64);
				memcpy(out + dispOff, &disp, sizeof(disp));
				r.rewritten++;
				w += len;
				offset += len;
				continue;
			}

			// Anything else with a ModRM [rip+disp32] operand
			memcpy(out + w, s, len);

			const uint8_t* q = s;
			while (q < end && IsLegacyPrefix(*q))
				q++;
			if (q < end && IsRex(*q))
				q++;
			bool seen = false;
			if (q < end)
			{
				const uint8_t op = *q++;
				if (op == 0x0F && q < end)
					q++; // second opcode byte
				if (q < end && (*q >> 6) == 0x00 && (*q & 0x07) == 0x05)
				{
					seen = true;
					const size_t modrmOff = static_cast<size_t>(q - s);
					const size_t dispOff = w + modrmOff + 1;
					int32_t origDisp;
					memcpy(&origDisp, out + dispOff, sizeof(origDisp));
					const uintptr_t absTarget = instrEnd + static_cast<intptr_t>(origDisp);

					// The decoder is the judge of what is a ModRM byte: the same bits in an
					// immediate are not an operand. Those are copied or rewritten as before.
					const bool operand = layout.hasModRM && layout.modrmOffset == modrmOff;
					if (!operand)
						noteGap(GapImmediateAsRip, offset, len);

					if (displacement(absTarget, w + len, disp64))
					{
						const int32_t disp = static_cast<int32_t>(disp64);
						memcpy(out + dispOff, &disp, sizeof(disp));
						r.rewritten++;
					}
					else if (operand && !unsynced)
					{
						fail(RelocKind::RipRelative, len, absTarget, disp64);
						return r;
					}
				}
			}
			if (!seen && layout.hasModRM && layout.modrmOffset < len
			    && (s[layout.modrmOffset] >> 6) == 0x00 && (s[layout.modrmOffset] & 0x07) == 0x05)
				noteGap(GapThreeByteRip, offset, len);

			w += len;
			offset += len;
		}

		r.written = w;
		return r;
	}

	// The bytes of one stolen instruction, for the log.
	static void HexBytes(const uint8_t* bytes, size_t count, char* buf, size_t bufSize)
	{
		size_t pos = 0;
		buf[0] = '\0';
		for (size_t i = 0; i < count && pos + 4 <= bufSize; i++)
			pos += snprintf(buf + pos, bufSize - pos, i ? " %02X" : "%02X", bytes[i]);
	}

	bool Hook::InstallRaw(uintptr_t targetAddr, void* jumpTo, void** outTrampoline,
	                      const char* owner, const char* name)
	{
		ModLoaderLogger::LogDebug(L"[Hooks] Hook::InstallRaw: target=0x%llX  jumpTo=0x%llX",
		                          static_cast<unsigned long long>(targetAddr),
		                          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(jumpTo)));

		if (installed)
		{
			ModLoaderLogger::LogWarn(L"[Hooks] Hook::InstallRaw: hook already installed at 0x%llX – aborting",
			                         static_cast<unsigned long long>(target));
			return false;
		}

		target = targetAddr;
		detour = reinterpret_cast<uintptr_t>(jumpTo);

		const char* hookOwner = owner ? owner : "modloader";
		const char* hookName = name ? name : "(unnamed)";

		// Read enough bytes to analyze instructions
		uint8_t codeBuffer[64]{};
		if (!ReadMemory(target, codeBuffer, sizeof(codeBuffer)))
		{
			ModLoaderLogger::LogError(L"[Hooks] Hook::InstallRaw: failed to read code at 0x%llX for analysis",
			                          static_cast<unsigned long long>(target));
			return false;
		}

		// Calculate how many bytes we need to steal to cover the 14-byte jump
		patchSize = CalculateStolenBytes(codeBuffer, kJmpSize);

		if (patchSize == 0 || patchSize > sizeof(originalBytes))
		{
			ModLoaderLogger::LogError(
				L"[Hooks] ERROR: Hook::InstallRaw: failed to calculate stolen bytes (got %zu, max %zu)",
				patchSize, sizeof(originalBytes));
			return false;
		}

		ModLoaderLogger::LogDebug(L"[Hooks] Hook::InstallRaw: JMP size=%zu bytes, dynamically calculated stolen bytes=%zu",
		                          kJmpSize, patchSize);

		// Save original bytes
		memcpy(originalBytes, codeBuffer, patchSize);
		{
			char hexBuf[64 * 3 + 1]{};
			HexBytes(originalBytes, patchSize, hexBuf, sizeof(hexBuf));
			ModLoaderLogger::LogDebug(L"[Hooks] Stolen bytes (hex): %S", hexBuf);
		}

		// The trampoline holds the stolen instructions and a JMP back. A short
		// branch grows at most threefold (2 bytes to 6).
		constexpr size_t kScratchSize = sizeof(originalBytes) * 3 + 16 + kJmpSize;
		const size_t trampolineSize = patchSize * 3 + 16 + kJmpSize;

		// A block near the function that every [rip+disp32] operand and branch in the
		// stolen bytes still reaches from. RelocateStolen is the judge: it says no, and
		// which way to move, for a block it cannot make the bytes work from.
		auto check = [&](uintptr_t candidate) -> ReachResult
		{
			uint8_t scratch[kScratchSize]{};
			const RelocResult attempt = RelocateStolen(originalBytes, patchSize, target, candidate, scratch);
			if (attempt.ok)
				return ReachResult{};
			return ReachResult{ attempt.tooLow ? Reach::TooLow : Reach::TooHigh, attempt.shift };
		};
		auto query = [](uintptr_t addr, MemRegion& region)
		{
			MEMORY_BASIC_INFORMATION mbi{};
			if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi)))
				return false;
			region.base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
			region.size = mbi.RegionSize;
			region.free = mbi.State == MEM_FREE;
			return true;
		};

		trampoline = nullptr;
		uintptr_t candidates[2]{};
		const int found = FindNearestBlocks(target, trampolineSize, query, check, candidates);
		for (int i = 0; i < found && !trampoline; i++)
		{
			trampoline = static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(candidates[i]), trampolineSize,
			                                                MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		}

		if (!trampoline)
		{
			// No block near the function. Fine when nothing in the stolen bytes depends on where
			// it sits; RelocateStolen below says whether that is so.
			ModLoaderLogger::LogWarn(L"[Hooks] WARN: Hook::InstallRaw: no free block within 2 GB of 0x%llX for '%S' (%S)",
			                         static_cast<unsigned long long>(target), hookName, hookOwner);
			trampoline = static_cast<uint8_t*>(
				VirtualAlloc(nullptr, trampolineSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		}

		if (!trampoline)
		{
			ModLoaderLogger::LogError(L"[Hooks] ERROR: Hook::InstallRaw: VirtualAlloc for trampoline failed (error %lu)",
			                          GetLastError());
			return false;
		}

		const uintptr_t trampolineAddr = reinterpret_cast<uintptr_t>(trampoline);
		ModLoaderLogger::LogDebug(L"[Hooks] Hook::InstallRaw: trampoline at 0x%016llX (%+lld bytes from the target)",
		                          static_cast<unsigned long long>(trampolineAddr),
		                          static_cast<long long>(static_cast<int64_t>(trampolineAddr) - static_cast<int64_t>(target)));

		// Write the stolen instructions, rewritten for their new address
		const RelocResult reloc = RelocateStolen(originalBytes, patchSize, target, trampolineAddr, trampoline);
		if (!reloc.ok)
		{
			char hexBuf[16 * 3 + 1]{};
			HexBytes(originalBytes + reloc.offset, reloc.length, hexBuf, sizeof(hexBuf));
			ModLoaderLogger::LogWarn(
				L"[Hooks] WARN: not hooking '%S' (%S) at 0x%llX: its %S at +%zu (%S) points to 0x%llX, "
				L"too far for a 32-bit displacement from the trampoline at 0x%llX",
				hookName, hookOwner, static_cast<unsigned long long>(target), RelocKindName(reloc.kind),
				reloc.offset, hexBuf, static_cast<unsigned long long>(reloc.absTarget),
				static_cast<unsigned long long>(trampolineAddr));
			VirtualFree(trampoline, 0, MEM_RELEASE);
			trampoline = nullptr;
			return false;
		}

		if (reloc.gaps != GapNone)
		{
			char hexBuf[16 * 3 + 1]{};
			HexBytes(originalBytes + reloc.gapOffset, reloc.gapLength < 16 ? reloc.gapLength : 16, hexBuf, sizeof(hexBuf));
			ModLoaderLogger::LogWarn(
				L"[Hooks] WARN: '%S' (%S) at 0x%llX: the stolen bytes hold %S at +%zu (%S) that the relocator does not "
				L"rewrite; it is copied as it is",
				hookName, hookOwner, static_cast<unsigned long long>(target), RelocGapName(reloc.firstGap),
				reloc.gapOffset, hexBuf);
		}

		ModLoaderLogger::LogDebug(L"[Hooks] Hook::InstallRaw: %d instruction(s) given a new displacement (%zu bytes written to trampoline)",
		                          reloc.rewritten, reloc.written);

		// Write JMP back to (target + patchSize) after the relocated instructions
		const size_t writeCursor = reloc.written;
		uintptr_t returnAddr = target + patchSize;
		trampoline[writeCursor + 0] = 0xFF;
		trampoline[writeCursor + 1] = 0x25;
		trampoline[writeCursor + 2] = 0x00;
		trampoline[writeCursor + 3] = 0x00;
		trampoline[writeCursor + 4] = 0x00;
		trampoline[writeCursor + 5] = 0x00;
		memcpy(&trampoline[writeCursor + 6], &returnAddr, sizeof(returnAddr));

		ModLoaderLogger::LogDebug(L"[Hooks] Hook::InstallRaw: trampoline JMP back at offset +0x%zX to 0x%016llX",
		                          writeCursor, static_cast<unsigned long long>(returnAddr));

		// Log final trampoline bytes
		{
			char hexBuf[256]{};
			HexBytes(trampoline, writeCursor + kJmpSize, hexBuf, sizeof(hexBuf));
			ModLoaderLogger::LogDebug(L"[Hooks] Trampoline bytes (hex): %S", hexBuf);
		}

		// Flush instruction cache for trampoline
		FlushInstructionCache(GetCurrentProcess(), trampoline, trampolineSize);

		// Harden trampoline to RX — allocating RWX in one call is a loud heuristic
		// trigger; writing RW then protecting to RX is equivalent and much quieter.
		DWORD oldProtect = 0;
		VirtualProtect(trampoline, trampolineSize, PAGE_EXECUTE_READ, &oldProtect);

		// Give the caller a pointer to the trampoline so they can call the
		// original. This stays ahead of the patch: the broker passes the slot the
		// patch jumps through.
		*outTrampoline = trampoline;
		ModLoaderLogger::LogDebug(L"[Hooks] Hook::InstallRaw: original function pointer set to trampoline at 0x%p",
		                          static_cast<void*>(trampoline));

		// Build the JMP patch for the target
		uint8_t jmpPatch[kJmpSize];
		jmpPatch[0] = 0xFF;
		jmpPatch[1] = 0x25;
		jmpPatch[2] = 0x00;
		jmpPatch[3] = 0x00;
		jmpPatch[4] = 0x00;
		jmpPatch[5] = 0x00;
		memcpy(&jmpPatch[6], &detour, sizeof(detour));

		// Write the patch
		ModLoaderLogger::LogDebug(L"[Hooks] Hook::InstallRaw: writing JMP patch at 0x%llX...",
		                          static_cast<unsigned long long>(target));
		if (!Patch(target, jmpPatch, kJmpSize))
		{
			ModLoaderLogger::LogMessage(L"[Hooks] ERROR: Hook::InstallRaw: failed to write JMP patch at 0x%llX",
			                            static_cast<unsigned long long>(target));
			VirtualFree(trampoline, 0, MEM_RELEASE);
			trampoline = nullptr;
			return false;
		}

		installed = true;

		ModLoaderLogger::LogDebug(L"[Hooks] Hook::InstallRaw: SUCCESS");
		ModLoaderLogger::LogDebug(L"[Hooks]   Target:       0x%llX", static_cast<unsigned long long>(target));
		ModLoaderLogger::LogDebug(L"[Hooks]   Detour:       0x%llX", static_cast<unsigned long long>(detour));
		ModLoaderLogger::LogDebug(L"[Hooks]   Trampoline:   0x%p", static_cast<void*>(trampoline));
		ModLoaderLogger::LogDebug(L"[Hooks] Stolen bytes: %zu", patchSize);

		return true;
	}

	void Hook::RemoveRaw()
	{
		if (!installed)
		{
			ModLoaderLogger::LogDebug(L"[Hooks] Hook::RemoveRaw: nothing to remove (not installed)");
			return;
		}

		ModLoaderLogger::LogInfo(L"[Hooks] Hook::RemoveRaw: restoring 0x%llX (%zu bytes)",
		                         static_cast<unsigned long long>(target), patchSize);

		Patch(target, originalBytes, patchSize);

		// The trampoline is deliberately NOT freed. A thread can be executing
		// inside it at this exact moment -- every logging thread in the process is
		// a candidate when the target is something hot -- and there is no way to
		// know when the last one has left. Freeing it narrowed that window;
		// leaking a few hundred bytes closes it. See the note in
		// console/engine_output_hook.cpp about how sharp that edge was.
		trampoline = nullptr;

		installed = false;
		ModLoaderLogger::LogInfo(L"[Hooks] Hook::RemoveRaw: prologue at 0x%llX restored",
		                         static_cast<unsigned long long>(target));
	}

	// ---------------------------------------------------------------------------
	// VTable Hook — patches a vtable entry to redirect virtual calls
	// ---------------------------------------------------------------------------

	bool VTableHook::Install(void* objectInstance, size_t vtableSlotIdx, void* detour, void** outOriginal)
	{
		if (!objectInstance)
		{
			ModLoaderLogger::LogError(L"[Hooks] ERROR: VTableHook::Install: objectInstance is null");
			return false;
		}

		if (installed)
		{
			ModLoaderLogger::LogWarn(L"[Hooks] WARN: VTableHook::Install: already installed at vtable 0x%llX slot %zu",
			                         static_cast<unsigned long long>(vtableAddr), slotIndex);
			return false;
		}

		// Read the vtable pointer from the object (first 8 bytes)
		uintptr_t vtable = *reinterpret_cast<uintptr_t*>(objectInstance);

		if (!vtable)
		{
			ModLoaderLogger::LogError(L"[Hooks] ERROR: VTableHook::Install: object has null vtable pointer");
			return false;
		}

		ModLoaderLogger::LogDebug(L"[Hooks] VTableHook::Install: object=0x%llX vtable=0x%llX slot=%zu",
		                          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(objectInstance)),
		                          static_cast<unsigned long long>(vtable),
		                          vtableSlotIdx);

		return InstallByVTableAddr(vtable, vtableSlotIdx, detour, outOriginal);
	}

	bool VTableHook::InstallByVTableAddr(uintptr_t vtableAddress, size_t vtableSlotIdx, void* detour,
	                                     void** outOriginal)
	{
		if (installed)
		{
			ModLoaderLogger::LogWarn(L"[Hooks] WARN: VTableHook::InstallByVTableAddr: already installed");
			return false;
		}

		vtableAddr = vtableAddress;
		slotIndex = vtableSlotIdx;

		// Calculate the address of the vtable entry
		uintptr_t slotAddr = vtableAddr + (slotIndex * sizeof(uintptr_t));

		ModLoaderLogger::LogDebug(L"[Hooks] VTableHook: vtable=0x%llX slot[%zu]=0x%llX",
		                          static_cast<unsigned long long>(vtableAddr),
		                          slotIndex,
		                          static_cast<unsigned long long>(slotAddr));

		// Read the original function pointer from the vtable slot
		if (!ReadMemory(slotAddr, &originalFunc, sizeof(originalFunc)))
		{
			ModLoaderLogger::LogError(L"[Hooks] ERROR: VTableHook: failed to read vtable slot at 0x%llX",
			                          static_cast<unsigned long long>(slotAddr));
			return false;
		}

		ModLoaderLogger::LogDebug(L"[Hooks] VTableHook: original function at slot[%zu] = 0x%llX",
		                          slotIndex, static_cast<unsigned long long>(originalFunc));

		// Give the caller the original function pointer so they can call through
		*outOriginal = reinterpret_cast<void*>(originalFunc);

		// Write our detour function pointer into the vtable slot
		uintptr_t detourAddr = reinterpret_cast<uintptr_t>(detour);
		if (!Patch(slotAddr, reinterpret_cast<const uint8_t*>(&detourAddr), sizeof(detourAddr)))
		{
			ModLoaderLogger::LogError(L"[Hooks] ERROR: VTableHook: failed to patch vtable slot at 0x%llX",
			                          static_cast<unsigned long long>(slotAddr));
			return false;
		}

		installed = true;

		ModLoaderLogger::LogDebug(L"[Hooks] VTableHook::Install: SUCCESS");
		ModLoaderLogger::LogDebug(L"[Hooks]   VTable:    0x%llX", static_cast<unsigned long long>(vtableAddr));
		ModLoaderLogger::LogDebug(L"[Hooks]   Slot:    %zu", slotIndex);
		ModLoaderLogger::LogDebug(L"[Hooks]   Original:  0x%llX", static_cast<unsigned long long>(originalFunc));
		ModLoaderLogger::LogDebug(L"[Hooks]   Detour:    0x%llX", static_cast<unsigned long long>(detourAddr));

		return true;
	}

	void VTableHook::Remove()
	{
		if (!installed)
		{
			ModLoaderLogger::LogWarn(L"[Hooks] VTableHook::Remove: nothing to remove (not installed)");
			return;
		}

		// Restore the original function pointer in the vtable slot
		uintptr_t slotAddr = vtableAddr + (slotIndex * sizeof(uintptr_t));

		ModLoaderLogger::LogInfo(L"[Hooks] VTableHook::Remove: restoring slot[%zu] at 0x%llX to original 0x%llX",
		                         slotIndex,
		                         static_cast<unsigned long long>(slotAddr),
		                         static_cast<unsigned long long>(originalFunc));

		Patch(slotAddr, reinterpret_cast<const uint8_t*>(&originalFunc), sizeof(originalFunc));

		installed = false;
		ModLoaderLogger::LogMessage(L"[Hooks] VTableHook::Remove: vtable hook removed successfully");
	}
}
