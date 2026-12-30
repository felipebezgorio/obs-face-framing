// Camera-operator logic: noisy face boxes in, smooth crop rectangle out.
// No OBS dependency, no allocation, so it can be tested on its own.
#pragma once

#include <algorithm>
#include <cmath>

namespace ft {

struct Face {
	float x = 0, y = 0, w = 0, h = 0; // source pixels
	float score = 0;                  // 0..1
	float cx() const { return x + w * 0.5f; }
	float cy() const { return y + h * 0.5f; }
};

struct Crop {
	double x = 0, y = 0, w = 0, h = 0; // source pixels
};

struct FramingConfig {
	double face_frac = 0.35;   // face height / visible height
	double face_pos_y = 0.42;  // face centre, from the top of the visible area
	double max_zoom = 2.0;     // 1 = no zoom
	double smoothness = 50;    // 0..100
	double sensitivity = 50;   // 0..100
	double score_acquire = 0.7;
	double score_keep = 0.5;
	bool wide_when_lost = true;
	double lost_delay = 5.0; // seconds before easing to the wide shot
	// Part of the output that is really seen (0..1), e.g. after a scene-item crop.
	double vis_x = 0, vis_y = 0, vis_w = 1, vis_h = 1;
};

class FramingController {
public:
	// Returns whether the camera has to go to a new framing.
	bool configure(const FramingConfig &c)
	{
		// New framing settings must be met exactly, however small the change is.
		// The way the camera moves and the lost settings do not move it, and neither
		// does a visible area that is nearly the one it was last sent to.
		const FramingConfig &o = framed_;
		const bool reframe = c.face_frac != o.face_frac || c.face_pos_y != o.face_pos_y || c.max_zoom != o.max_zoom ||
				     shifted(c.vis_x, c.vis_w, o.vis_x, o.vis_w) ||
				     shifted(c.vis_y, c.vis_h, o.vis_y, o.vis_h);
		if (reframe)
			force_ = true, framed_ = c;
		cfg_ = c;
		T_ = 0.45 * std::pow(2.0, (c.smoothness - 50) / 40);
		Tfast_ = 0.62 * T_;
		Tz_ = 2.2 * T_;
		vmax_ = 1.5 * 0.45 / T_;
		dout_ = 0.14 * std::pow(2.0, (50 - c.sensitivity) / 50);
		din_ = 0.3 * dout_;
		return reframe;
	}

	void set_source(double w, double h)
	{
		if (w == sw_ && h == sh_)
			return;
		sw_ = w;
		sh_ = h;
		reset();
	}

	// The next update() cuts straight to the ideal framing instead of gliding.
	void snap() { snap_ = true; }

	void reset()
	{
		tracking_ = false;
		wide_ = true;
		candidates_ = returns_ = n_others_ = 0;
		old_.h = 0;
		px_ = Axis{sw_ * 0.5};
		py_ = Axis{sh_ * 0.5};
		pz_ = Axis{std::log(std::max(1.0, sh_))};
		fit_wide();
	}

	bool tracking() const { return tracking_; }
	double face_height() const { return last_box_.h; }
	float face_score() const { return last_box_.score; }
	bool moving() const { return px_.active || py_.active || pz_.active; }
	// Worth looking again soon: the camera moves, or the face seems to have started to.
	bool busy() const { return moving() || std::max(std::fabs(fx_.raw), std::fabs(fy_.raw)) > 0.5 * unit(); }

	// capture_t: time at which the analysed frame was captured, in seconds.
	void on_faces(const Face *faces, int n, double capture_t)
	{
		if (sh_ <= 0)
			return;
		if (capture_t - old_t_ > kRemember)
			old_.h = 0;
		if (!tracking_) {
			// Several agreeing detections are needed before the camera moves.
			const Face *first = pick(faces, n);
			if (!first)
				candidates_ = 0;
			else if (agreed(*first))
				start(faces, n, *first, capture_t);
			return;
		}

		const Face *best = match(faces, n, capture_t - last_seen_);
		const Face *back = old_.h > 0 ? find(faces, n, old_) : nullptr;
		if (back && smaller(*back, last_box_))
			back = nullptr; // more likely a poster or a passer-by that was seen first
		returns_ = back && back != best ? returns_ + 1 : 0;
		if (returns_ >= 3) {
			start(faces, n, *back, capture_t);
			return;
		}
		if (!best)
			return;
		if (!similar(*best, last_box_)) {
			remember();
			start(faces, n, *best, capture_t);
			return;
		}
		note_others(faces, n, *best, capture_t);

		const double h = std::clamp(capture_t - last_seen_, 0.001, 1.0);
		const double u = unit();
		fx_.push(best->cx(), h, 1.0, 1.0 / u);
		fy_.push(best->cy(), h, 1.0, 1.0 / u);
		fh_.push(std::log(std::max(1.0f, best->h)), h, 0.3, 0.3);
		last_box_ = *best;
		last_seen_ = capture_t;
	}

	Crop update(double dt, double now)
	{
		if (sw_ <= 0 || sh_ <= 0)
			return {};
		dt = std::clamp(dt, 0.0, 0.25);

		const double lost = now - last_seen_;
		if (tracking_ && lost > kForget) {
			tracking_ = false;
			remember();
		}
		if (!tracking_ && !wide_ && cfg_.wide_when_lost && lost > cfg_.lost_delay)
			wide_ = true;

		if (snap_)
			px_.active = py_.active = force_ = false; // no lead
		if (wide_)
			fit_wide();
		else if (tracking_ || force_ || snap_)
			follow_goal();

		const double slow = wide_ ? std::max(1.5, Tz_) : 0;
		const double T = wide_ ? slow : T_;
		const double Tf = wide_ ? slow : Tfast_;
		const double Tz = wide_ ? slow : Tz_;

		// Zoom first, then pan inside the resulting size.
		if (snap_) {
			pz_ = Axis{goal_z_};
		} else {
			latch(pz_, goal_z_, 1.0, wide_ ? 0.0 : 0.14, 0.04, Tz, Tz, dt);
			integrate(pz_, 0.5, dt);
		}
		const double zmax = std::log(sh_);
		if (pz_.x > zmax) {
			pz_.x = zmax;
			pz_.v = std::min(pz_.v, 0.0);
		}

		const double H = crop_h(), W = H * sw_ / sh_;
		pan(px_, goal_x_ + (wide_ ? 0 : 0.5 - ax()) * W, W, cfg_.vis_x, cfg_.vis_w, sw_, H, T, Tf, dt);
		pan(py_, goal_y_ + (wide_ ? 0 : 0.5 - ay()) * H, H, cfg_.vis_y, cfg_.vis_h, sh_, H, T, Tf, dt);
		force_ = snap_ = false;
		return {px_.x - W * 0.5, py_.x - H * 0.5, W, H};
	}

private:
	static constexpr double kForget = 2.0;    // seconds until any other face may be picked
	static constexpr double kMoved = 0.5;     // same, for one that may be ours after a jump
	static constexpr double kRemember = 60.0; // seconds an abandoned face is preferred
	static constexpr double kLead = 0.25;     // seconds of motion to anticipate
	static constexpr double kStep = 0.7;      // face heights a face may move between detections
	static constexpr int kOthers = 8;

	struct Axis {
		double x = 0, v = 0, goal = 0, omega = 1, quiet = 0;
		bool active = false;
		explicit Axis(double p = 0) : x(p), goal(p) {}
	};

	struct OneEuro {
		double f = 0, d = 0, prev = 0, raw = 0;
		static double alpha(double fc, double h) { return 1 / (1 + 1 / (6.283185307179586 * fc * h)); }
		void start(double z) { f = prev = z, d = raw = 0; }
		void push(double z, double h, double fcmin, double beta)
		{
			raw = (z - prev) / h;
			prev = z;
			d += alpha(1.0, h) * ((z - f) / h - d);
			f += alpha(fcmin + beta * std::fabs(d), h) * (z - f);
		}
	};

	double crop_h() const { return std::exp(pz_.x); }
	// Length that distances and speeds are judged by: the shorter visible side.
	double unit() const
	{
		const double H = crop_h();
		return H * std::max(0.05, std::min(cfg_.vis_h, cfg_.vis_w * sw_ / sh_));
	}
	// Where the face centre should sit inside the crop.
	double ax() const { return cfg_.vis_x + cfg_.vis_w * 0.5; }
	double ay() const { return cfg_.vis_y + cfg_.vis_h * cfg_.face_pos_y; }

	void start(const Face *f, int n, const Face &b, double t)
	{
		if (is_old(b))
			old_.h = 0;
		force_ = force_ || wide_;
		tracking_ = true;
		wide_ = false;
		candidates_ = returns_ = n_others_ = 0;
		note_others(f, n, b, t);
		fx_.start(b.cx());
		fy_.start(b.cy());
		fh_.start(std::log(std::max(1.0f, b.h)));
		last_box_ = b;
		last_seen_ = t;
	}

	void follow_goal()
	{
		// Lead fast moves to hide detection latency; never while calm.
		const double u = unit();
		goal_x_ = fx_.f + lead(fx_, u, px_.active && tracking_);
		goal_y_ = fy_.f + lead(fy_, u, py_.active && tracking_);
		const double want = std::exp(fh_.f) / (cfg_.face_frac * std::max(0.05, cfg_.vis_h));
		goal_z_ = std::log(std::clamp(want, sh_ / std::max(1.0, cfg_.max_zoom), sh_));
	}

	static double lead(const OneEuro &f, double u, bool active)
	{
		// The latest sample must confirm the motion, so a single jump is not led.
		if (f.raw * f.d <= 0)
			return 0;
		const double speed = f.d, v = std::min(std::fabs(f.raw), std::fabs(f.d)) / u;
		if (!active || v < 0.3)
			return 0;
		const double d = std::min((v - 0.3) * kLead, 0.25) * u;
		return speed > 0 ? d : -d;
	}

	void fit_wide()
	{
		goal_z_ = std::log(std::max(1.0, sh_));
		goal_x_ = sw_ * 0.5;
		goal_y_ = sh_ * 0.5;
	}

	static double distance(const Face &a, const Face &b) { return std::hypot(a.cx() - b.cx(), a.cy() - b.cy()); }

	static bool close(const Face &a, const Face &b, double heights, double ratio)
	{
		const double r = a.h / std::max(1.0f, b.h);
		return distance(a, b) < heights * std::max(a.h, b.h) && r < ratio && r > 1 / ratio;
	}
	static bool similar(const Face &a, const Face &b) { return close(a, b, 1.5, 1.6); }

	// Clearly smaller, beyond what the same face varies by.
	static bool smaller(const Face &a, const Face &b) { return a.h < 0.9f * b.h; }

	// Has an edge or the extent of a visible range changed by more than 3 % of it?
	static bool shifted(double x, double w, double ox, double ow)
	{
		return std::max({std::fabs(x - ox), std::fabs(x + w - ox - ow), std::fabs(w - ow)}) > 0.03 * ow;
	}

	bool agreed(const Face &f)
	{
		if (candidates_ > 0 && !similar(f, cand_))
			candidates_ = 0;
		cand_ = f;
		return ++candidates_ >= 3;
	}

	// Keeps the box of the face being abandoned, unless an older one still counts
	// and is not smaller.
	void remember()
	{
		if (smaller(old_, last_box_) || last_seen_ - old_t_ > kRemember)
			old_ = last_box_, old_t_ = last_seen_;
	}

	const Face *find(const Face *f, int n, const Face &box) const
	{
		const Face *best = nullptr;
		for (int i = 0; i < n; i++)
			if (f[i].score >= cfg_.score_acquire && similar(f[i], box) &&
			    (!best || distance(f[i], box) < distance(*best, box)))
				best = &f[i];
		return best;
	}

	const Face *pick(const Face *f, int n) const
	{
		const Face *best = nullptr;
		double top = 0;
		for (int i = 0; i < n; i++) {
			if (f[i].score < cfg_.score_acquire)
				continue;
			const double off = std::hypot(f[i].cx() / sw_ - 0.5, f[i].cy() / sh_ - 0.5);
			double s = f[i].h * (1.0 - 0.5 * std::min(1.0, off));
			if (is_old(f[i]))
				s *= 100;
			if (s > top)
				top = s, best = &f[i];
		}
		return best;
	}

	// The tracked face among the new ones. A face that is not similar() to the
	// last box is returned only once it may take over.
	const Face *match(const Face *f, int n, double absent)
	{
		const Face *best = nullptr, *moved = nullptr;
		double nearest = 1e30, nearest_moved = 1e30;
		for (int i = 0; i < n; i++) {
			const double d = distance(f[i], last_box_);
			if (f[i].score < cfg_.score_keep || bystander(f[i], last_box_))
				continue;
			if (similar(f[i], last_box_)) {
				if (d < nearest)
					nearest = d, best = &f[i];
			} else if (f[i].score >= cfg_.score_acquire && close(f[i], last_box_, 4, 1.35) && d < nearest_moved) {
				nearest_moved = d, moved = &f[i];
			}
		}
		if (best || !moved) {
			candidates_ = 0;
			return best;
		}
		return agreed(*moved) && absent >= kMoved ? moved : nullptr;
	}

	// Remembers who else is around. The detector may miss them now and then, so
	// a shorter list replaces a longer one only after a while.
	void note_others(const Face *f, int n, const Face &ours, double t)
	{
		Face found[kOthers];
		int k = 0;
		for (int i = 0; i < n && k < kOthers; i++)
			if (distance(f[i], ours) > kStep * ours.h)
				found[k++] = f[i];
		if (k < n_others_ && t - others_t_ < kForget)
			return;
		std::copy(found, found + k, others_);
		n_others_ = k;
		others_t_ = t;
	}

	// Is f somebody known to have been beside `box`, rather than that face after a move?
	bool bystander(const Face &f, const Face &box) const
	{
		const double d = distance(f, box);
		if (d > kStep * box.h)
			for (int i = 0; i < n_others_; i++)
				if (distance(f, others_[i]) < d)
					return true;
		return false;
	}

	bool is_old(const Face &f) const { return similar(f, old_) && !bystander(f, old_); }

	void latch(Axis &a, double goal, double unit, double dout, double din, double T, double Tf, double dt) const
	{
		const double e = std::fabs(goal - a.x) / unit;
		if (force_) {
			if (!a.active)
				a.omega = 2 / T;
			a.active = true;
			a.quiet = -4 * Tz_; // time for all axes to really get there
		}
		if (!a.active) {
			if (e <= dout)
				return;
			a.active = true;
			a.omega = 2 / T;
			a.quiet = 0;
		}
		a.goal = goal;
		const double s = std::clamp((e - dout) / std::max(1e-6, 0.35 - dout), 0.0, 1.0);
		const double w = 2 / (T + (Tf - T) * s * s * (3 - 2 * s));
		a.omega = std::max(a.omega, w); // lowering it mid-move would overshoot
		a.quiet = a.quiet < 0 || (e < din && std::fabs(a.v) / unit < 0.05) ? a.quiet + dt : 0;
		if (a.quiet > 0.3)
			a.active = false;
	}

	// Exact critically damped spring, stable for any dt.
	static void integrate(Axis &a, double vmax, double dt)
	{
		const int n = std::max(1, (int)std::ceil(dt * 120));
		const double h = dt / n, E = std::exp(-a.omega * h);
		const double reach = 2 * vmax / a.omega;
		for (int i = 0; i < n; i++) {
			const double g = a.x + std::clamp(a.goal - a.x, -reach, reach);
			const double j = a.x - g, k = a.v + a.omega * j;
			a.x = g + (j + k * h) * E;
			a.v = (a.v - a.omega * k * h) * E;
		}
	}

	void pan(Axis &a, double goal, double size, double vis, double vis_size, double limit, double ch, double T, double Tf, double dt) const
	{
		// Only the visible part must stay inside the source. With a scene crop it
		// can slide over the whole camera image even without any zoom.
		const double lo = size * (0.5 - vis), hi = std::max(lo, limit - size * (vis + vis_size - 0.5));
		// The dead zone is measured against the reachable goal, or it never releases.
		goal = std::clamp(goal, lo, hi);
		if (snap_) {
			a = Axis{goal};
			return;
		}
		latch(a, goal, unit(), wide_ ? 0.0 : dout_, wide_ ? 0.0 : din_, T, Tf, dt);
		a.goal = std::clamp(a.goal, lo, hi);
		integrate(a, vmax_ * ch, dt);
		if (a.x < lo) {
			a.x = lo;
			a.v = std::max(a.v, 0.0);
		} else if (a.x > hi) {
			a.x = hi;
			a.v = std::min(a.v, 0.0);
		}
	}

	FramingConfig cfg_, framed_; // framed_: the one the camera was last sent to
	double T_ = 0.45, Tfast_ = 0.28, Tz_ = 1.0, vmax_ = 1.5, dout_ = 0.14, din_ = 0.042;
	double sw_ = 0, sh_ = 0;
	double goal_x_ = 0, goal_y_ = 0, goal_z_ = 0;
	double last_seen_ = -1e9;
	double old_t_ = -1e9, others_t_ = -1e9;
	bool tracking_ = false, wide_ = true, force_ = false, snap_ = false;
	int candidates_ = 0, returns_ = 0, n_others_ = 0;
	Face cand_, last_box_, old_, others_[kOthers];
	OneEuro fx_, fy_, fh_;
	Axis px_, py_, pz_;
};

} // namespace ft
