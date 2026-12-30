#pragma once

#include "framing.hpp"

#include <cstdint>
#include <memory>

namespace ft {

// YuNet face detector on one CPU thread. Requires AVX2 and FMA.
class Detector {
public:
	Detector();
	~Detector();
	// Packed 24-bit BGR. Returns the number of faces, best score first.
	int detect(const uint8_t *bgr, int width, int height, Face *out, int max_faces);

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

bool cpu_supported();

} // namespace ft
