// Accuracy on a pasted face, and single-thread speed.
#include "../src/detector.hpp"
#include "../src/platform.hpp"
#include "image.hpp"

#include <chrono>
#include <cstdio>

int main(int argc, char **argv)
{
	Image img;
	if (argc < 2 || !img.load(argv[1]))
		return printf("usage: test_detector <face.jpg; .bmp outside Windows>\n"), 2;
	if (!ft::cpu_supported())
		return printf("no AVX2\n"), 2;

	ft::Detector det;
	int failures = 0;
	const int W = 320, H = 180;
	// The face in test.jpg is centred near (125,130) and about 150 px tall.
	for (double face_h : {110.0, 70.0, 45.0, 30.0, 20.0, 14.0}) {
		const double s = face_h / 150;
		int hits = 0, total = 0;
		double worst = 0, low = 1;
		for (int step = 0; step < 12; step++) {
			std::vector<uint8_t> c((size_t)W * H * 4, 90);
			const double cx = 70 + step * 15.3, cy = 90 + (step % 3 - 1) * 8;
			img.paste(c.data(), W, H, cx - 125 * s, cy - 130 * s, s);
			std::vector<uint8_t> bgr((size_t)W * H * 3);
			for (size_t i = 0; i < (size_t)W * H; i++)
				for (int k = 0; k < 3; k++)
					bgr[i * 3 + k] = c[i * 4 + k];
			ft::Face f[8];
			const int n = det.detect(bgr.data(), W, H, f, 8);
			total++;
			if (n && std::hypot(f[0].cx() - cx, f[0].cy() - cy) < 0.25 * face_h) {
				hits++;
				worst = std::max(worst, std::hypot(f[0].cx() - cx, f[0].cy() - cy));
				low = std::min(low, (double)f[0].score);
			}
		}
		const bool ok = hits == total;
		if (face_h >= 30) // smaller ones make the filter switch to a 512 px image
			failures += !ok;
		printf("%s face %3.0f px: %d/%d found, lowest score %.2f, worst offset %.1f px\n",
		       ok ? "ok  " : (face_h >= 30 ? "FAIL" : "info"), face_h, hits, total, low, worst);
	}
	{
		std::vector<uint8_t> flat((size_t)W * H * 3, 90);
		ft::Face f[8];
		const int n = det.detect(flat.data(), W, H, f, 8);
		printf("%s empty image: %d faces\n", n ? "FAIL" : "ok  ", n);
		failures += n != 0;
	}

	std::vector<uint8_t> bgr((size_t)W * H * 3, 90);
	ft::Face f[8];
	std::vector<double> ms;
	for (int i = 0; i < 600; i++) {
		const auto t = std::chrono::steady_clock::now();
		det.detect(bgr.data(), W, H, f, 8);
		ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
	}
	std::sort(ms.begin(), ms.end());
	printf("speed 320x180: median %.2f ms, p95 %.2f ms\n", ms[300], ms[570]);
	return failures != 0;
}
