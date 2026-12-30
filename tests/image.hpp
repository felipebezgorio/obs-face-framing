#pragma once
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>

#include <cstdint>
#include <vector>

struct Image {
	int w = 0, h = 0;
	std::vector<uint8_t> bgra;

	bool load(const wchar_t *path)
	{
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
