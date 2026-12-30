// Built without AVX2: runs before we know whether AVX2 exists.
#include "platform.hpp"

#if defined(__x86_64__) || defined(_M_X64)
#define FT_X86 1
#include <immintrin.h>
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <chrono>
#else
#include <pthread.h>
#include <time.h>
#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#endif

namespace ft {

bool cpu_supported()
{
#if defined(_WIN32)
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
#elif defined(FT_X86)
	__builtin_cpu_init();
	return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
	return true;
#endif
}

void setup_detector_thread()
{
#if defined(_WIN32)
	SetThreadDescription(GetCurrentThread(), L"face-framing detector");
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#elif defined(__APPLE__)
	pthread_setname_np("face-framing detector");
	pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#else
	pthread_setname_np(pthread_self(), "face-framing"); // 15 characters at most
	setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 5); // this thread only, on Linux
#endif

	// Flush denormals to zero.
#if defined(FT_X86)
	_mm_setcsr(_mm_getcsr() | 0x8040);
#elif defined(__aarch64__)
	uint64_t fpcr;
	__asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
	__asm__ volatile("msr fpcr, %0" : : "r"(fpcr | (1ull << 24)));
#endif
}

#ifdef _WIN32
// GetThreadTimes() counts whole scheduler ticks, too coarse for short bursts.
static uint64_t thread_cycles()
{
	ULONG64 c = 0;
	QueryThreadCycleTime(GetCurrentThread(), &c);
	return c;
}

static uint64_t now_ns()
{
	return (uint64_t)std::chrono::steady_clock::now().time_since_epoch().count();
}

ThreadCpu::ThreadCpu() : cpu0_(thread_cycles()), tsc0_(__rdtsc()), ns0_(now_ns()) {}

double ThreadCpu::ms() const
{
	const double tsc = (double)std::max<uint64_t>(1, __rdtsc() - tsc0_);
	return (thread_cycles() - cpu0_) * ((now_ns() - ns0_) / 1e6) / tsc;
}
#else
static uint64_t thread_ns()
{
	timespec t = {};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

ThreadCpu::ThreadCpu() : cpu0_(thread_ns()) {}

double ThreadCpu::ms() const
{
	return (thread_ns() - cpu0_) / 1e6;
}
#endif

} // namespace ft
