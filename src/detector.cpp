#include "detector.hpp"

#include "hw_image.h"
#include "hw_model.h"
#include "hw_network.h"
#include "hw_postprocess.h"

#include <vector>

namespace ft {

using namespace fdt::hw;

struct Detector::Impl {
	HwModel model = LoadStaticModel();
	HwBlob input;
	HwNetworkWorkspace workspace;
	HwHeadOutputs heads;
	std::vector<Face> found;

	// The library's own decoder truncates boxes to whole pixels, which would
	// be several pixels of jitter at camera resolution. This one keeps floats.
	void decode(int level, int stride, float min_score)
	{
		const HwBlob &cls = heads.cls[level], &obj = heads.obj[level], &reg = heads.reg[level];
		const float s = (float)stride;
		// sigmoid(a)*sigmoid(b) >= t*t needs both above t*t: skips exp() for most cells.
		const float t = min_score * min_score, gate = std::log(t / (1 - t));
		for (int r = 0; r < cls.rows(); r++) {
			for (int c = 0; c < cls.cols(); c++) {
				const float a = cls.Ptr(r, c)[0], b = obj.Ptr(r, c)[0];
				if (!(a > gate && b > gate))
					continue;
				const float score = std::sqrt(1 / ((1 + std::exp(-a)) * (1 + std::exp(-b))));
				if (score < min_score)
					continue;
				const float *p = reg.Ptr(r, c);
				Face f;
				f.w = std::exp(std::min(p[2], 8.0f)) * s;
				f.h = std::exp(std::min(p[3], 8.0f)) * s;
				f.x = (p[0] + (float)c) * s - f.w * 0.5f;
				f.y = (p[1] + (float)r) * s - f.h * 0.5f;
				f.score = score;
				found.push_back(f);
			}
		}
	}
};

static float overlap(const Face &a, const Face &b)
{
	const float w = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
	const float h = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
	if (w <= 0 || h <= 0)
		return 0;
	return w * h / (a.w * a.h + b.w * b.h - w * h);
}

Detector::Detector() : impl_(new Impl) {}
Detector::~Detector() = default;

int Detector::detect(const uint8_t *bgr, int width, int height, Face *out, int max_faces)
{
	Impl &m = *impl_;
	ImageToInitialBlobHwTo(bgr, width, height, 3, width * 3, &m.input);
	ForwardNetworkHwTo(m.input, m.model, &m.workspace, &m.heads);

	m.found.clear();
	for (int i = 0; i < 3; i++)
		m.decode(i, 8 << i, 0.4f);
	std::sort(m.found.begin(), m.found.end(), [](const Face &a, const Face &b) { return a.score > b.score; });

	int n = 0;
	for (const Face &f : m.found) {
		if (n == max_faces)
			break;
		bool keep = true;
		for (int i = 0; i < n && keep; i++)
			keep = overlap(f, out[i]) <= 0.45f;
		if (keep)
			out[n++] = f;
	}
	return n;
}

} // namespace ft
