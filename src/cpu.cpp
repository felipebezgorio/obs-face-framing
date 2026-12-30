// Built without /arch:AVX2: runs before we know whether AVX2 exists.
#include <intrin.h>
#include <immintrin.h>

namespace ft {

bool cpu_supported()
{
	int r[4];
	__cpuid(r, 0);
	if (r[0] < 7)
		return false;
	__cpuid(r, 1);
	const bool fma = r[2] & (1 << 12), osxsave = r[2] & (1 << 27), avx = r[2] & (1 << 28);
	if (!fma || !osxsave || !avx || (_xgetbv(0) & 6) != 6)
		return false;
	__cpuidex(r, 7, 0);
	return r[1] & (1 << 5);
}

} // namespace ft
