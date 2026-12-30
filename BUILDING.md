# Building

Windows x64 only for now. You need Visual Studio Build Tools 2022 with C++, the Windows SDK and CMake, plus these sources in `deps`:

| Folder | Source |
|---|---|
| `deps/obs-studio` | https://github.com/obsproject/obs-studio, tag `32.2.2` |
| `deps/lfd/YuNet-*` | https://github.com/ShiqiYu/libfacedetection, commit `6e55db2de7f008c093048cc69384d98780a60cb4` |
| `deps/hwy/highway-1.4.0` | https://github.com/google/highway, release `1.4.0` |

```powershell
.\build.ps1 -ObsBin 'C:\path\to\obs\bin\64bit'
```

If Windows blocks the script: `powershell -ExecutionPolicy Bypass -File .\build.ps1 -ObsBin ...`

`-ObsBin` is only read, to list what `obs.dll` exports. Use the oldest OBS version you want to support. The result goes to `dist`, ready to copy into the OBS folder.

## Tests

They are built into `build`:

- `test_framing` (or `ctest`): camera logic, without OBS.
- `test_detector <face.jpg>`: the detector.
- `test_obs <OBS folder> <plugin dll> <plugin data folder> <face.jpg> <part>`: the plugin inside a real libobs, with a simulated webcam. Needs OBS's `bin\64bit` in `PATH`.

Parts of `test_obs`: `track`, `scene`, `nested`, `nested0`, `direct`, `above`, `switch`, `transition`, `points`, `same`, `slide`, `bounds`, `canvas`, `rate30`, `rate60`, `perf` and `none`. Run `perf`, `rate30` and `rate60` alone: they measure speed, and a busy CPU lowers the results.

## Layout

| File | Role |
|---|---|
| `src/filter.cpp` | OBS filter: capture, visible area, drawing, settings |
| `src/framing.hpp` | Camera movement, independent of OBS |
| `src/detector.cpp` | YuNet face detector |
| `data/` | Shaders and translations |
