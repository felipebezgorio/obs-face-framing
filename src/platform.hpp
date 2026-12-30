// The few things that differ between Windows, Linux and macOS.
#pragma once

#include <cstdint>

namespace ft {

// Can this processor run the detector? AVX2 and FMA on x86; always true on ARM.
bool cpu_supported();

// Called by the detector thread on itself: name, low priority, fast tiny floats.
void setup_detector_thread();

// CPU time used by the calling thread since this object was made in it.
class ThreadCpu {
public:
	ThreadCpu();
	double ms() const;

private:
	uint64_t cpu0_, tsc0_ = 0, ns0_ = 0;
};

} // namespace ft
