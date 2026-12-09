#pragma once

#include <cstdlib>

inline void* AlignedAlloc(std::size_t alignment, std::size_t size)
{
#ifdef _MSC_VER
	return _aligned_malloc(size, alignment);
#elif defined(__NetBSD__) || defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__APPLE__)
	alignment = alignment < sizeof(void*) ? sizeof(void*) : alignment;
	void* ptr = nullptr;
	if (posix_memalign(&ptr, alignment, size > 0 ? size : 1) != 0)
		return nullptr;
	return ptr;
#else
	// std::aligned_alloc requires an alignment accepted by the platform and a
	// size that is an exact multiple of that alignment. Also, macOS refuse
	// alignments smaller than sizeof(void*)
	alignment = alignment < alignof(void*) ? alignof(void*) : alignment;
	const std::size_t remainder = size % alignment;
	if (remainder != 0)
		size += alignment - remainder;
	return std::aligned_alloc(alignment, size);
#endif
}

inline void AlignedFree(void* data)
{
#ifdef _MSC_VER
	_aligned_free(data);
#else
	std::free(data);
#endif
}
