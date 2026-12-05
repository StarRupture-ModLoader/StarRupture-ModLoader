#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>

// ---------------------------------------------------------------------------
// PluginTiming
//
// How much frame time each plugin's tick and draw callbacks take. The loader
// puts a Scope around each of those calls; once a second Frame() turns the
// totals into the figures the Plugins tab shows.
//
// Slots are the crash guard's (PluginGuard::SlotIndex), which clears one when
// its plugin loads or unloads. A plugin's own engine hooks and threads are not
// loader calls, so they are not counted.
//
// Cost per call: two QueryPerformanceCounter reads and two relaxed atomics. No
// allocation, lock or logging.
// ---------------------------------------------------------------------------

namespace PluginTiming
{
	enum Thread { kGame = 0, kRender = 1, kThreads = 2 };

	inline constexpr int kSlots = 128;

	// One second of one plugin on one thread.
	struct Reading
	{
		float msPerFrame = 0.0f;
		float maxMs      = 0.0f;   // the longest single call
	};

	struct PluginReading
	{
		Reading thread[kThreads];
	};

	namespace Detail
	{
		struct Counter
		{
			std::atomic<uint64_t> sum{ 0 };
			std::atomic<uint64_t> max{ 0 };
			std::atomic<float>    shownPerFrame{ 0.0f };
			std::atomic<float>    shownMax{ 0.0f };
		};

		inline Counter  g_counters[kSlots][kThreads];
		inline uint32_t g_frames      = 0;   // game thread only
		inline uint64_t g_windowStart = 0;   // game thread only

		inline uint64_t Now()
		{
			LARGE_INTEGER now;
			QueryPerformanceCounter(&now);
			return static_cast<uint64_t>(now.QuadPart);
		}

		inline uint64_t Frequency()
		{
			static const uint64_t frequency = []
			{
				LARGE_INTEGER f;
				QueryPerformanceFrequency(&f);
				return static_cast<uint64_t>(f.QuadPart);
			}();
			return frequency;
		}
	}

	inline double TicksToMs(uint64_t ticks)
	{
		return static_cast<double>(ticks) * 1000.0 / static_cast<double>(Detail::Frequency());
	}

	// Adds one call of `ticks` QPC ticks. A slot outside the table is ignored.
	inline void Add(int slot, Thread thread, uint64_t ticks)
	{
		if (slot < 0 || slot >= kSlots) return;
		Detail::Counter& c = Detail::g_counters[slot][thread];
		c.sum.fetch_add(ticks, std::memory_order_relaxed);
		uint64_t seen = c.max.load(std::memory_order_relaxed);
		while (ticks > seen && !c.max.compare_exchange_weak(seen, ticks, std::memory_order_relaxed))
		{
		}
	}

	// Times its own lifetime. `elapsed`, when given, receives the ticks too.
	class Scope
	{
	public:
		Scope(int slot, Thread thread, uint64_t* elapsed = nullptr)
			: m_slot(slot), m_thread(thread), m_elapsed(elapsed), m_start(Detail::Now())
		{
		}

		~Scope()
		{
			const uint64_t ticks = Detail::Now() - m_start;
			Add(m_slot, m_thread, ticks);
			if (m_elapsed) *m_elapsed = ticks;
		}

		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;

	private:
		const int      m_slot;
		const Thread   m_thread;
		uint64_t*      m_elapsed;
		const uint64_t m_start;
	};

	// Forgets a slot's totals and figures.
	inline void Reset(int slot)
	{
		if (slot < 0 || slot >= kSlots) return;
		for (Detail::Counter& c : Detail::g_counters[slot])
		{
			c.sum.store(0, std::memory_order_relaxed);
			c.max.store(0, std::memory_order_relaxed);
			c.shownPerFrame.store(0.0f, std::memory_order_relaxed);
			c.shownMax.store(0.0f, std::memory_order_relaxed);
		}
	}

	// Turns the totals gathered over `frames` game frames into the figures
	// Published returns, and starts the totals again.
	inline void Publish(uint32_t frames)
	{
		if (!frames) return;
		for (auto& slot : Detail::g_counters)
		{
			for (Detail::Counter& c : slot)
			{
				const uint64_t sum = c.sum.exchange(0, std::memory_order_relaxed);
				const uint64_t max = c.max.exchange(0, std::memory_order_relaxed);
				c.shownPerFrame.store(static_cast<float>(TicksToMs(sum) / frames), std::memory_order_relaxed);
				c.shownMax.store(static_cast<float>(TicksToMs(max)), std::memory_order_relaxed);
			}
		}
	}

	// Counts one game frame and publishes once a second. Game thread only.
	inline void Frame()
	{
		const uint64_t now = Detail::Now();
		if (!Detail::g_windowStart)
			Detail::g_windowStart = now;
		++Detail::g_frames;
		if (now - Detail::g_windowStart < Detail::Frequency())
			return;
		Publish(Detail::g_frames);
		Detail::g_frames      = 0;
		Detail::g_windowStart = now;
	}

	// The last published figures of a slot; zeros for a slot outside the table.
	// Any thread.
	inline PluginReading Published(int slot)
	{
		PluginReading out;
		if (slot < 0 || slot >= kSlots) return out;
		for (int t = 0; t < kThreads; ++t)
		{
			const Detail::Counter& c = Detail::g_counters[slot][t];
			out.thread[t].msPerFrame = c.shownPerFrame.load(std::memory_order_relaxed);
			out.thread[t].maxMs      = c.shownMax.load(std::memory_order_relaxed);
		}
		return out;
	}
}
