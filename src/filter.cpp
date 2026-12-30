// OBS filter: crops the source around the streamer's face.
//
// Graphics thread: tick() moves the virtual camera; render() draws the crop and,
//   a few times per second, a tiny copy of the frame that is read back later.
// Worker thread: runs the face detector. It never touches the GPU or OBS locks.
#include <graphics/matrix4.h>
#include <obs-module.h>
#include <util/platform.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#include <pmmintrin.h>

#include "detector.hpp"

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kDetectSide = 320;     // longest side of the analysed image
constexpr int kDetectSideFine = 512; // same, for distant faces
// Between GPU copy and map, so map never waits: 3 frames, or 2 if they are long.
constexpr int kReadbackFrames = 3;
constexpr double kReadbackTime = 0.0399;
constexpr int kMaxFaces = 8;

struct Settings {
	ft::FramingConfig framing;
	bool use_scene_crop = true;
	bool only_nested = true;
};

struct Rect01 {
	double x = 0, y = 0, w = 1, h = 1;
	// Less than a pixel apart in a w x h image?
	bool same(const Rect01 &o, int pw, int ph) const
	{
		return std::fabs(x - o.x) * pw < 1 && std::fabs(x + w - o.x - o.w) * pw < 1 &&
		       std::fabs(y - o.y) * ph < 1 && std::fabs(y + h - o.y - o.h) * ph < 1;
	}
};

enum class Status { Hidden, Searching, Following, Failed, Direct };

class FaceFilter {
public:
	explicit FaceFilter(obs_source_t *ctx) : ctx_(ctx)
	{
		obs_enter_graphics();
		char *path = obs_module_file("face-framing.effect");
		char *error = nullptr;
		effect_ = path ? gs_effect_create_from_file(path, &error) : nullptr;
		if (effect_) {
			mul_ = gs_effect_get_param_by_name(effect_, "mul_val");
			add_ = gs_effect_get_param_by_name(effect_, "add_val");
			tap_ = gs_effect_get_param_by_name(effect_, "tap");
			multiplier_ = gs_effect_get_param_by_name(effect_, "multiplier");
			small_ = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
		} else {
			blog(LOG_ERROR, "[face-framing] effect failed: %s", error ? error : "file not found");
		}
		bfree(error);
		bfree(path);
		obs_leave_graphics();
		try {
			worker_ = std::thread([this] { work(); });
		} catch (...) { // no destructor call from here on
			free_graphics();
			throw;
		}
	}

	~FaceFilter()
	{
		{
			std::lock_guard<std::mutex> l(mutex_);
			quit_ = true;
		}
		wake_.notify_one();
		worker_.join();
		if (stat_n_)
			blog(LOG_INFO,
			     "[face-framing] %d detections in %.0f s, %.2f ms average; detector CPU %.2f %% of one core; "
			     "readback map %.3f ms worst",
			     stat_n_, clock_, stat_ms_ / stat_n_, cpu_ms_ / std::max(1.0, clock_ * 10), map_worst_ms_);
		free_graphics();
	}

	Status status() const { return !effect_ || failed_ ? Status::Failed : status_.load(); }

	void update(obs_data_t *s)
	{
		Settings n;
		n.framing.face_frac = obs_data_get_double(s, "face_size") / 100;
		n.framing.max_zoom = obs_data_get_double(s, "max_zoom");
		n.framing.face_pos_y = obs_data_get_double(s, "pos_y") / 100;
		n.framing.smoothness = obs_data_get_double(s, "smoothness");
		n.framing.sensitivity = obs_data_get_double(s, "sensitivity");
		n.framing.wide_when_lost = obs_data_get_int(s, "lost_action") == 0;
		n.framing.lost_delay = obs_data_get_double(s, "lost_delay");
		n.use_scene_crop = obs_data_get_bool(s, "use_scene_crop");
		n.only_nested = obs_data_get_bool(s, "only_nested");
		std::lock_guard<std::mutex> l(settings_mutex_);
		pending_ = n;
		dirty_ = true;
	}

	void tick(float seconds)
	{
		// Hidden sources are ticked but not rendered: freeze time, cost nothing.
		// If about to be shown again, the first frame must already be right.
		const bool visible = rendered_;
		rendered_ = false;
		if (!visible) {
			status_.store(Status::Hidden, std::memory_order_relaxed);
			obs_source_t *parent = obs_filter_get_parent(ctx_);
			if (!parent || !obs_source_showing(parent) || !obs_source_enabled(ctx_))
				return;
		}
		const double dt = visible ? std::min((double)seconds, 0.25) : 0;
		clock_ += dt;
		half_frame_ = dt / 2;

		bool reconfigure = false;
		if (dirty_) {
			std::lock_guard<std::mutex> l(settings_mutex_);
			settings_ = pending_;
			dirty_ = false;
			reconfigure = true;
			next_scene_check_ = 0;
		}

		const bool cut = check_scene(!visible);
		const Rect01 r = settings_.use_scene_crop ? rect_ : Rect01{};
		ft::FramingConfig &f = settings_.framing;
		if (reconfigure || r.x != f.vis_x || r.y != f.vis_y || r.w != f.vis_w || r.h != f.vis_h) {
			f.vis_x = r.x, f.vis_y = r.y, f.vis_w = r.w, f.vis_h = r.h;
			if (camera_.configure(f) && cut)
				camera_.snap();
		}

		const int w = (int)width(), h = (int)height();
		if (w != w_ || h != h_) {
			w_ = w, h_ = h;
			generation_++; // results from the old size are ignored
			camera_.set_source(w, h);
		}

		if (state_.load(std::memory_order_acquire) == State::Done) {
			if (job_generation_ == generation_) {
				camera_.on_faces(faces_, n_faces_, job_time_);
				if (camera_.tracking() && n_faces_ > 0) {
					last_face_ = clock_;
					if (!said_found_)
						blog(LOG_INFO, "[face-framing] face found: %.0f px tall in %dx%d, score %.2f",
						     camera_.face_height(), w_, h_, camera_.face_score());
					said_found_ = true;
				}
				if (n_faces_ > 0)
					best_score_ = std::max(best_score_, faces_[0].score);
			}
			state_.store(State::Idle, std::memory_order_relaxed);
		}
		if (!said_found_ && !said_missing_ && clock_ > 10) {
			blog(LOG_INFO, "[face-framing] no face found in the first 10 s (%dx%d, best score %.2f)", w_, h_,
			     best_score_);
			said_missing_ = true;
		}
		crop_ = camera_.update(dt, clock_);
		if (visible)
			status_.store(bypass()             ? Status::Direct
				      : camera_.tracking() ? Status::Following
							   : Status::Searching,
				      std::memory_order_relaxed);
	}

	void render()
	{
		obs_source_t *target = obs_filter_get_target(ctx_);
		if (!effect_ || !target || w_ <= 0 || h_ <= 0) {
			rendered_ = true;
			obs_source_skip_video_filter(ctx_);
			return;
		}

		const gs_color_space preferred[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
		const gs_color_space space = obs_source_get_color_space(target, OBS_COUNTOF(preferred), preferred);
		const gs_color_format format = gs_get_format_from_space(space);

		// Rendered once per view (program, preview...): analyse only the first.
		if (!rendered_) {
			rendered_ = true;
			capture(format, space);
		}
		if (bypass()) {
			obs_source_skip_video_filter(ctx_);
			return;
		}

		if (!obs_source_process_filter_begin_with_color_space(ctx_, format, space, OBS_NO_DIRECT_RENDERING))
			return;

		float multiplier;
		const char *tech = technique(gs_get_color_space(), space, &multiplier);
		vec2 mul, add;
		vec2_set(&mul, (float)(crop_.w / w_), (float)(crop_.h / h_));
		vec2_set(&add, (float)(crop_.x / w_), (float)(crop_.y / h_));
		if (crop_.w <= 0)
			vec2_set(&mul, 1, 1), vec2_zero(&add);
		gs_effect_set_vec2(mul_, &mul);
		gs_effect_set_vec2(add_, &add);
		gs_effect_set_float(multiplier_, multiplier);

		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		obs_source_process_filter_tech_end(ctx_, effect_, w_, h_, tech);
		gs_blend_state_pop();
	}

	uint32_t width() const { return obs_source_get_base_width(obs_filter_get_target(ctx_)); }
	uint32_t height() const { return obs_source_get_base_height(obs_filter_get_target(ctx_)); }
	obs_source_t *context() const { return ctx_; }

private:
	enum class State { Idle, Staged, Working, Done };

	void free_graphics()
	{
		obs_enter_graphics();
		gs_stagesurface_destroy(stage_);
		gs_texrender_destroy(small_);
		gs_effect_destroy(effect_);
		obs_leave_graphics();
	}

	// A filter added to a scene used inside another one also acts on that scene when
	// it is opened by itself. There, show the original.
	bool bypass() const { return direct_ && settings_.only_nested; }

	double interval() const
	{
		if (bypass()) // just enough to be right when the other scene comes back
			return 1 / 3.0;
		if (camera_.tracking())
			return camera_.busy() ? 1 / 15.0 : 1 / 7.0;
		// Searching: quick at first, then relaxed until something shows up.
		return clock_ - last_face_ < 3 ? 1 / 10.0 : 1 / 3.0;
	}

	void capture(gs_color_format format, gs_color_space space)
	{
		const State s = state_.load(std::memory_order_acquire);
		if (s == State::Staged) {
			stage_age_++;
			if (stage_age_ >= kReadbackFrames || (stage_age_ == 2 && clock_ - job_time_ >= kReadbackTime))
				read_back();
			return;
		}
		// Asked now rather than planned at the last capture, so a face that starts
		// to move is looked at sooner. Half a frame early beats half a frame late.
		if (s != State::Idle || clock_ + half_frame_ < job_time_ + interval())
			return;

		const int longest = std::max(w_, h_);
		fine_ = camera_.tracking() ? camera_.face_height() * kDetectSide < (fine_ ? 34.5 : 30.0) * longest
					   : clock_ - last_face_ > 1;
		const double k = std::min(1.0, (double)(fine_ ? kDetectSideFine : kDetectSide) / longest);
		const int sw = std::max(32, (int)std::lround(w_ * k)), sh = std::max(32, (int)std::lround(h_ * k));
		if (!stage_ || sw != sw_ || sh != sh_) {
			gs_stagesurface_destroy(stage_);
			stage_ = gs_stagesurface_create(sw, sh, GS_BGRA);
			sw_ = sw, sh_ = sh;
			if (!stage_)
				return;
		}

		// OBS keeps this full-size pass for the rest of the frame, so the
		// main draw reuses it.
		if (!obs_source_process_filter_begin_with_color_space(ctx_, format, space, OBS_NO_DIRECT_RENDERING))
			return;
		gs_texrender_reset(small_);
		if (!gs_texrender_begin(small_, sw, sh))
			return;
		vec2 one, zero, tap;
		vec2_set(&one, 1, 1);
		vec2_zero(&zero);
		vec2_set(&tap, 1.0f / (3 * sw), 1.0f / (3 * sh));
		gs_effect_set_vec2(mul_, &one);
		gs_effect_set_vec2(add_, &zero);
		gs_effect_set_vec2(tap_, &tap);
		gs_ortho(0, (float)sw, 0, (float)sh, -100, 100);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		// The shader sees linear light; store it back as ordinary sRGB.
		const bool srgb = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(true);
		obs_source_process_filter_tech_end(ctx_, effect_, sw, sh, "Detect");
		gs_enable_framebuffer_srgb(srgb);
		gs_blend_state_pop();
		gs_texrender_end(small_);

		gs_stage_texture(stage_, gs_texrender_get_texture(small_));
		stage_age_ = 0;
		job_time_ = clock_;
		job_generation_ = generation_;
		state_.store(State::Staged, std::memory_order_relaxed);
	}

	void read_back()
	{
		uint8_t *data;
		uint32_t pitch;
		const uint64_t t0 = os_gettime_ns();
		if (!gs_stagesurface_map(stage_, &data, &pitch)) {
			state_.store(State::Idle, std::memory_order_relaxed);
			return;
		}
		map_worst_ms_ = std::max(map_worst_ms_, (os_gettime_ns() - t0) / 1e6);
		const size_t row = (size_t)sw_ * 4;
		bgra_.resize(row * sh_);
		for (int y = 0; y < sh_; y++)
			memcpy(&bgra_[row * y], data + (size_t)pitch * y, row);
		gs_stagesurface_unmap(stage_);
		job_w_ = sw_, job_h_ = sh_;
		job_scale_x_ = (float)w_ / sw_, job_scale_y_ = (float)h_ / sh_;
		{
			std::lock_guard<std::mutex> l(mutex_);
			state_.store(State::Working, std::memory_order_release);
		}
		wake_.notify_one();
	}

	void work()
	{
		SetThreadDescription(GetCurrentThread(), L"face-framing detector");
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		_MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
		_MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);

		// GetThreadTimes() counts whole scheduler ticks, too coarse for short bursts.
		const uint64_t tsc0 = __rdtsc(), ns0 = os_gettime_ns();
		std::unique_ptr<ft::Detector> detector;
		std::vector<uint8_t> bgr;
		for (;;) {
			{
				std::unique_lock<std::mutex> l(mutex_);
				wake_.wait(l, [this] { return quit_ || state_.load() == State::Working; });
				if (quit_) {
					ULONG64 cycles = 0;
					QueryThreadCycleTime(GetCurrentThread(), &cycles);
					cpu_ms_ = cycles * ((os_gettime_ns() - ns0) / 1e6) /
						  std::max<uint64_t>(1, __rdtsc() - tsc0);
					return;
				}
			}
			const uint64_t t0 = os_gettime_ns();
			n_faces_ = 0;
			try {
				if (!detector)
					detector.reset(new ft::Detector);
				const size_t n = (size_t)job_w_ * job_h_;
				bgr.resize(n * 3);
				for (size_t i = 0; i < n; i++) {
					bgr[i * 3] = bgra_[i * 4];
					bgr[i * 3 + 1] = bgra_[i * 4 + 1];
					bgr[i * 3 + 2] = bgra_[i * 4 + 2];
				}
				n_faces_ = detector->detect(bgr.data(), job_w_, job_h_, faces_, kMaxFaces);
				failed_ = false;
			} catch (const std::exception &e) {
				if (!failed_.exchange(true))
					blog(LOG_ERROR, "[face-framing] detector failed: %s", e.what());
			}
			for (int i = 0; i < n_faces_; i++) {
				faces_[i].x *= job_scale_x_, faces_[i].w *= job_scale_x_;
				faces_[i].y *= job_scale_y_, faces_[i].h *= job_scale_y_;
			}
			stat_ms_ += (os_gettime_ns() - t0) / 1e6;
			stat_n_++;
			state_.store(State::Done, std::memory_order_release);
		}
	}

	static const char *technique(gs_color_space current, gs_color_space source, float *multiplier)
	{
		*multiplier = 1;
		const float white = obs_get_video_sdr_white_level();
		const bool sdr_out = current == GS_CS_SRGB || current == GS_CS_SRGB_16F;
		if (source == GS_CS_SRGB || source == GS_CS_SRGB_16F) {
			if (current != GS_CS_709_SCRGB)
				return "Draw";
			*multiplier = white / 80;
			return "DrawMultiply";
		}
		if (source == GS_CS_709_EXTENDED) {
			if (sdr_out)
				return "DrawTonemap";
			if (current != GS_CS_709_SCRGB)
				return "Draw";
			*multiplier = white / 80;
			return "DrawMultiply";
		}
		if (current == GS_CS_709_SCRGB)
			return "Draw";
		*multiplier = 80 / white;
		return sdr_out ? "DrawMultiplyTonemap" : "DrawMultiply";
	}

	// --- which part of our output does the scene really show? ---

	struct Box {
		double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		bool empty() const { return x1 - x0 < 1 || y1 - y0 < 1; }
	};

	struct Search {
		obs_source_t *wanted;
		// Part of the source being visited that reaches the output, in its pixels;
		// crops: the same without the limits of the canvas.
		Box seen, crops;
		Rect01 rect, crops_rect;
		bool found = false;
		int depth = 0;
	};

	static bool visit_source(Search &s, obs_source_t *src)
	{
		if (src == s.wanted) {
			const double w = obs_source_get_width(src), h = obs_source_get_height(src);
			auto part = [&](const Box &b) { return Rect01{b.x0 / w, b.y0 / h, (b.x1 - b.x0) / w, (b.y1 - b.y0) / h}; };
			s.rect = part(s.seen);
			// Nothing has limited crops yet if the filter's own scene is on the air.
			s.crops_rect = part({std::max(s.crops.x0, 0.0), std::max(s.crops.y0, 0.0), std::min(s.crops.x1, w),
					     std::min(s.crops.y1, h)});
			s.found = true;
		} else if (obs_scene_t *inner = s.depth < 5 ? obs_group_or_scene_from_source(src) : nullptr) {
			s.depth++;
			obs_scene_enum_items(inner, visit_item, &s);
			s.depth--;
		}
		return s.found;
	}

	static bool visit_item(obs_scene_t *, obs_sceneitem_t *item, void *param)
	{
		Search &s = *static_cast<Search *>(param);
		if (!obs_sceneitem_visible(item))
			return true;
		obs_source_t *src = obs_sceneitem_get_source(item);
		const Box outer = s.seen, crops = s.crops;
		s.seen = item_area(item, src, outer);
		if (!s.seen.empty()) {
			s.crops = item_area(item, src, crops);
			visit_source(s, src);
		}
		s.seen = outer, s.crops = crops;
		return !s.found;
	}

	// Same rules as calculate_bounds_data() in obs-scene.c, which keeps its result
	// to itself. over: what sticks out of the box, in source pixels.
	static void trim(double &pos, double &size, double over, bool low, bool high, bool flipped)
	{
		double cut = low ? 0 : high ? over : over / 2;
		if (flipped)
			cut = over - cut;
		pos += std::round(cut);
		size -= std::round(cut) + std::round(over - cut);
	}

	// Part of an item's source that shows up inside the area `outer` of its parent.
	static Box item_area(obs_sceneitem_t *item, obs_source_t *src, const Box &outer)
	{
		obs_sceneitem_crop c;
		obs_sceneitem_get_crop(item, &c);
		double x = c.left, y = c.top;
		double w = (double)obs_source_get_width(src) - c.left - c.right;
		double h = (double)obs_source_get_height(src) - c.top - c.bottom;
		matrix4 m; // cropped source -> parent
		obs_sceneitem_get_draw_transform(item, &m);
		const double det = (double)m.x.x * m.y.y - (double)m.x.y * m.y.x;
		if (w < 1 || h < 1 || std::fabs(det) < 1e-9)
			return {};

		const obs_bounds_type type = obs_sceneitem_get_bounds_type(item);
		if (obs_sceneitem_get_bounds_crop(item) &&
		    (type == OBS_BOUNDS_SCALE_OUTER || type == OBS_BOUNDS_SCALE_TO_WIDTH ||
		     type == OBS_BOUNDS_SCALE_TO_HEIGHT)) {
			vec2 b, scale;
			obs_sceneitem_get_bounds(item, &b);
			obs_sceneitem_get_scale(item, &scale); // only its sign: flipped or not
			const uint32_t align = obs_sceneitem_get_bounds_alignment(item);
			const double sx = std::hypot(m.x.x, m.x.y), sy = std::hypot(m.y.x, m.y.y);
			if (w * sx - b.x > 0.1)
				trim(x, w, w - b.x / sx, align & OBS_ALIGN_LEFT, align & OBS_ALIGN_RIGHT, scale.x < 0);
			else if (h * sy - b.y > 0.1)
				trim(y, h, h - b.y / sy, align & OBS_ALIGN_TOP, align & OBS_ALIGN_BOTTOM, scale.y < 0);
		}

		Box in = {1e30, 1e30, -1e30, -1e30}; // bounding box if the item is rotated
		for (double px : {outer.x0, outer.x1}) {
			for (double py : {outer.y0, outer.y1}) {
				const double dx = px - m.t.x, dy = py - m.t.y;
				const double u = (dx * m.y.y - dy * m.y.x) / det, v = (dy * m.x.x - dx * m.x.y) / det;
				in = {std::min(in.x0, u), std::min(in.y0, v), std::max(in.x1, u), std::max(in.y1, v)};
			}
		}
		return {x + std::max(in.x0, 0.0), y + std::max(in.y0, 0.0), x + std::min(in.x1, w), y + std::min(in.y1, h)};
	}

	bool visible_rect(obs_source_t *scene, Rect01 &r, Rect01 &crops) const
	{
		Search s{obs_filter_get_parent(ctx_)};
		if (!scene || !s.wanted)
			return false;
		s.seen = {0, 0, (double)obs_source_get_width(scene), (double)obs_source_get_height(scene)};
		s.crops = {-1e7, -1e7, 1e7, 1e7};
		if (s.seen.empty() || !visit_source(s, scene))
			return false;
		r = s.rect, crops = s.crops_rect;
		return true;
	}

	// Reads when this transition replaces scene A by B. Anything unknown, a stinger
	// timed in frames or with a track matte included, counts as changing halfway.
	void read_switch_point(obs_source_t *tr)
	{
		const std::string id = obs_source_get_id(tr);
		obs_data_t *s = obs_source_get_settings(tr);
		switch_at_ = 0.5f, switch_ms_ = 0, first_t_ = 0;
		if (id == "fade_to_color_transition")
			switch_at_ = obs_data_get_int(s, "switch_point") / 100.0f;
		else if (id == "obs_stinger_transition" && !obs_data_get_bool(s, "track_matte_enabled") &&
			 obs_data_get_int(s, "tp_type") == 0)
			switch_ms_ = (double)obs_data_get_int(s, "transition_point"),
			switch_at_ = switch_ms_ > 0 ? 0.999f : 0.001f; // the limits it is clamped to
		obs_data_release(s);
	}

	// t: progress of the transition, 0..1. Its length is not public, so elapsed
	// time comes from how fast t grows.
	bool past_switch_point(float t)
	{
		if (t >= switch_at_)
			return true;
		const uint64_t now = obs_get_video_frame_time();
		if (first_t_ <= 0)
			first_t_ = t, first_time_ = now;
		return switch_ms_ > 0 && t > first_t_ &&
		       (now - first_time_) / 1e6 * t / (t - first_t_) >= switch_ms_;
	}

	// Keeps rect_ up to date. Off the air, the last one stays. Returns whether it
	// changed because of a cut.
	bool check_scene(bool reappearing)
	{
		// These pointers are only compared after their release.
		obs_source_t *from = obs_get_output_source(0), *to = nullptr;
		bool late = false, cut = false;
		if (from && obs_source_get_type(from) == OBS_SOURCE_TYPE_TRANSITION) {
			obs_source_t *tr = from;
			to = obs_transition_get_source(tr, OBS_TRANSITION_SOURCE_B); // first: when done, B becomes A
			from = obs_transition_get_source(tr, OBS_TRANSITION_SOURCE_A);
			if (to) {
				const float t = obs_transition_get_time(tr);
				if (from != from_ || to != to_ || t < last_t_)
					read_switch_point(tr);
				last_t_ = t;
				late = past_switch_point(t);
			}
			obs_source_release(tr);
		}
		if (reappearing)
			supplier_ = nullptr;
		if (reappearing || from != from_ || to != to_ || late != late_) {
			from_ = from, to_ = to, late_ = late;
			// A scene never drawn before gets its final transforms in its first frame.
			rechecks_ = 3;
		}
		if (rechecks_ > 0 || clock_ >= next_scene_check_) {
			next_scene_check_ = clock_ + 0.1;
			obs_source_t *const main = late ? to : from, *const other = late ? from : to;
			const int w = std::max(1, (int)width()), h = std::max(1, (int)height());
			Rect01 r, crops;
			obs_source_t *const scene = visible_rect(main, r, crops)    ? main
						    : visible_rect(other, r, crops) ? other
										    : nullptr;
			if (scene)
				direct_ = scene == obs_filter_get_parent(ctx_);
			if (bypass()) {
				// Keep the framing of the scene that uses this one.
				rechecks_ = std::max(0, rechecks_ - 1);
				obs_source_release(from);
				obs_source_release(to);
				return false;
			}
			if (scene != supplier_)
				cut_ = true, rechecks_ = std::max(rechecks_, 1);
			supplier_ = scene;
			if (scene) {
				// After a cut the camera may still be sliding in: what the canvas
				// hides counts only from the next rest on.
				if (cut_ && !r.same(rect_, w, h))
					r = crops;
				// Wait for items being dragged or animated to come to rest.
				const bool steady = r.same(candidate_, w, h);
				if ((steady || (cut_ && rechecks_ > 0)) && !r.same(rect_, w, h)) {
					rect_ = r;
					cut = cut_;
				}
				if (steady && !rechecks_)
					cut_ = false;
				candidate_ = r;
			}
			rechecks_ = std::max(0, rechecks_ - 1);
		}
		obs_source_release(from);
		obs_source_release(to);
		return cut;
	}

	obs_source_t *ctx_;

	// graphics thread
	gs_effect_t *effect_ = nullptr;
	gs_eparam_t *mul_ = nullptr, *add_ = nullptr, *tap_ = nullptr, *multiplier_ = nullptr;
	gs_texrender_t *small_ = nullptr;
	gs_stagesurf_t *stage_ = nullptr;
	int stage_age_ = 0, sw_ = 0, sh_ = 0, w_ = 0, h_ = 0, generation_ = 0;
	bool rendered_ = false, fine_ = false, said_found_ = false, said_missing_ = false;
	float best_score_ = 0;
	double clock_ = 0, half_frame_ = 0, next_scene_check_ = 0, last_face_ = 0, map_worst_ms_ = 0;
	ft::FramingController camera_;
	ft::Crop crop_;
	Settings settings_;
	obs_source_t *from_ = nullptr, *to_ = nullptr, *supplier_ = nullptr; // scenes; never dereferenced
	bool late_ = false, cut_ = false, direct_ = false;
	int rechecks_ = 0;
	float switch_at_ = 0.5f, first_t_ = 0, last_t_ = 0; // progress of the transition
	double switch_ms_ = 0;                              // since its start; 0: go by switch_at_
	uint64_t first_time_ = 0;
	Rect01 rect_, candidate_;

	std::mutex settings_mutex_;
	Settings pending_;
	std::atomic<bool> dirty_{false};

	// One job at a time; state_ says which thread owns these fields.
	std::atomic<State> state_{State::Idle};
	std::vector<uint8_t> bgra_;
	int job_w_ = 0, job_h_ = 0, job_generation_ = 0, n_faces_ = 0;
	float job_scale_x_ = 1, job_scale_y_ = 1;
	double job_time_ = -1;
	ft::Face faces_[kMaxFaces];

	std::mutex mutex_;
	std::condition_variable wake_;
	std::thread worker_;
	bool quit_ = false;
	std::atomic<bool> failed_{false};
	std::atomic<Status> status_{Status::Hidden};
	int stat_n_ = 0;
	double stat_ms_ = 0, cpu_ms_ = 0;
};

FaceFilter *self(void *data)
{
	return static_cast<FaceFilter *>(data);
}

void show_status(obs_properties_t *p, void *data)
{
	static const char *const text[] = {"Status.Hidden", "Status.Searching", "Status.Following", "Status.Failed",
					    "Status.Direct"};
	obs_property_set_long_description(obs_properties_get(p, "status"),
					  obs_module_text(text[(int)self(data)->status()]));
}

obs_properties_t *get_properties(void *data)
{
	obs_properties_t *p = obs_properties_create();
	if (data) {
		obs_properties_add_text(p, "status", obs_module_text("Status"), OBS_TEXT_INFO);
		show_status(p, data);
		obs_property_t *b = obs_properties_add_button2(
			p, "refresh", obs_module_text("Refresh"),
			[](obs_properties_t *ps, obs_property_t *, void *d) {
				if (d)
					show_status(ps, d);
				return true;
			},
			nullptr);
		obs_property_set_long_description(b, obs_module_text("Refresh.Tip"));
	}
	auto tip = [](obs_property_t *x, const char *text) {
		obs_property_set_long_description(x, obs_module_text((std::string(text) + ".Tip").c_str()));
	};
	auto slider = [p, tip](const char *id, const char *text, double lo, double hi, double step, const char *suffix) {
		obs_property_t *x = obs_properties_add_float_slider(p, id, obs_module_text(text), lo, hi, step);
		obs_property_float_set_suffix(x, suffix);
		tip(x, text);
	};
	slider("face_size", "FaceSize", 15, 60, 1, " %");
	slider("max_zoom", "MaxZoom", 1, 4, 0.1, "x");
	slider("pos_y", "PosY", 25, 60, 1, " %");
	slider("smoothness", "Smoothness", 0, 100, 1, " %");
	slider("sensitivity", "Sensitivity", 0, 100, 1, " %");
	obs_property_t *lost = obs_properties_add_list(p, "lost_action", obs_module_text("Lost"), OBS_COMBO_TYPE_LIST,
						       OBS_COMBO_FORMAT_INT);
	tip(lost, "Lost");
	obs_property_list_add_int(lost, obs_module_text("Lost.Wide"), 0);
	obs_property_list_add_int(lost, obs_module_text("Lost.Hold"), 1);
	obs_property_set_modified_callback(lost, [](obs_properties_t *ps, obs_property_t *, obs_data_t *s) {
		obs_property_set_visible(obs_properties_get(ps, "lost_delay"), obs_data_get_int(s, "lost_action") == 0);
		return true;
	});
	slider("lost_delay", "LostDelay", 2, 30, 1, " s");
	tip(obs_properties_add_bool(p, "use_scene_crop", obs_module_text("UseSceneCrop")), "UseSceneCrop");
	// Only scenes can be on the air by themselves.
	if (data && obs_scene_from_source(obs_filter_get_parent(self(data)->context())))
		tip(obs_properties_add_bool(p, "only_nested", obs_module_text("OnlyNested")), "OnlyNested");
	return p;
}

void get_defaults(obs_data_t *s)
{
	obs_data_set_default_double(s, "face_size", 35);
	obs_data_set_default_double(s, "max_zoom", 2);
	obs_data_set_default_double(s, "pos_y", 42);
	obs_data_set_default_double(s, "smoothness", 50);
	obs_data_set_default_double(s, "sensitivity", 50);
	obs_data_set_default_int(s, "lost_action", 0);
	obs_data_set_default_double(s, "lost_delay", 5);
	obs_data_set_default_bool(s, "use_scene_crop", true);
	obs_data_set_default_bool(s, "only_nested", true);
}

gs_color_space get_color_space(void *data, size_t count, const gs_color_space *preferred)
{
	const gs_color_space potential[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
	const gs_color_space source = obs_source_get_color_space(obs_filter_get_target(self(data)->context()),
								 OBS_COUNTOF(potential), potential);
	gs_color_space space = source;
	for (size_t i = 0; i < count; i++) {
		space = preferred[i];
		if (space == source)
			break;
	}
	return space;
}

} // namespace

void register_face_framing_filter()
{
	static obs_source_info info = {};
	info.id = "face_framing_filter";
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;
	info.get_name = [](void *) { return obs_module_text("FaceFraming"); };
	info.create = [](obs_data_t *settings, obs_source_t *ctx) -> void * {
		try {
			auto *f = new FaceFilter(ctx);
			f->update(settings);
			return f;
		} catch (const std::exception &e) {
			blog(LOG_ERROR, "[face-framing] create failed: %s", e.what());
			return nullptr;
		}
	};
	info.destroy = [](void *d) { delete self(d); };
	info.update = [](void *d, obs_data_t *s) { self(d)->update(s); };
	info.get_defaults = get_defaults;
	info.get_properties = get_properties;
	info.video_tick = [](void *d, float t) { self(d)->tick(t); };
	info.video_render = [](void *d, gs_effect_t *) { self(d)->render(); };
	info.get_width = [](void *d) { return self(d)->width(); };
	info.get_height = [](void *d) { return self(d)->height(); };
	info.video_get_color_space = get_color_space;
	// Newer fields are unused, and OBS before 32.2 rejects the larger struct.
	obs_register_source_s(&info, offsetof(obs_source_info, filter_add));
}
