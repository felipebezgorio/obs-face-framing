#pragma once
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

struct Image {
	int w = 0, h = 0;
	std::vector<uint8_t> bgra;

#ifdef _WIN32
	bool load(const char *file)
	{
		wchar_t path[1024];
		MultiByteToWideChar(CP_ACP, 0, file, -1, path, 1024);
		CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
		IWICImagingFactory *f = nullptr;
		IWICBitmapDecoder *d = nullptr;
		IWICBitmapFrameDecode *fr = nullptr;
		IWICFormatConverter *c = nullptr;
		if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) ||
		    FAILED(f->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) ||
		    FAILED(d->GetFrame(0, &fr)) || FAILED(f->CreateFormatConverter(&c)) ||
		    FAILED(c->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
					 WICBitmapPaletteTypeCustom)))
			return false;
		UINT iw, ih;
		c->GetSize(&iw, &ih);
		w = (int)iw, h = (int)ih;
		bgra.resize((size_t)w * h * 4);
		return SUCCEEDED(c->CopyPixels(nullptr, w * 4, (UINT)bgra.size(), bgra.data()));
	}
#else
	// Uncompressed BMP, 24 or 32 bits; convert the photo first.
	bool load(const char *file)
	{
		FILE *f = fopen(file, "rb");
		if (!f)
			return false;
		std::vector<uint8_t> d;
		uint8_t buf[65536];
		for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;)
			d.insert(d.end(), buf, buf + n);
		fclose(f);
		auto u32 = [&d](size_t at) { return d[at] | d[at + 1] << 8 | d[at + 2] << 16 | (uint32_t)d[at + 3] << 24; };
		if (d.size() < 54 || d[0] != 'B' || d[1] != 'M')
			return false;
		const int bytes = d[28] / 8, rows = (int)u32(22);
		w = (int)u32(18), h = rows < 0 ? -rows : rows;
		const size_t start = u32(10), stride = ((size_t)w * bytes + 3) / 4 * 4;
		if ((bytes != 3 && bytes != 4) || w <= 0 || h <= 0 || d.size() < start + stride * h)
			return false;
		bgra.resize((size_t)w * h * 4);
		for (int y = 0; y < h; y++)
			for (int x = 0; x < w; x++) {
				const uint8_t *p = &d[start + stride * (rows < 0 ? y : h - 1 - y) + (size_t)x * bytes];
				uint8_t *q = &bgra[((size_t)y * w + x) * 4];
				memcpy(q, p, 3), q[3] = 255;
			}
		return true;
	}
#endif

	// Paste, resized (bilinear, box-averaged when shrinking), into a BGRA canvas.
	void paste(uint8_t *dst, int dw, int dh, double x0, double y0, double scale) const
	{
		const int n = scale < 1 ? (int)(1 / scale + 0.99) : 1;
		for (int y = 0; y < (int)(h * scale); y++) {
			const int py = (int)y0 + y;
			if (py < 0 || py >= dh)
				continue;
			for (int x = 0; x < (int)(w * scale); x++) {
				const int px = (int)x0 + x;
				if (px < 0 || px >= dw)
					continue;
				int sum[3] = {};
				for (int j = 0; j < n; j++) {
					for (int i = 0; i < n; i++) {
						const int sx = std::min(w - 1, (int)((x + (i + 0.5) / n) / scale));
						const int sy = std::min(h - 1, (int)((y + (j + 0.5) / n) / scale));
						for (int k = 0; k < 3; k++)
							sum[k] += bgra[((size_t)sy * w + sx) * 4 + k];
					}
				}
				for (int k = 0; k < 3; k++)
					dst[((size_t)py * dw + px) * 4 + k] = (uint8_t)(sum[k] / (n * n));
			}
		}
	}
};
