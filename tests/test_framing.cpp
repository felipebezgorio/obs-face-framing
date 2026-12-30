// Simulated webcam sessions for the framing controller.
#include "../src/framing.hpp"

#include <cstdio>
#include <functional>
#include <random>

using namespace ft;

static int failures = 0;
#define CHECK(cond, ...)                          \
	do {                                      \
		const bool ok_ = (cond);          \
		printf(ok_ ? "ok   " : "FAIL ");  \
		printf(__VA_ARGS__);              \
		printf("\n");                     \
		failures += !ok_;                 \
	} while (0)

struct Sim {
	FramingController c;
	FramingConfig cfg;
	double t = 0, next = 0, fps = 60, noise = 0, w = 1920, h = 1080;
	std::mt19937 rng{7};
	std::function<bool(double, Face &)> face; // false = no face visible
	std::function<bool(double, Face &)> second; // another person
	Crop crop;
	bool inside = true, first_last = false;

	void begin()
	{
		c.configure(cfg);
		c.set_source(w, h);
	}
	void run(double seconds, const std::function<void()> &each = {})
	{
		std::normal_distribution<double> g(0, 1);
		for (const double end = t + seconds; t < end;) {
			const double dt = 1 / fps;
			t += dt;
			if (t >= next) {
				next = t + 0.1;
				Face f, all[2];
				int n = 0;
				const double shot = t - 0.08; // detector latency
				const bool seen = face(shot, f);
				f.x += (float)(g(rng) * noise * f.h);
				f.y += (float)(g(rng) * noise * f.h);
				f.h *= (float)(1 + g(rng) * noise);
				if (seen)
					all[n++] = f;
				if (second && second(shot, f))
					all[n++] = f;
				if (first_last && n == 2)
					std::swap(all[0], all[1]);
				c.on_faces(all, n, shot);
			}
			crop = c.update(dt, t);
			const double eps = 1e-6;
			inside = inside && crop.x >= -eps && crop.y >= -eps && crop.x + crop.w <= w + eps &&
				 crop.y + crop.h <= h + eps && crop.w > 0;
			if (each)
				each();
		}
	}
	double zoom() const { return h / crop.h; }
	double fx(double cx) const { return (cx - crop.x) / crop.w; }
	double fy(double cy) const { return (cy - crop.y) / crop.h; }
};

static Face at(double cx, double cy, double h, float score = 0.9f)
{
	Face f;
	f.w = (float)(h * 0.8), f.h = (float)h;
	f.x = (float)cx - f.w / 2, f.y = (float)cy - f.h / 2;
	f.score = score;
	return f;
}

// A still face, tracked and at rest. x and h may be changed afterwards.
struct Still : Sim {
	double x = 800, y = 500, size = 220;
	float score = 0.9f;
	bool seen = true;
	Still(const FramingConfig &g = {}, double settle = 10)
	{
		cfg = g;
		face = [this](double, Face &f) { f = at(x, y, size, score); return seen; };
		begin();
		run(settle);
	}
	Still(const Still &) = delete;
	void set() { c.configure(cfg); }
	double size_shown() const { return size / crop.h / cfg.vis_h; }
};

static FramingConfig with(const std::function<void(FramingConfig &)> &f)
{
	FramingConfig g;
	f(g);
	return g;
}

static double t90(Still &s, double to, double *peak = nullptr)
{
	const double from = s.crop.x + s.crop.w / 2, t0 = s.t;
	double t = 99;
	s.x = to;
	s.run(6, [&] {
		const double p = (s.crop.x + s.crop.w / 2 - from) / (to - from);
		if (t > 98 && p > 0.9)
			t = s.t - t0;
		if (peak)
			*peak = std::max(*peak, p);
	});
	return t;
}

int main()
{
	{ // frames the face where the settings ask
		Sim s;
		s.face = [](double, Face &f) { f = at(800, 500, 220); return true; };
		s.begin();
		s.run(8);
		CHECK(std::fabs(s.fx(800) - 0.5) < 0.06, "static face centred: x=%.3f", s.fx(800));
		CHECK(std::fabs(s.fy(500) - 0.42) < 0.06, "static face height: y=%.3f", s.fy(500));
		CHECK(std::fabs(220 / s.crop.h - 0.35) < 0.05, "face size: %.3f", 220 / s.crop.h);
		CHECK(s.inside, "crop stays inside the source");
	}
	{ // still but noisy face must not move the camera
		Sim s;
		s.noise = 0.04;
		s.face = [](double, Face &f) { f = at(960, 540, 220); return true; };
		s.begin();
		s.run(8);
		const Crop a = s.crop;
		double drift = 0;
		s.run(300, [&] { drift = std::max({drift, std::fabs(s.crop.x - a.x), std::fabs(s.crop.h - a.h)}); });
		CHECK(drift < 1.0, "no jitter in 5 min of noise: %.3f px", drift);
	}
	for (double fps : {30.0, 60.0, 144.0}) { // step response
		Sim s;
		s.fps = fps;
		double x = 700;
		s.face = [&](double, Face &f) { f = at(x, 540, 220); return true; };
		s.begin();
		s.run(8);
		const double from = s.crop.x + s.crop.w / 2, t0 = s.t;
		x = 1000;
		double peak = 0, t90 = -1;
		s.run(5, [&] {
			const double p = s.crop.x + s.crop.w / 2;
			peak = std::max(peak, p);
			if (t90 < 0 && p > from + 0.9 * (x - from))
				t90 = s.t - t0;
		});
		CHECK(t90 > 0 && t90 < 1.3, "step at %.0f fps: 90%% in %.2f s", fps, t90);
		CHECK(peak < x + 0.02 * s.crop.h, "step at %.0f fps: overshoot %.1f px", fps, peak - x);
	}
	{ // standing up: how far does the face get from its place?
		Sim s;
		double start = 1e9;
		auto cy = [&](double t) { return 760 - 450 * std::clamp((t - start) / 0.8, 0.0, 1.0); };
		s.face = [&](double t, Face &f) { f = at(960, cy(t), 220); return true; };
		s.begin();
		s.run(8);
		start = s.t;
		double lo = 1;
		s.run(4, [&] { lo = std::min(lo, s.fy(cy(s.t))); });
		CHECK(lo > 0.0, "standing up keeps the face centre visible: min y=%.3f", lo);
	}
	{ // lost: hold, then wide; reacquire
		Sim s;
		bool vis = true;
		s.face = [&](double, Face &f) { f = at(700, 500, 220); return vis; };
		s.begin();
		s.run(8);
		const Crop a = s.crop;
		vis = false;
		s.run(4);
		CHECK(std::fabs(s.crop.x - a.x) < 1 && std::fabs(s.crop.h - a.h) < 1, "holds for 4 s when lost");
		s.run(12);
		CHECK(s.crop.h > 1060, "wide shot after a long loss: h=%.0f", s.crop.h);
		vis = true;
		s.run(8);
		CHECK(std::fabs(s.fx(700) - 0.5) < 0.1, "reacquired: x=%.3f", s.fx(700));
		CHECK(s.inside, "crop stays inside the source");
	}
	{ // a face in the corner and a visible area narrower than the source
		Sim s;
		s.face = [](double, Face &f) { f = at(120, 100, 200); return true; };
		s.begin();
		s.run(8);
		CHECK(s.inside && !s.c.moving(), "corner face: inside and at rest");
		Sim v;
		v.cfg.vis_x = 0.4, v.cfg.vis_w = 0.4;
		v.face = [](double, Face &f) { f = at(960, 540, 300); return true; };
		v.begin();
		v.run(8);
		CHECK(std::fabs(v.fx(960) - 0.6) < 0.06, "centred in the visible part: x=%.3f", v.fx(960));
	}
	{ // tight scene crop and a face too big for any zoom: the visible part still pans
		for (double x : {420.0, 960.0, 1500.0}) {
			Sim s;
			s.cfg.vis_x = 0.295, s.cfg.vis_w = 0.371, s.cfg.vis_y = 0.052, s.cfg.vis_h = 0.758;
			s.cfg.face_frac = 0.52;
			s.face = [x](double, Face &f) { f = at(x, 520, 450); return true; };
			s.begin();
			s.run(8);
			const double l = s.crop.x + 0.295 * s.crop.w, r = l + 0.371 * s.crop.w;
			CHECK(std::fabs((x - l) / (r - l) - 0.5) < 0.15 && l > -1 && r < 1921,
			      "cropped, zoom %.2f, face at %.0f: %.2f of the visible width", 1080 / s.crop.h, x,
			      (x - l) / (r - l));
		}
	}
	{ // single false positive elsewhere
		Sim s;
		bool ghost = false;
		s.face = [&](double, Face &f) { f = ghost ? at(1700, 900, 400) : at(700, 500, 220); return true; };
		s.begin();
		s.run(8);
		const Crop a = s.crop;
		ghost = true;
		s.run(0.2);
		ghost = false;
		s.run(3);
		CHECK(std::fabs(s.crop.x - a.x) < 1, "ignores a brief false positive");
	}
	{ // every option does what it says
		Still fast(with([](FramingConfig &g) { g.smoothness = 0; })), mid, slow(with([](FramingConfig &g) { g.smoothness = 100; }));
		const double a = t90(fast, 1100), b = t90(mid, 1100), c = t90(slow, 1100);
		CHECK(a < b - 0.15 && b < c - 0.5 && b < 1.3, "smoothness 0, 50, 100: 90%% in %.2f, %.2f, %.2f s", a, b, c);

		Still dull(with([](FramingConfig &g) { g.sensitivity = 0; })), keen(with([](FramingConfig &g) { g.sensitivity = 100; }));
		const double d0 = dull.crop.x, k0 = keen.crop.x;
		dull.x += 0.2 * dull.crop.h, keen.x += 0.1 * keen.crop.h;
		dull.run(4), keen.run(4);
		CHECK(std::fabs(dull.crop.x - d0) < 1, "sensitivity 0 ignores 20 %% of the height: %.1f px", dull.crop.x - d0);
		CHECK(keen.crop.x - k0 > 0.07 * keen.crop.h, "sensitivity 100 follows 10 %%: %.1f px", keen.crop.x - k0);

		for (double z : {1.0, 1.1, 1.5, 4.0}) {
			Still s(with([z](FramingConfig &g) { g.max_zoom = z; g.face_frac = 0.6; }));
			CHECK(std::fabs(s.zoom() - std::min(z, 0.6 / 220 * 1080)) < 0.02, "max_zoom %.1f: %.3f", z, s.zoom());
		}
		Still late(with([](FramingConfig &g) { g.max_zoom = 1.1; }), 0);
		late.seen = false;
		late.run(12);
		late.seen = true;
		late.run(6);
		CHECK(std::fabs(late.zoom() - 1.1) < 0.005, "max_zoom 1.1, face found late: %.3f", late.zoom());
		Still v(with([](FramingConfig &g) { g.vis_h = 0.7, g.vis_y = 0.2; }));
		CHECK(std::fabs(v.size_shown() - 0.35) < 0.02, "face size counts the visible height: %.3f", v.size_shown());
	}
	{ // what happens when the face is lost
		Still hold(with([](FramingConfig &g) { g.wide_when_lost = false; })), wait(with([](FramingConfig &g) { g.lost_delay = 10; }));
		const Crop a = hold.crop, b = wait.crop;
		hold.seen = wait.seen = false;
		hold.run(60), wait.run(9);
		CHECK(std::fabs(hold.crop.x - a.x) < 1 && std::fabs(hold.crop.h - a.h) < 1, "Hold keeps the framing for good");
		CHECK(std::fabs(wait.crop.h - b.h) < 1, "lost_delay 10: still there after 9 s");
		wait.run(9);
		CHECK(wait.crop.h > 1070, "lost_delay 10: wide after 18 s");
		hold.cfg.max_zoom = 1.2;
		hold.set();
		hold.run(8);
		CHECK(std::fabs(hold.zoom() - 1.2) < 0.01, "Hold, face lost: a new zoom limit still counts: %.3f", hold.zoom());

		Still near(FramingConfig{});
		near.size = 330;
		near.run(8);
		CHECK(near.zoom() > 1.1, "slightly zoomed: %.2f", near.zoom());
		near.seen = false;
		near.run(25);
		CHECK(near.zoom() < 1.005, "even a slight zoom opens up completely: %.3f", near.zoom());
	}
	{ // lost while walking: a later change frames the last place seen, without lead (the last look is a bit older)
		Still s(with([](FramingConfig &g) { g.wide_when_lost = false; }));
		s.x = 600; // so that the walk ends away from the edge
		s.run(5);
		s.run(1, [&] { s.x += 600.0 / 60; });
		const double last = s.x;
		s.seen = false;
		s.run(4);
		for (double y : {0.41, 0.4}) { // dragging a slider: the second change finds the camera moving
			s.cfg.face_pos_y = y;
			s.set();
			s.run(0.1);
		}
		s.run(6);
		CHECK(s.fx(last) > 0.52 && s.fx(last) < 0.6, "lost while walking, then a new setting: x=%.3f", s.fx(last));
	}
	{ // confidence needed to start and to go on
		Still weak(FramingConfig{}, 0);
		weak.score = 0.65f;
		weak.run(5);
		CHECK(!weak.c.tracking(), "score 0.65 does not start tracking");
		weak.score = 0.75f;
		weak.run(8);
		CHECK(weak.c.tracking(), "score 0.75 does");
		weak.score = 0.55f, weak.x = 1000;
		weak.run(5);
		CHECK(weak.c.tracking() && std::fabs(weak.fx(1000) - 0.5) < 0.05, "score 0.55 is enough to go on");
		weak.score = 0.45f;
		weak.run(3);
		CHECK(!weak.c.tracking(), "score 0.45 is not");
	}
	{ // three agreeing detections to start
		FramingController c;
		c.configure({});
		c.set_source(1920, 1080);
		const Face f = at(800, 500, 220), g = at(1500, 500, 220);
		const Face seq[] = {f, f, g, f, f};
		double t = 0;
		for (const Face &x : seq)
			c.on_faces(&x, 1, t += 0.1);
		c.on_faces(nullptr, 0, t += 0.1);
		c.on_faces(&f, 1, t += 0.1), c.on_faces(&f, 1, t += 0.1);
		CHECK(!c.tracking(), "two agreeing detections are not enough");
		c.on_faces(&f, 1, t += 0.1);
		CHECK(c.tracking() && c.face_score() == f.score, "three are");
	}
	for (bool swapped : {false, true}) { // whom to pick
		Sim s, m;
		s.first_last = m.first_last = swapped;
		s.face = [](double, Face &f) { f = at(700, 500, 240); return true; };
		s.second = [](double, Face &f) { f = at(1300, 500, 130); return true; };
		m.face = [](double, Face &f) { f = at(960, 540, 200); return true; };
		m.second = [](double, Face &f) { f = at(150, 200, 210); return true; };
		s.begin(), m.begin();
		s.run(6), m.run(6);
		CHECK(std::fabs(s.fx(700) - 0.5) < 0.05, "picks the bigger face%s", swapped ? ", listed last" : "");
		CHECK(std::fabs(m.fx(960) - 0.5) < 0.05, "similar sizes: the central one%s", swapped ? ", listed last" : "");
	}
	{ // a slow drift is one long move, not a series of starts and stops
		Still s(with([](FramingConfig &g) { g.smoothness = g.sensitivity = 100; }));
		int starts = 0;
		bool was = false;
		s.run(20, [&] {
			s.x += 0.035 * s.crop.h / 60;
			starts += s.c.moving() && !was;
			was = s.c.moving();
		});
		CHECK(starts == 1, "slow drift: %d start(s)", starts);
	}
	{ // steady walk: the lead cuts the lag from 0.19 to 0.13, no more
		Still s;
		double lo = 1, hi = 0;
		s.x = 500;
		s.run(5);
		const double t0 = s.t;
		s.run(2, [&] {
			s.x += 450.0 / 60;
			if (s.t > t0 + 0.8)
				lo = std::min(lo, s.fx(s.x)), hi = std::max(hi, s.fx(s.x));
		});
		CHECK(hi < 0.65 && lo > 0.59, "walking at 450 px/s: face between %.3f and %.3f", lo, hi);
	}
	{ // a hiccup of the video thread must not become a leap
		Still a, b;
		a.x = b.x = 1100;
		a.run(0.3), b.run(0.3);
		const Crop p = a.c.update(5, a.t), q = b.c.update(0.25, b.t);
		CHECK(std::fabs(p.x - q.x) < 1e-6, "a 5 s frame counts as 0.25 s");
	}
	{ // the camera goes to the exact new goal, however small the change
		Still s;
		s.cfg.max_zoom = 4;
		s.set();
		s.run(6);
		for (double d : {0.01, -0.02, 0.06, 0.15}) {
			s.cfg.face_frac += d, s.cfg.face_pos_y -= d / 2;
			s.set();
			s.run(6);
			CHECK(std::fabs(s.size_shown() - s.cfg.face_frac) < 0.002 && std::fabs(s.fy(500) - s.cfg.face_pos_y) < 0.004,
			      "face size %+.0f points: %.1f %% at height %.1f %%", d * 100, s.size_shown() * 100, s.fy(500) * 100);
		}
		CHECK(!s.c.moving(), "and rests there");
		s.cfg.face_pos_y += 0.02;
		s.set();
		s.run(6);
		CHECK(std::fabs(s.fy(500) - s.cfg.face_pos_y) < 0.004, "height alone: %.1f %%", s.fy(500) * 100);
		s.x += 0.1 * s.crop.h; // off centre, inside the dead zone
		bool busy = false, moved = false;
		s.run(0.3, [&] { busy = busy || s.c.busy(), moved = moved || s.c.moving(); });
		CHECK(!moved && busy, "a small fast move: no camera move, but another look soon");
		s.run(3);
		CHECK(!s.c.moving() && !s.c.busy(), "then calm again");
		const Crop a = s.crop;
		s.cfg.smoothness = 10, s.cfg.sensitivity = 45, s.cfg.lost_delay = 9, s.cfg.wide_when_lost = false;
		s.set();
		s.run(4);
		CHECK(std::fabs(s.crop.x - a.x) < 0.01 && std::fabs(s.crop.h - a.h) < 0.01, "other settings do not move it");
	}
	// Another face: a similar size nearby may be ours after a jump, anything else has to wait.
	for (double other : {200.0, 140.0}) {
		Still s;
		s.second = [&](double, Face &f) { f = at(1300, 450, other); return !s.seen; };
		s.seen = false;
		const double t0 = s.t;
		double when = 0;
		s.run(5, [&] {
			if (!when && std::fabs(s.c.face_height() - other) < 1)
				when = s.t - t0;
		});
		CHECK(std::fabs(s.fx(1300) - 0.5) < 0.15, "camera on the new face: x=%.2f", s.fx(1300));
		const double least = other == 200 ? 0.5 : 2;
		CHECK(when > least - 0.05 && when < least + 0.5, "face of %.0f px instead of 220: taken over after %.1f s", other, when);
		s.seen = true;
		s.second = [&](double, Face &f) { f = at(1300, 450, other); return true; };
		s.run(4);
		CHECK(std::fabs(s.fx(800) - 0.5) < 0.05, "and given back when the first one returns: x=%.2f", s.fx(800));
		s.run(20);
		CHECK(std::fabs(s.fx(800) - 0.5) < 0.05, "for good");
	}
	{ // someone known to be beside us does not take over early, whatever the size
		for (double x : {1050.0, 1400.0}) {
			Still s;
			s.second = [x](double, Face &f) { f = at(x, 450, 215); return true; };
			s.run(2);
			s.seen = false;
			s.run(1.7);
			const bool held = std::fabs(s.fx(800) - 0.5) < 0.05;
			s.run(4);
			const bool passed = std::fabs(s.fx(x) - 0.5) < 0.1;
			s.seen = true;
			s.run(4);
			CHECK(held && passed && std::fabs(s.fx(800) - 0.5) < 0.05, "person at %.0f, beside us at 800: %s, %s, x=%.2f", x,
			      held ? "waits" : "too early", passed ? "takes over" : "ignored", s.fx(800));
		}
	}
	{ // two people side by side, each missed now and then
		Still s;
		std::mt19937 r(3);
		auto lucky = [&] { return r() % 100 >= 15; };
		s.face = [&](double, Face &f) { f = at(800, 500, 220); return lucky(); };
		s.second = [&](double, Face &f) { f = at(1060, 450, 215); return lucky(); };
		double off = 0;
		s.run(120, [&] { off = std::max(off, std::fabs(s.fx(800) - 0.5)); });
		CHECK(off < 0.05, "side by side with dropouts, no ping-pong: %.3f", off);
	}
	{ // after both are gone the first one is preferred, but not for ever
		for (double away : {10.0, 90.0}) {
			Still s;
			s.size = 180;
			s.run(3);
			s.seen = false;
			s.run(away);
			s.seen = true;
			s.second = [](double, Face &f) { f = at(1400, 500, 260); return true; };
			bool never = true;
			s.run(6, [&] { never = never && s.c.face_height() < 200; });
			const bool first = never && std::fabs(s.fx(800) - 0.5) < 0.05;
			CHECK(first == (away < 60), "back after %.0f s next to a bigger face: follows the %s", away, first ? "first one" : "bigger one");
		}
	}
	{ // a smaller face seen first (somebody passing, a poster) does not get the camera back from us
		for (double small : {150.0, 200.0}) {
			Still s(FramingConfig{}, 0); // us, from 13 s on; the other one before that and later again
			bool other = true;
			s.size = 240, s.seen = false;
			s.second = [&](double, Face &f) { f = at(1450, 430, small); return other; };
			s.run(10);
			const bool found = std::fabs(s.fx(1450) - 0.5) < 0.1;
			other = false;
			s.run(3);
			s.seen = true;
			s.run(10);
			other = true;
			double off = 0;
			s.run(5, [&] { off = std::max(off, std::fabs(s.fx(800) - 0.5)); });
			CHECK(found && off < 0.05, "face of %.0f px seen first, back beside ours of 240: at most %.2f off", small, off);
			s.seen = false; // we leave, the camera goes there; now ours is the one to return to
			s.run(6);
			const bool passed = std::fabs(s.fx(1450) - 0.5) < 0.1;
			s.seen = true;
			s.run(4);
			CHECK(passed && std::fabs(s.fx(800) - 0.5) < 0.05, "and we get it back from that one: x=%.2f", s.fx(800));
			s.seen = other = false;
			s.run(10);
			s.seen = other = true;
			s.run(6);
			CHECK(std::fabs(s.fx(800) - 0.5) < 0.05, "also after both were gone: x=%.2f", s.fx(800));
		}
	}
	{ // a poster found first, then covered by us, then in view again
		Still s(FramingConfig{}, 0);
		bool sitting = false, leaning = false;
		s.size = 260, s.x = 1150, s.y = 480;
		s.face = [&](double, Face &f) { f = at(s.x, s.y, s.size); return sitting; };
		s.second = [&](double, Face &f) { f = at(1300, 350, 110, 0.75f); return !sitting || leaning; };
		s.run(10);
		const bool found = std::fabs(s.fx(1300) - 0.5) < 0.1;
		sitting = true;
		s.run(20);
		leaning = true, s.x = 900;
		s.run(20);
		CHECK(found && std::fabs(s.fx(900) - 0.5) < 0.05, "poster uncovered: we are at x=%.2f", s.fx(900));
	}
	for (double size : {200.0, 230.0}) { // coming back a little nearer or farther, next to an equal
		Still s;
		s.size = 215, s.noise = 0.01;
		s.second = [&](double, Face &f) { f = at(1300, 450, 215); return !s.seen; };
		s.run(3);
		s.seen = false;
		s.run(5);
		const bool passed = std::fabs(s.fx(1300) - 0.5) < 0.1;
		s.second = [](double, Face &f) { f = at(1300, 450, 215); return true; };
		s.size = size, s.x = 850, s.seen = true;
		s.run(4);
		CHECK(passed && std::fabs(s.fx(850) - 0.5) < 0.05, "back with %.0f px instead of 215: x=%.2f", size, s.fx(850));
	}
	{ // dead zone and pace go by what is visible: here 712 x 819 of 1920 x 1080
		FramingConfig g;
		g.vis_x = 0.295, g.vis_w = 0.371, g.vis_y = 0.052, g.vis_h = 0.758;
		g.face_frac = 0.52, g.sensitivity = 75, g.smoothness = 37, g.face_pos_y = 0.35;
		Still s(g);
		auto seen_at = [&](double x) { return (s.fx(x) - g.vis_x) / g.vis_w; };
		double rest = 0;
		for (int i = 0; i < 150; i++) {
			s.x += 0.5;
			s.run(0.1);
			if (!s.c.moving())
				rest = std::max(rest, std::fabs(seen_at(s.x) - 0.5));
		}
		CHECK(rest > 0.07 && rest < 0.105, "narrow visible part: rests at most %.3f of its width off centre", rest);
		s.run(5);
		const double from = s.x, t0 = s.t;
		double worst = 0;
		s.run(4, [&] {
			const double q = std::min(1.0, (s.t - t0) / 0.8);
			s.x = from + 300 * q * q * (3 - 2 * q);
			worst = std::max(worst, std::fabs(seen_at(s.x) - 0.5));
		});
		CHECK(worst < 0.5, "300 px in 0.8 s: the face centre stays in the visible part (%.2f)", worst);
	}
	{ // cut to the new framing when the scene changes
		Still s;
		s.cfg.vis_x = 0.1, s.cfg.vis_w = 0.4;
		s.set(), s.c.snap();
		s.run(0.001);
		CHECK(std::fabs(s.fx(800) - 0.3) < 0.002 && std::fabs(s.size_shown() - 0.35) < 0.002 && !s.c.moving(),
		      "snap: there in one frame, x=%.3f", s.fx(800));
		const Crop a = s.crop;
		s.run(2);
		CHECK(std::fabs(s.crop.x - a.x) < 1, "and stays: %.2f px", s.crop.x - a.x);
		s.cfg.vis_x = 0, s.cfg.vis_w = 1;
		s.set();
		s.run(0.1);
		CHECK(std::fabs(s.fx(800) - 0.5) > 0.02, "without snap it glides");
		s.x = 60; // in the corner: the bounds count here too
		s.run(5);
		s.c.snap();
		s.run(0.1);
		CHECK(s.inside && s.crop.x < 1e-6, "snap stays inside the source");

		s.x = 800;
		s.run(5);
		s.seen = false;
		s.run(3.5); // lost, not wide yet
		s.cfg.vis_w = 0.4, s.cfg.vis_h = 0.7;
		s.set(), s.c.snap();
		s.run(0.001);
		CHECK(std::fabs(s.fx(800) - 0.2) < 0.03 && std::fabs(s.size_shown() - 0.35) < 0.002,
		      "snap while lost: the last place seen, x=%.3f, size %.3f", s.fx(800), s.size_shown());
		s.run(3), s.c.snap(), s.run(0.001);
		CHECK(s.zoom() < 1.001, "snap while wide: full frame");
	}
	{ // nearly the same visible area: no move; small steps add up all the same
		Still s(with([](FramingConfig &g) { g.vis_x = 0.2, g.vis_w = 0.5; }));
		s.x += 0.05 * s.crop.h;
		s.run(3);
		const Crop a = s.crop;
		s.cfg.vis_x = 0.21, s.cfg.vis_w = 0.49;
		const bool small = s.c.configure(s.cfg);
		s.run(3);
		CHECK(!small && std::fabs(s.crop.x - a.x) < 1e-6 && std::fabs(s.crop.h - a.h) < 1e-6, "area 2 %% narrower: moved %.2g px, zoomed %.2g px", s.crop.x - a.x,
		      s.crop.h - a.h);
		s.cfg.vis_x = 0.22, s.cfg.vis_w = 0.48;
		const bool sum = s.c.configure(s.cfg);
		s.run(5);
		CHECK(sum && std::fabs(s.fx(s.x) - 0.46) < 0.003, "again 2 %%: framed anew, x=%.3f, wanted 0.46", s.fx(s.x));
		s.cfg.vis_h = 0.96;
		CHECK(s.c.configure(s.cfg) && !s.c.configure(s.cfg), "4 %% less height counts too, once");
	}
	printf("%d failure(s)\n", failures);
	return failures != 0;
}
