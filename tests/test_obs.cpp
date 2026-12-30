// End-to-end: runs the plugin inside a real libobs with a fake webcam.
// usage: test_obs <OBS root> <plugin library> <plugin data dir> <face.jpg; .bmp outside Windows> <part>
// OBS root: the folder with bin on Windows, /usr on Linux, OBS.app/Contents on macOS.
// Parts are independent and may run in parallel, except perf and rate*, which need an idle PC:
//   track       follows, stops at the edge, distant face, add/remove cycles
//   scene       item crop, face gone
//   nested      filter on a scene that is cropped inside another one (nested0: without the filter)
//   direct      cuts to and from the scene that has the filter
//   above       filter on the camera, crop applied above the scene that holds it
//   switch      cuts between scenes, camera off the air meanwhile
//   transition  each scene keeps its own framing up to the midpoint
//   points      the same with OBS's own fade to colour and stinger, which switch elsewhere
//   same        cuts between nearly equal crops do not move the camera
//   slide       a camera that slides in after a cut
//   bounds      bounding boxes that crop, with alignment and flip
//   canvas      items partly off the canvas: moved, animated, rotated, in a group
//   rate30, rate60  detections per second
//   perf        CPU and render time
//   none        no plugin instance, for the leak baseline
// The fake camera shows a face over a gradient whose red and green encode x and
// y, so the output's corners tell exactly which part of the camera is shown.
#include <obs-module.h>
#include <util/platform.h>
#ifdef __linux__
#include <X11/Xlib.h>
#include <obs-nix-platform.h>
#endif
#ifndef _WIN32
#include <sys/resource.h>
#endif

#include "image.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

static const int W = 1920, H = 1080;
static std::atomic<double> face_x{960}, face_y{540}, face_h{230};
static std::atomic<bool> face_on{true}, stop{false};
static int failures;
static const long kBaseline = 2; // left over by OBS itself, see part none
static bool starting; // show the full log only while start-up is failing
static obs_source_t *src, *filter; // the camera and the filter under test
static obs_sceneitem_t *item;      // the camera in the first scene
static double detections, detect_seconds; // from the statistics the plugin logs at the end

struct Shot {
	std::vector<uint8_t> px;
	std::mutex m;
	bool want = false, ready = false;
	bool raw = false;                    // the camera by itself instead of the program
	obs_source_t *transition = nullptr;  // if set, t is its progress in that frame
	float t = 0;
	gs_texrender_t *tr = nullptr;
	gs_stagesurf_t *st = nullptr;
} shot;

static void on_rendered(void *)
{
	std::lock_guard<std::mutex> l(shot.m);
	if (!shot.want)
		return;
	if (!shot.tr) {
		shot.tr = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
		shot.st = gs_stagesurface_create(W, H, GS_BGRA);
	}
	gs_texrender_reset(shot.tr);
	if (!gs_texrender_begin(shot.tr, W, H))
		return;
	vec4 clear;
	vec4_zero(&clear);
	gs_clear(GS_CLEAR_COLOR, &clear, 0, 0);
	gs_ortho(0, (float)W, 0, (float)H, -100, 100);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	if (shot.raw)
		obs_source_video_render(src);
	else
		obs_render_main_texture();
	shot.t = shot.transition ? obs_transition_get_time(shot.transition) : 0;
	gs_blend_state_pop();
	gs_texrender_end(shot.tr);
	gs_stage_texture(shot.st, gs_texrender_get_texture(shot.tr));
	uint8_t *d;
	uint32_t pitch;
	if (gs_stagesurface_map(shot.st, &d, &pitch)) {
		shot.px.resize((size_t)W * H * 4);
		for (int y = 0; y < H; y++)
			memcpy(&shot.px[(size_t)y * W * 4], d + (size_t)y * pitch, (size_t)W * 4);
		gs_stagesurface_unmap(shot.st);
		shot.want = false, shot.ready = true;
	}
}

static void grab()
{
	{
		std::lock_guard<std::mutex> l(shot.m);
		shot.want = true, shot.ready = false;
	}
	for (int i = 0; i < 200; i++) {
		os_sleep_ms(10);
		std::lock_guard<std::mutex> l(shot.m);
		if (shot.ready)
			return;
	}
	printf("FAIL no frame rendered\n");
	exit(1);
}

static void save_bmp(const char *name)
{
	const uint32_t fields[] = {54 + (uint32_t)shot.px.size(), 0, 54, 40, (uint32_t)W, (uint32_t)-H, 1 | 32 << 16, 0, 0, 0, 0, 0, 0};
	if (FILE *f = fopen(name, "wb")) {
		fwrite("BM", 2, 1, f), fwrite(fields, sizeof fields, 1, f);
		fwrite(shot.px.data(), 1, shot.px.size(), f);
		fclose(f);
	}
}

struct View {
	double x0, y0, x1, y1;
	double fx() const { return (face_x - x0) / (x1 - x0); }
	double fy() const { return (face_y - y0) / (y1 - y0); }
};

// Part of the camera seen inside the output rectangle [l,r) x [t,b).
static View view(int l = 0, int t = 0, int r = W, int b = H)
{
	auto at = [](int x, int y, int c) { return shot.px[((size_t)y * W + x) * 4 + c] / 255.0; };
	const int m = 6;
	const double xa = at(l + m, b - 1 - m, 2) * W, xb = at(r - 1 - m, b - 1 - m, 2) * W;
	const double ya = at(l + m, t + m, 1) * H, yb = at(l + m, b - 1 - m, 1) * H;
	const double kx = (xb - xa) / (r - l - 1 - 2 * m), ky = (yb - ya) / (b - t - 1 - 2 * m);
	return {xa - m * kx, ya - m * ky, xb + m * kx, yb + m * ky};
}

static void check(bool ok, const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	printf(ok ? "ok   " : "FAIL ");
	vprintf(fmt, a);
	printf("\n");
	fflush(stdout);
	va_end(a);
	failures += !ok;
}

static double cpu_ms()
{
#ifdef _WIN32
	FILETIME c, e, k, u;
	GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
	return ((((uint64_t)k.dwHighDateTime + u.dwHighDateTime) << 32) + (uint64_t)k.dwLowDateTime + u.dwLowDateTime) / 1e4;
#else
	rusage u;
	getrusage(RUSAGE_SELF, &u);
	return (u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1e3 + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e3;
#endif
}

static double measure(double seconds, double *frame_ms)
{
	const double c0 = cpu_ms();
	const uint64_t t0 = os_gettime_ns();
	double sum = 0;
	int n = 0;
	while ((os_gettime_ns() - t0) / 1e9 < seconds) {
		os_sleep_ms(100);
		sum += obs_get_average_frame_time_ns() / 1e6, n++;
	}
	*frame_ms = sum / n;
	return (cpu_ms() - c0) / ((os_gettime_ns() - t0) / 1e6) * 100;
}

static void camera(obs_source_t *src, const Image *img)
{
	std::vector<uint8_t> bg((size_t)W * H * 4), px;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			uint8_t *p = &bg[((size_t)y * W + x) * 4];
			p[0] = 128, p[1] = (uint8_t)std::lround(y * 255.0 / H), p[2] = (uint8_t)std::lround(x * 255.0 / W), p[3] = 255;
		}
	uint64_t next = os_gettime_ns();
	while (!stop) {
		px = bg;
		const double s = face_h / 150;
		if (face_on)
			img->paste(px.data(), W, H, face_x - 125 * s, face_y - 130 * s, s);
		obs_source_frame f = {};
		f.data[0] = px.data(), f.linesize[0] = W * 4;
		f.width = W, f.height = H, f.format = VIDEO_FORMAT_BGRX, f.full_range = true;
		f.timestamp = os_gettime_ns();
		obs_source_output_video(src, &f);
		next += 33333333;
		os_sleepto_ns(next);
	}
}

static obs_source_t *add_filter(obs_source_t *to, std::initializer_list<std::pair<const char *, double>> values = {})
{
	obs_data_t *s = obs_data_create();
	for (auto &v : values)
		obs_data_set_double(s, v.first, v.second);
	obs_source_t *f = obs_source_create("face_framing_filter", "f", s, nullptr);
	obs_data_release(s);
	// OBS returns a placeholder for unknown ids, so look at the type itself.
	check(obs_source_get_display_name("face_framing_filter") != nullptr && obs_obj_get_data(f), "filter is created");
	if (failures)
		exit(1);
	obs_source_filter_add(to, f);
	return f;
}

static void drop_filter(obs_source_t *from)
{
	obs_source_filter_remove(from, filter);
	obs_source_release(filter);
	filter = nullptr;
}

// The main canvas keeps a reference to every scene that is not removed.
static void drop_scene(obs_scene_t *s)
{
	obs_source_remove(obs_scene_get_source(s));
	obs_scene_release(s);
}

static void place(double x, double y, double h)
{
	face_x = x, face_y = y, face_h = h;
}

static View shoot(int ms, int l = 0, int t = 0, int r = W, int b = H)
{
	os_sleep_ms(ms);
	grab();
	return view(l, t, r, b);
}

static void set_crop(obs_sceneitem_t *it, int left, int top, int right, int bottom)
{
	const obs_sceneitem_crop c = {left, top, right, bottom};
	obs_sceneitem_set_crop(it, &c);
}

static void set_pos(obs_sceneitem_t *it, double x, double y)
{
	vec2 p;
	vec2_set(&p, (float)x, (float)y);
	obs_sceneitem_set_pos(it, &p);
}

static void draw_camera(void *, uint32_t, uint32_t)
{
	obs_source_video_render(src);
}

// Opens the properties like the filter window does, then presses the refresh button.
static void check_status(const char *wanted)
{
	obs_properties_t *p = obs_source_properties(filter);
	obs_property_t *status = obs_properties_get(p, "status"), *q = obs_properties_first(p);
	const std::string opened = obs_property_long_description(status);
	obs_property_set_long_description(status, "");
	obs_property_button_clicked(obs_properties_get(p, "refresh"), filter);
	const char *again = obs_property_long_description(status);
	int bare = 0;
	do {
		const char *tip = obs_property_long_description(q);
		bare += !tip || !*tip || strstr(tip, ".Tip");
	} while (obs_property_next(&q));
	check(opened == wanted && again && opened == again && !bare, "status: %s; %d options without a tooltip",
	      opened.c_str(), bare);
	obs_properties_destroy(p);
}

static void test_basics()
{
	place(700, 480, 230);
	View w = shoot(4500);
	save_bmp("shot_center.bmp");
	check(std::fabs(w.fx() - 0.5) < 0.08 && std::fabs(w.fy() - 0.42) < 0.10, "face framed at (%.2f, %.2f), zoom %.2fx",
	      w.fx(), w.fy(), W / (w.x1 - w.x0));
	check(W / (w.x1 - w.x0) > 1.3, "zoomed in");
	check(obs_source_get_width(src) == (uint32_t)W && obs_source_get_height(src) == (uint32_t)H, "output size unchanged");
}

static void test_track()
{
	test_basics();
	const double p0 = view().x0;
	double drift = 0;
	for (int i = 0; i < 20; i++)
		drift = std::max(drift, std::fabs(shoot(100).x0 - p0));
	check(drift < 8, "still face, still camera: %.1f px (gradient step is 7.5)", drift);

	place(1250, 620, 230); // jump: accepted once the old place has been empty for a while
	View w = shoot(3500);
	check(std::fabs(w.fx() - 0.5) < 0.08, "follows the face to the right: x=%.2f", w.fx());

	place(1820, 200, 230);
	w = shoot(3500);
	check(w.x1 > W - 25 && w.x1 < W + 25 && w.y0 < 25, "stops at the source edge: right=%.0f top=%.0f", w.x1, w.y0);

	place(800, 500, 120); // someone far from the camera
	w = shoot(6000);
	check(std::fabs(w.fx() - 0.5) < 0.1 && w.x1 - w.x0 < W * 0.6, "distant face (120 px): x=%.2f zoom %.2fx", w.fx(),
	      W / (w.x1 - w.x0));

	int made = 0; // rapid create/destroy while running
	for (int i = 0; i < 30; i++) {
		obs_source_t *f = obs_source_create("face_framing_filter", "g", nullptr, nullptr);
		made += obs_obj_get_data(f) != nullptr;
		obs_source_filter_add(src, f);
		os_sleep_ms(i * 7 % 60);
		obs_source_filter_remove(src, f);
		obs_source_release(f);
	}
	w = shoot(100);
	check(made == 30 && std::fabs(w.fx() - 0.5) < 0.1, "30 add/remove cycles, framing intact: x=%.2f", w.fx());
}

static void test_scene()
{
	test_basics();
	// Alt-crop in the scene: only the left 40 % of the output is visible.
	set_crop(item, 0, 0, (int)(W * 0.6), 0);
	place(900, 540, 230);
	View w = shoot(5000, 0, 0, (int)(W * 0.4), H);
	save_bmp("shot_scene_crop.bmp");
	check(std::fabs(w.fx() - 0.5) < 0.05, "centred in the visible part of a cropped item: x=%.2f", w.fx());
	set_crop(item, 0, 0, 0, 0);
	check_status("Following a face");

	face_on = false;
	w = shoot(9000);
	check(w.x1 - w.x0 > W * 0.99, "full frame after the face is gone: width %.0f", w.x1 - w.x0);
	check_status("Looking for a face");
	obs_sceneitem_set_visible(item, false);
	os_sleep_ms(200);
	check_status("The filter's image is not being shown right now");
	obs_sceneitem_set_visible(item, true);
}

// The filter sits on a scene that is itself cropped inside another scene.
static void test_nested(obs_scene_t *scene, bool with_filter)
{
	obs_source_t *inner = obs_scene_get_source(scene);
	if (with_filter)
		filter = add_filter(inner, {{"face_size", 52}, {"sensitivity", 75}, {"smoothness", 37}, {"pos_y", 35}});
	obs_scene_t *outer = obs_scene_create("outer");
	obs_sceneitem_t *it = obs_scene_add(outer, inner);
	obs_set_output_source(0, obs_scene_get_source(outer));
	for (double x : {700.0, 1200.0, 1500.0}) {
		const bool big = x == 1500; // leaves no room to zoom, only to slide past the source's edge
		place(x, 520, big ? 420 : 230);
		set_crop(it, 566, 56, 642, 205);
		os_sleep_ms(5500);
		grab();
		save_bmp(big ? "nested_c.bmp" : x < 1000 ? "nested_a.bmp" : "nested_b.bmp");
		set_crop(it, 0, 0, 0, 0); // uncover the corners just for the measurement
		const int r = big ? 1300 : W, b = big ? 880 : H; // the rest is past the edge
		const View q = shoot(60, 0, 0, r, b);
		const double fx = q.fx() * r / W, fy = q.fy() * b / H;
		if (with_filter)
			check(std::fabs(fx - 0.48) < 0.05 && std::fabs(fy - 0.317) < 0.05,
			      "nested scene, face at %.0f: (%.2f, %.2f), wanted (0.48, 0.32), zoom %.2fx", x, fx, fy,
			      r / (q.x1 - q.x0));
	}
	obs_set_output_source(0, nullptr);
	if (filter)
		drop_filter(inner);
	drop_scene(outer);
}

// The scene with the filter is cropped inside another one, and also goes on the air
// by itself: the original image then, or framed if the option is off.
static void test_direct(obs_scene_t *scene)
{
	obs_source_t *inner = obs_scene_get_source(scene);
	filter = add_filter(inner, {{"face_size", 52}, {"sensitivity", 75}, {"smoothness", 37}, {"pos_y", 35}});
	obs_scene_t *outer = obs_scene_create("outer");
	obs_sceneitem_t *it = obs_scene_add(outer, inner);
	const int cut_w = (int)(W * 0.65); // wide enough to keep the face off the measured corners
	set_crop(it, 0, 0, W - cut_w, 0);
	obs_source_t *const used = obs_scene_get_source(outer);

	for (bool only_nested : {true, false}) {
		obs_data_t *s = obs_data_create();
		obs_data_set_bool(s, "only_nested", only_nested);
		obs_source_update(filter, s);
		obs_data_release(s);
		const double wx = only_nested ? 700 / (double)W : 0.5, wy = only_nested ? 560 / (double)H : 0.35;
		place(700, 560, 230);
		obs_set_output_source(0, used);
		os_sleep_ms(4000);
		double by_itself = 0, nested = 0;
		for (int i = 0; i < 6; i++) {
			obs_set_output_source(0, inner);
			for (int j = 0; j < 12; j++) {
				const View w = shoot(5);
				by_itself = std::max({by_itself, std::fabs(w.fx() - wx), std::fabs(w.fy() - wy)});
			}
			obs_set_output_source(0, used);
			for (int j = 0; j < 12; j++)
				nested = std::max(nested, std::fabs(shoot(5, 0, 0, cut_w).fx() - 0.5));
			if (!i && only_nested)
				save_bmp("shot_direct.bmp");
		}
		check(by_itself < 0.05, "option %s, by itself %s: off by at most %.2f", only_nested ? "on" : "off",
		      only_nested ? "it shows the original" : "it is framed too", by_itself);
		check(nested < 0.05, "inside the other scene it is always framed: off by at most %.2f", nested);

		obs_set_output_source(0, inner);
		os_sleep_ms(300);
		check_status(only_nested ? "Scene opened by itself: showing the original image" : "Following a face");
		place(1100, 560, 230); // moved meanwhile
		View w = shoot(4000);
		if (only_nested)
			check(w.x0 < 25 && w.x1 > W - 25, "the original image stays still: %.0f to %.0f", w.x0, w.x1);
		obs_set_output_source(0, used);
		w = shoot(0, 0, 0, cut_w);
		check(std::fabs(w.fx() - 0.5) < 0.05, "back in the other scene after moving: x=%.2f in the first frame", w.fx());
	}
	obs_set_output_source(0, nullptr);
	drop_filter(inner);
	drop_scene(outer);
}

static void test_above(obs_scene_t *scene)
{
	obs_scene_t *outer = obs_scene_create("outer");
	obs_sceneitem_t *it = obs_scene_add(outer, obs_scene_get_source(scene));
	set_crop(it, 0, 0, (int)(W * 0.6), 0);
	obs_set_output_source(0, obs_scene_get_source(outer));
	place(900, 540, 230);
	View w = shoot(5000, 0, 0, (int)(W * 0.4), H);
	check(std::fabs(w.fx() - 0.5) < 0.05, "crop on the nesting scene: x=%.2f of the visible width", w.fx());

	set_crop(item, W / 4, 0, 0, 0); // both levels: camera cropped too, then shifted
	w = shoot(5000, 0, 0, (int)(W * 0.4), H);
	check(std::fabs(w.fx() - 0.5) < 0.05, "crops on both levels: x=%.2f of the visible width", w.fx());
	set_crop(item, 0, 0, 0, 0);
	obs_set_output_source(0, nullptr);
	drop_scene(outer);
}

// Scene A shows the whole camera, B only the left 40 %, C has no camera.
static void test_switch(obs_scene_t *scene)
{
	const int cut_w = (int)(W * 0.4);
	obs_scene_t *b = obs_scene_create("b"), *c = obs_scene_create("c");
	set_crop(obs_scene_add(b, src), 0, 0, W - cut_w, 0);
	obs_source_t *const sa = obs_scene_get_source(scene), *const sb = obs_scene_get_source(b);
	place(900, 540, 230);
	View w = shoot(5000);
	check(std::fabs(w.fx() - 0.5) < 0.05, "scene A: x=%.2f", w.fx());
	double worst = 0, later = 0;
	for (int i = 0; i < 24; i++) {
		obs_set_output_source(0, i % 2 ? sa : sb);
		const int r = i % 2 ? W : cut_w;
		const double first = std::fabs(shoot(0, 0, 0, r).fx() - 0.5);
		if (first > 0.05)
			printf("info cut %d to %s: first frame off by %.2f\n", i, i % 2 ? "A" : "B", first);
		worst += first > 0.05;
		later = std::max(later, std::fabs(shoot(40, 0, 0, r).fx() - 0.5));
		os_sleep_ms(150 + i * 7);
	}
	// OBS may change the scene between tick and render of the same frame.
	check(worst <= 3 && later < 0.05, "24 cuts: %.0f wrong first frames, then at most %.2f off", worst, later);

	for (bool drawn : {false, true}) {
		obs_set_output_source(0, sb);
		os_sleep_ms(3000);
		if (drawn) // e.g. in a projector
			obs_add_main_render_callback(draw_camera, nullptr);
		obs_set_output_source(0, obs_scene_get_source(c));
		os_sleep_ms(2500);
		obs_set_output_source(0, sb);
		obs_remove_main_render_callback(draw_camera, nullptr);
		w = shoot(0, 0, 0, cut_w);
		check(std::fabs(w.fx() - 0.5) < 0.05, "back on the air, camera %s meanwhile: x=%.2f in the first frame",
		      drawn ? "drawn elsewhere" : "hidden", w.fx());
	}
	set_crop(item, 0, 0, 0, 0);
	obs_set_output_source(0, nullptr);
	drop_scene(b), drop_scene(c);
}

// Shows A until the midpoint, then B, so that each can be measured by itself.
static void draw_transition(void *, gs_texture_t *a, gs_texture_t *b, float t, uint32_t cx, uint32_t cy)
{
	gs_effect_t *e = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_texture_t *tex = t < 0.5f ? a : b;
	gs_effect_set_texture(gs_effect_get_param_by_name(e, "image"), tex);
	while (gs_effect_loop(e, "Draw"))
		gs_draw_sprite(tex, 0, cx, cy);
}

static void test_transition(obs_scene_t *scene)
{
	static obs_source_info ti = {};
	ti.id = "test_transition", ti.type = OBS_SOURCE_TYPE_TRANSITION;
	ti.get_name = [](void *) { return "t"; };
	ti.create = [](obs_data_t *, obs_source_t *s) -> void * { return s; };
	ti.destroy = [](void *) {};
	ti.video_render = [](void *d, gs_effect_t *) { obs_transition_video_render((obs_source_t *)d, draw_transition); };
	// Without this the audio half of the transition would never end.
	ti.audio_render = [](void *d, uint64_t *ts, obs_source_audio_mix *mix, uint32_t mixers, size_t channels, size_t rate) {
		return obs_transition_audio_render((obs_source_t *)d, ts, mix, mixers, channels, rate,
						   [](void *, float t) { return 1 - t; }, [](void *, float t) { return t; });
	};
	obs_register_source_s(&ti, offsetof(obs_source_info, filter_add));

	const int cut_w = (int)(W * 0.4);
	obs_source_t *tr = obs_source_create("test_transition", "t", nullptr, nullptr);
	obs_transition_set_size(tr, W, H);
	obs_scene_t *b = obs_scene_create("b"), *c = obs_scene_create("c");
	set_crop(obs_scene_add(b, src), 0, 0, W - cut_w, 0);
	obs_transition_set(tr, obs_scene_get_source(scene));
	obs_set_output_source(0, tr);
	place(900, 540, 230);
	os_sleep_ms(5000);

	struct { obs_scene_t *to; const char *name; int before, after; } steps[] = {
		{b, "A to B", W, cut_w}, {scene, "B to A", cut_w, W}, {b, "A to B again", W, cut_w},
		{c, "B to C, without camera", cut_w, 0}, {b, "C to B", 0, cut_w}};
	for (auto &s : steps) {
		obs_transition_start(tr, OBS_TRANSITION_MODE_AUTO, 1200, obs_scene_get_source(s.to));
		double worst[2] = {};
		int n[2] = {};
		for (;;) {
			const float t0 = obs_transition_get_time(tr);
			grab();
			const float t1 = obs_transition_get_time(tr);
			const int half = t0 >= 0.52f; // skip the frame of the midpoint itself
			const int r = half ? s.after : s.before;
			if (r && (half || t1 < 0.48f)) {
				worst[half] = std::max(worst[half], std::fabs(view(0, 0, r).fx() - 0.5));
				n[half]++;
			}
			if (t0 >= 1)
				break;
		}
		check(worst[0] < 0.05 && worst[1] < 0.05 && n[0] + n[1] > 5,
		      "%s: off by %.2f in %d frames before the midpoint, %.2f in %d after", s.name, worst[0], n[0], worst[1], n[1]);
		os_sleep_ms(500);
	}
	obs_set_output_source(0, nullptr);
	obs_transition_clear(tr);
	obs_source_release(tr);
	drop_scene(b), drop_scene(c);
}

// Loads OBS's own transitions, with a fake media source as the stinger's video.
static void test_points(obs_scene_t *scene, const std::string &root)
{
	static const int media_ms = 1750; // OBS adds 250
	static obs_source_info media = {};
	media.id = "ffmpeg_source", media.type = OBS_SOURCE_TYPE_INPUT, media.output_flags = OBS_SOURCE_VIDEO;
	media.get_name = [](void *) { return "media"; };
	media.create = [](obs_data_t *, obs_source_t *s) -> void * {
		proc_handler_t *ph = obs_source_get_proc_handler(s);
		proc_handler_add(ph, "void get_duration(out int duration)",
				 [](void *, calldata_t *cd) { calldata_set_int(cd, "duration", media_ms * 1000000LL); }, nullptr);
		proc_handler_add(ph, "void get_nb_frames(out int num_frames)",
				 [](void *, calldata_t *cd) { calldata_set_int(cd, "num_frames", 100); }, nullptr);
		return s;
	};
	media.destroy = [](void *) {};
	media.get_width = media.get_height = [](void *) -> uint32_t { return 0; };
	media.video_render = [](void *, gs_effect_t *) {};
	obs_register_source_s(&media, offsetof(obs_source_info, filter_add));
	obs_module_t *mod = nullptr;
#if defined(_WIN32)
	std::string dir = root + "/obs-plugins/64bit", data = root + "/data/obs-plugins/obs-transitions";
	if (os_file_exists((root + "/core/obs-transitions/obs-transitions.dll").c_str())) // OBS 33
		dir = root + "/core/obs-transitions", data = dir + "/data";
	const std::string lib = dir + "/obs-transitions.dll";
#elif defined(__APPLE__)
	const std::string dir = root + "/PlugIns/obs-transitions.plugin/Contents", data = dir + "/Resources";
	const std::string lib = dir + "/MacOS/obs-transitions";
#else
	const std::string lib = root + "/lib/x86_64-linux-gnu/obs-plugins/obs-transitions.so";
	const std::string data = root + "/share/obs/obs-plugins/obs-transitions";
#endif
	const int rc = obs_open_module(&mod, lib.c_str(), data.c_str());
	check(rc == MODULE_SUCCESS && obs_init_module(mod), "OBS's transitions load (code %d)", rc);
	if (failures)
		return;

	const int cut_w = (int)(W * 0.4);
	obs_scene_t *b = obs_scene_create("b");
	set_crop(obs_scene_add(b, src), 0, 0, W - cut_w, 0);
	place(900, 540, 230);
	const char *const fade = "fade_to_color_transition", *const stinger = "obs_stinger_transition";
	const struct { const char *id, *settings; double at; } cases[] = {
		{fade, "{}", 0.5},
		{fade, "{\"switch_point\": 20}", 0.2},
		{fade, "{\"switch_point\": 80}", 0.8},
		{stinger, "{\"path\": \"x\"}", 0.001},
		{stinger, "{\"path\": \"x\", \"transition_point\": 300}", 0.15},
		{stinger, "{\"path\": \"x\", \"transition_point\": 1500, \"tp_type\": 0}", 0.75},
		{stinger, "{\"path\": \"x\", \"transition_point\": 5000}", 0.999},
		{stinger, "{\"path\": \"x\", \"transition_point\": 50, \"tp_type\": 1}", 0.5}, // frame 50 of 100
	};
	for (auto &c : cases) {
		obs_data_t *s = obs_data_create_from_json(c.settings);
		obs_source_t *tr = obs_source_create(c.id, "t", s, nullptr);
		obs_data_release(s);
		check(tr && obs_obj_get_data(tr), "%s %s", c.id, c.settings);
		obs_transition_set_size(tr, W, H);
		obs_transition_set(tr, obs_scene_get_source(scene));
		obs_set_output_source(0, tr);
		os_sleep_ms(4000);
		shot.transition = tr;
		shot.raw = c.id == fade; // the program is tinted there
		obs_transition_start(tr, OBS_TRANSITION_MODE_AUTO, 2000, obs_scene_get_source(b));
		double worst = 0, first_b = 2;
		int n[2] = {};
		do {
			grab();
			// Scene B is black on the right.
			const bool in_b = shot.raw ? shot.t >= (float)c.at : shot.px[((size_t)H / 2 * W + W - 8) * 4] < 60;
			const double x = in_b ? view(0, 0, shot.raw ? W : cut_w).fx() / (shot.raw ? 0.4 : 1) : view().fx();
			worst = std::max(worst, std::fabs(x - 0.5));
			if (in_b)
				first_b = std::min(first_b, (double)shot.t);
			n[in_b]++;
		} while (shot.t < 1);
		check(worst < 0.05 && std::fabs(first_b - c.at) < 0.06 && n[0] + n[1] > 20,
		      "switch at %.3f: %d frames of A, %d of B, off by at most %.2f", first_b, n[0], n[1], worst);
		os_sleep_ms(300);
		shot.transition = nullptr, shot.raw = false;
		obs_set_output_source(0, nullptr);
		obs_transition_clear(tr);
		obs_source_release(tr);
	}
	drop_scene(b);
}

// The face rests a little off its ideal place, inside the dead zone.
static void test_same()
{
	obs_scene_t *scenes[3];
	const int right[] = {300, 303, 300};
	for (int i = 0; i < 3; i++) {
		scenes[i] = obs_scene_create(("s" + std::to_string(i)).c_str());
		set_crop(obs_scene_add(scenes[i], src), 300, 0, right[i], 0);
	}
	const int r = W - 610;
	obs_set_output_source(0, obs_scene_get_source(scenes[0]));
	place(960, 540, 230);
	os_sleep_ms(6000);
	for (int i = 0; i < 16; i++)
		face_x = face_x + 4.5, os_sleep_ms(60);
	View w = shoot(3500, 0, 0, r);
	const double before = w.fx();
	double hop = 0;
	for (int i : {1, 0, 2, 1, 2}) {
		obs_set_output_source(0, obs_scene_get_source(scenes[i]));
		for (int j = 0; j < 8; j++)
			hop = std::max(hop, std::fabs(shoot(20, 0, 0, r).fx() - before));
	}
	check(std::fabs(before - 0.5) > 0.03 && hop < 0.015, "cuts between nearly equal crops: x=%.3f, moved by at most %.3f",
	      before, hop);
	obs_set_output_source(0, nullptr);
	for (obs_scene_t *s : scenes)
		drop_scene(s);
}

static void test_slide(obs_scene_t *scene)
{
	obs_scene_t *b = obs_scene_create("b");
	obs_sceneitem_t *it = obs_scene_add(b, src);
	place(900, 540, 230);
	os_sleep_ms(5000);
	const struct { const char *name; int from, to, width; } cases[] = {
		{"slides in from outside", W, 0, W},
		{"slides in from halfway", 1200, 0, W},
		{"cropped, slides in from outside", W, 1000, 768},
		{"cropped, slides in from halfway", 1500, 1000, 768},
	};
	for (auto &c : cases) {
		obs_set_output_source(0, obs_scene_get_source(scene));
		os_sleep_ms(2500);
		set_crop(it, 0, 0, W - c.width, 0);
		set_pos(it, c.from, 0);
		obs_set_output_source(0, obs_scene_get_source(b));
		const uint64_t t0 = os_gettime_ns();
		for (double t = 0; t < 0.7; t = (os_gettime_ns() - t0) / 1e9)
			set_pos(it, c.to + (c.from - c.to) * (1 - t / 0.7), 0), os_sleep_ms(8);
		set_pos(it, c.to, 0);
		double off = 0;
		for (int i = 0; i < 25; i++)
			off = std::max(off, std::fabs(shoot(i ? 40 : 60, c.to, 0, c.to + c.width).fx() - 0.5));
		check(off < 0.05, "%s: at most %.2f off after landing", c.name, off);
	}

	// At rest half off the canvas: framed for the whole camera first, then a glide.
	obs_set_output_source(0, obs_scene_get_source(scene));
	os_sleep_ms(2500);
	set_crop(it, 0, 0, 0, 0);
	set_pos(it, -W / 2, 0);
	obs_set_output_source(0, obs_scene_get_source(b));
	double last = shoot(50, 0, 0, W / 2).x0, step = 0;
	for (int i = 0; i < 60; i++) {
		const double x = shoot(20, 0, 0, W / 2).x0;
		step = std::max(step, std::fabs(x - last)), last = x;
	}
	View w = shoot(1500, 0, 0, W / 2);
	check(std::fabs(w.fx() - 0.5) < 0.05 && step < 120, "half off the canvas: x=%.2f of what is left, steps of %.0f px at most",
	      w.fx(), step);
	// The next cut between two scenes that show the same half changes nothing.
	set_pos(item, -W / 2, 0);
	double hop = 0;
	for (int i = 0; i < 6; i++) {
		obs_set_output_source(0, obs_scene_get_source(i % 2 ? b : scene));
		for (int j = 0; j < 6; j++)
			hop = std::max(hop, std::fabs(shoot(20, 0, 0, W / 2).fx() - w.fx()));
	}
	check(hop < 0.03, "cuts between two of those: moved by at most %.3f", hop);
	set_pos(item, 0, 0);
	obs_set_output_source(0, nullptr);
	drop_scene(b);
}

static void test_bounds()
{
	const struct {
		obs_bounds_type type;
		const char *name;
		uint32_t align;
		int w, h;
		float scale_x;
	} cases[] = {
		{OBS_BOUNDS_SCALE_OUTER, "outer, left", OBS_ALIGN_LEFT | OBS_ALIGN_TOP, 480, 1080, 1},
		{OBS_BOUNDS_SCALE_OUTER, "outer, right, flipped", OBS_ALIGN_RIGHT | OBS_ALIGN_TOP, 480, 1080, -1},
		{OBS_BOUNDS_SCALE_TO_HEIGHT, "to height, centred", OBS_ALIGN_CENTER, 480, 1080, 1},
		{OBS_BOUNDS_SCALE_TO_HEIGHT, "to height, right, 0.6x", OBS_ALIGN_RIGHT, 300, 648, 1},
		{OBS_BOUNDS_SCALE_TO_WIDTH, "to width, bottom", OBS_ALIGN_LEFT | OBS_ALIGN_BOTTOM, 1920, 500, 1},
	};
	place(960, 540, 230);
	obs_sceneitem_set_bounds_crop(item, true);
	for (auto &c : cases) {
		vec2 b, s;
		vec2_set(&b, (float)c.w, (float)c.h), vec2_set(&s, c.scale_x, 1);
		obs_sceneitem_set_scale(item, &s);
		obs_sceneitem_set_bounds_type(item, c.type);
		obs_sceneitem_set_bounds(item, &b);
		obs_sceneitem_set_bounds_alignment(item, c.align);
		const View w = shoot(6000, 0, 0, c.w, c.h);
		check(std::fabs(w.fx() - 0.5) < 0.05 && std::fabs(w.fy() - 0.42) < 0.07, "bounds %s: (%.2f, %.2f) of the box",
		      c.name, w.fx(), w.fy());
	}
}

static void test_canvas(obs_scene_t *scene)
{
	place(900, 540, 230);
	View w = shoot(5000);
	const double k = (w.x1 - w.x0) / W, pan = w.x0; // camera pixels per output pixel; left edge
	double chase = 0;
	for (int i = 0; i < 12; i++) { // slides 960 px to the left in about 1.5 s
		const int off = 80 * (i + 1);
		for (int j = 1; j <= 10; j++)
			set_pos(item, -off + 80 - 8 * j, 0), os_sleep_ms(12);
		w = shoot(0, 0, 0, W - off);
		chase = std::max(chase, std::fabs(w.x0 - off * k - pan));
	}
	check(chase < 40, "an item being animated does not drag the camera along: %.0f px", chase);
	w = shoot(4500, 0, 0, W / 2);
	check(std::fabs(w.fx() - 0.5) < 0.05, "half off the canvas: x=%.2f of what is left", w.fx());

	set_pos(item, H, 0); // a quarter turn: the camera's x now runs down the screen
	obs_sceneitem_set_rot(item, 90);
	shoot(5000);
	auto red = [](int y) { return shot.px[((size_t)y * W + H - 7) * 4 + 2] / 255.0 * W; };
	const double at = (face_x - red(6)) / (red(H - 7) - red(6));
	check(std::fabs(at - 0.5) < 0.05, "rotated, lower part off the canvas: %.2f of what is left", at);
	obs_sceneitem_set_rot(item, 0);

	set_pos(item, 0, 0);
	obs_sceneitem_t *items[] = {item};
	obs_sceneitem_t *group = obs_scene_insert_group(scene, "group", items, 1);
	set_pos(group, W / 2, 0);
	w = shoot(5000, W / 2, 0, W);
	check(std::fabs(w.fx() - 0.5) < 0.05, "in a group half off the canvas: x=%.2f of what is left", w.fx());
	obs_sceneitem_group_ungroup(group);
}

static void test_rate(double wanted)
{
	const uint64_t t0 = os_gettime_ns();
	for (double t = 0; t < 12; t = (os_gettime_ns() - t0) / 1e9) {
		face_x = 960 + 420 * std::sin(t * 2);
		os_sleep_ms(8);
	}
	drop_filter(src);
	obs_wait_for_destroy_queue();
	const double rate = detections / std::max(0.1, detect_seconds);
	check(rate > wanted, "face always moving: %.1f detections per second, wanted %.1f", rate, wanted);
}

int main(int argc, char **argv)
{
	if (argc < 6)
		return printf("usage: test_obs <OBS root> <plugin.dll> <data dir> <face.jpg> "
			      "track|scene|nested|nested0|direct|above|switch|transition|points|same|slide|bounds|canvas|rate30|rate60|perf|none\n"),
		       2;
	const std::string part = argv[5];
	const std::string root = argv[1];
	Image img;
	if (!img.load(argv[4]))
		return printf("cannot load image\n"), 2;

	base_set_log_handler(
		[](int level, const char *msg, va_list a, void *) {
			char b[2048];
			vsnprintf(b, sizeof b, msg, a);
			if (strstr(b, "] ") && strstr(b, "detections in"))
				sscanf(strstr(b, "] "), "] %lf detections in %lf", &detections, &detect_seconds);
			if (level <= (starting ? LOG_INFO : LOG_WARNING) || strstr(b, "face-framing") || strstr(b, "leaks"))
				printf("     [obs] %s\n", b), fflush(stdout);
		},
		nullptr);

	printf("OBS %s\n", obs_get_version_string());
#if defined(_WIN32)
	const std::string effects = root + "/data/libobs/", graphics = root + "/bin/64bit/libobs-d3d11.dll"; // OBS 33 does not search PATH
#pragma warning(disable : 4996)
#elif defined(__APPLE__)
	const std::string effects = root + "/Frameworks/libobs.framework/Resources/", graphics = root + "/Frameworks/libobs-opengl.dylib";
#else
	const std::string effects = root + "/share/obs/libobs/", graphics = "libobs-opengl.so.30";
	obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);
	obs_set_nix_platform_display(XOpenDisplay(nullptr));
#endif
	obs_startup("en-US", nullptr, nullptr);
	obs_add_data_path(effects.c_str());
	obs_video_info v = {};
	v.graphics_module = graphics.c_str();
	v.fps_num = part == "rate30" ? 30 : 60, v.fps_den = 1;
	v.base_width = v.output_width = W, v.base_height = v.output_height = H;
	v.output_format = VIDEO_FORMAT_NV12, v.colorspace = VIDEO_CS_709, v.range = VIDEO_RANGE_PARTIAL;
	v.gpu_conversion = true, v.scale_type = OBS_SCALE_BICUBIC;
	if (const int code = obs_reset_video(&v); code != OBS_VIDEO_SUCCESS) {
		starting = true;
		obs_reset_video(&v);
		return printf("FAIL obs_reset_video: %d\n", code), 1;
	}
	obs_audio_info a = {48000, SPEAKERS_STEREO};
	obs_reset_audio(&a);

	obs_module_t *mod = nullptr;
	const int rc = obs_open_module(&mod, argv[2], argv[3]);
	check(rc == MODULE_SUCCESS && obs_init_module(mod), "plugin loads (code %d)", rc);
	if (failures)
		return 1;

	static obs_source_info cam = {};
	cam.id = "fake_cam", cam.type = OBS_SOURCE_TYPE_INPUT, cam.output_flags = OBS_SOURCE_ASYNC_VIDEO;
	cam.get_name = [](void *) { return "cam"; };
	cam.create = [](obs_data_t *, obs_source_t *s) -> void * { return s; };
	cam.destroy = [](void *) {};
	obs_register_source_s(&cam, offsetof(obs_source_info, filter_add));

	obs_scene_t *scene = obs_scene_create("scene");
	src = obs_source_create("fake_cam", "cam", nullptr, nullptr);
	item = obs_scene_add(scene, src);
	obs_set_output_source(0, obs_scene_get_source(scene));
	obs_add_main_rendered_callback(on_rendered, nullptr);
	std::thread feed(camera, src, &img);
	os_sleep_ms(1500);

	double base_ms = 0, base_cpu = 0;
	if (part == "perf")
		base_cpu = measure(10, &base_ms);
	const bool nested = part == "nested" || part == "nested0";
	if (!nested && part != "direct" && part != "none")
		filter = add_filter(src, {{"lost_delay", 2}});

	if (nested) {
		test_nested(scene, part == "nested");
	} else if (part == "track") {
		test_track();
	} else if (part == "scene") {
		test_scene();
	} else if (part == "direct") {
		test_direct(scene);
	} else if (part == "above") {
		test_above(scene);
	} else if (part == "switch") {
		test_switch(scene);
	} else if (part == "transition") {
		test_transition(scene);
	} else if (part == "points") {
		test_points(scene, root);
	} else if (part == "same") {
		test_same();
	} else if (part == "slide") {
		test_slide(scene);
	} else if (part == "bounds") {
		test_bounds();
	} else if (part == "canvas") {
		test_canvas(scene);
	} else if (part == "rate30" || part == "rate60") {
		test_rate(part == "rate30" ? 9.5 : 14);
	} else if (part == "perf") {
		test_basics();
		double calm_ms, busy_ms, hidden_ms;
		const double calm = measure(10, &calm_ms);
		std::atomic<bool> still{false};
		std::thread mover([&] {
			for (double t = 0; !still; t += 0.01, os_sleep_ms(10))
				face_x = 960 + 420 * std::sin(t * 2);
		});
		const double busy = measure(10, &busy_ms);
		still = true;
		mover.join();
		obs_sceneitem_set_visible(item, false);
		os_sleep_ms(500);
		const double hidden = measure(5, &hidden_ms);
		obs_sceneitem_set_visible(item, true);
		printf("info whole process, one-core CPU: no filter %.1f%%, still face %.1f%%, moving %.1f%%, hidden %.1f%%\n",
		       base_cpu, calm, busy, hidden);
		printf("info render time per frame: no filter %.3f ms, still face %.3f ms, moving %.3f ms\n", base_ms, calm_ms,
		       busy_ms);
	} else if (part != "none") {
		check(false, "unknown part %s", part.c_str());
	}

	stop = true;
	feed.join();
	obs_remove_main_rendered_callback(on_rendered, nullptr);
	obs_enter_graphics();
	gs_texrender_destroy(shot.tr);
	gs_stagesurface_destroy(shot.st);
	obs_leave_graphics();
	obs_set_output_source(0, nullptr);
	if (filter)
		drop_filter(src);
	obs_source_remove(src);
	obs_source_release(src);
	drop_scene(scene);
	obs_wait_for_destroy_queue();
	obs_shutdown();
	check(bnum_allocs() <= kBaseline, "no OBS memory leaked (%ld, %ld without the plugin)", bnum_allocs(), kBaseline);
	printf("%d failure(s)\n", failures);
	return failures != 0;
}
