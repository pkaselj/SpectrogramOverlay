#pragma once

#include <memory>

// Must have capacity a power of 2
template <typename T, size_t CAPACITY>
class SPSCQueue
{
public:
	// Not thread-safe
	SPSCQueue()
		: write_idx(0)
		, read_idx(0)
	{
		static_assert((CAPACITY & MASK) == 0, "CAPACITY must be power of 2");
	}

	~SPSCQueue() {}

	SPSCQueue(const SPSCQueue&) = delete;
	SPSCQueue& operator=(const SPSCQueue&) = delete;
	SPSCQueue(SPSCQueue&&) = delete;
	SPSCQueue& operator=(SPSCQueue&&) = delete;

	bool push(T&& item)
	{
		size_t w = write_idx.load(std::memory_order_relaxed);
		size_t r = read_idx.load(std::memory_order_acquire);

		size_t w_next = ((w + 1) & MASK);
		if (w_next == r)
		{
			return false; // FULL
		}

		data[w] = std::move(item);

		write_idx.store(w_next, std::memory_order_release);
		return true;
	}

	bool pop(T* pOut)
	{
		assert(pOut);

		size_t r = read_idx.load(std::memory_order_relaxed);
		size_t w = write_idx.load(std::memory_order_acquire);

		if (r == w)
		{
			return false;
		}

		*pOut = std::move(data[r]);

		size_t r_next = ((r + 1) & MASK);
		read_idx.store(r_next, std::memory_order_release);
		return true;
	}

private:
	alignas(std::hardware_destructive_interference_size) std::atomic<size_t> write_idx;
	alignas(std::hardware_destructive_interference_size) std::atomic<size_t> read_idx;

	T data[CAPACITY] = {0};

	static constexpr size_t MASK = CAPACITY - 1;
};