# Face Framing for OBS Studio

**English** | [Português (Brasil)](README.pt-BR.md)

A native OBS Studio filter that finds your face and keeps it well framed in your facecam, panning and zooming smoothly as you move. Similar in spirit to Auto Frame in NVIDIA Broadcast, but it runs inside OBS and does not need an NVIDIA card.

Made for gaming and streaming facecams: light, calm when you sit still, and aware of how your camera is cropped in the scene.

## Features

- **Works as a normal filter** on a webcam or on a scene that contains it. No virtual camera, no extra program.
- **Frames what viewers really see.** Crops, nested scenes, groups, bounding boxes and anything off the canvas are taken into account, so your face is centred in the visible part.
- **Calm camera.** Small head movements are ignored; larger ones are followed smoothly.
- **Ready on scene changes.** Your face is already framed when the new scene comes up, instead of sliding into place on air.
- **Stays with you.** A smaller face in the background, or a poster, does not take the camera away from you.
- **Light.** Detection runs on the CPU, 3 to 15 times per second, in one low-priority thread. It stops while the source is hidden.
- **Private.** Everything is processed on your computer. The plugin makes no network connections.
- **Interface in English and Brazilian Portuguese.**

## Requirements

| | |
|---|---|
| System | Windows 64-bit. Linux and macOS are planned, not available yet. |
| OBS Studio | 31.1 to 33. Tested with 31.1.2, 32.0.4 and 33.0.3. |
| Processor | AVX2 support: most Intel CPUs since 2013 and AMD since 2015. |

OBS 33 warns that the plugin folder layout used here is old. According to the OBS documentation it stops working in version 34, so a new package will be needed by then.

## Install

1. Download the latest zip from [Releases](https://github.com/felipebezgorio/obs-face-framing/releases).
2. Close OBS.
3. Extract the zip into the OBS folder, the one that contains `bin`, `data` and `obs-plugins` (usually `C:\Program Files\obs-studio`). Merge the folders if Windows asks.
4. Open OBS, right-click your webcam > **Filters** > **+** under *Effect Filters* > **Auto Framing (Face Tracking)**.

To uninstall, close OBS and delete `obs-plugins\64bit\obs-face-framing.dll` and the folder `data\obs-plugins\obs-face-framing`.

## Settings

The defaults are a good starting point. The [settings guide](SETTINGS.md) explains when to change each option and has ready-made profiles.

| Option | Default | What it does |
|---|---|---|
| Face size | 35 % | Face height relative to the visible height of the camera. Larger = more zoom. |
| Maximum zoom | 2x | Limit of the digital zoom. |
| Vertical face position | 42 % | Where the centre of the face sits, from the top of the visible area. |
| Smoothness | 50 % | Higher = slower, calmer camera. |
| Motion sensitivity | 50 % | Higher = reacts to smaller movements. |
| When the face is lost | Return to the full frame | Or keep the last framing. |
| Wait before widening | 5 s | Time without a face before returning to the full frame. |
| Centre in the area visible in the scene | On | Centres the face in the part that viewers really see. |
| Do not frame when this scene is opened by itself | On | Only shown when the filter is on a scene. See the tip below. |

**Status**, at the top of the filter window, tells whether the filter is following a face, looking for one or not being shown.

> **Tip:** if you keep the webcam in its own scene and reuse it in others, put the filter on that scene. It is framed wherever the scene is used, and shows the original image when opened by itself.

## Good to know

- The camera needs room to move. With no zoom and no crop, or with your face at the edge of the webcam image, there is nowhere to pan to.
- Zoom is digital: the more you zoom, the softer the image.
- If the same webcam is visible twice with different crops, the filter follows only one of them.
- When a transition shows the webcam in both scenes, the framing changes from one to the other at the transition point.
- Someone else can still take the camera if your face is hidden for a while and theirs is about as large as yours.
- To hide part of your room for good, add a **Crop/Pad** filter above this one. Framing is not a privacy feature.

## Performance

Measured on an Intel i7-6700K and an RTX 3060, with a simulated 1080p 30 fps webcam, OBS libraries at 60 fps and no game running:

- **Detector:** 5 to 9 ms per analysis, using 7 to 10 % of one CPU core while the face keeps moving.
- **Rendering:** between -0.1 and +0.2 ms per frame, about the normal variation between measurements.

## How it works

1. The GPU makes a tiny copy of the image (320 px on its longest side, 512 px for distant faces), and hands it over two or three frames later so rendering never waits.
2. The [YuNet](https://github.com/ShiqiYu/libfacedetection) face detector, built into the plugin, runs in a background thread.
3. A virtual camera operator turns noisy detections into calm movement: a 1€ filter, a dead zone with hysteresis and a critically damped spring.
4. The GPU draws the final crop.

## Feedback

Found a problem or have an idea? Open an [issue](https://github.com/felipebezgorio/obs-face-framing/issues) with your OBS version, how the webcam is placed in the scene, and the OBS log (**Help** > **Log Files**). The plugin's lines start with `[face-framing]`. Check the log for personal information, such as folder names, before posting it.

To build it yourself, see [BUILDING.md](BUILDING.md).

## License

GPL-2.0-or-later, like OBS Studio. See [LICENSE](LICENSE) and, for the libraries included, [THIRD_PARTY.txt](THIRD_PARTY.txt).

This is an independent project, not affiliated with OBS Studio or NVIDIA.
