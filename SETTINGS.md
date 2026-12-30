# Settings guide

**English** | [Português (Brasil)](CONFIGURACOES.md)

What each option of the **Auto Framing (Face Tracking)** filter is for, and when to change it. Changes apply right away. Hover over an option in OBS to see a short summary.

**Status**, at the top, does not update by itself: click **Refresh status**.

## Framing

### Face size
15 to 60 %, default 35 %. Height of the face, from forehead to chin, relative to the visible height of the facecam. The filter zooms to keep that size as you move closer or farther away.

- **Raise it** (45 to 60 %) for a small facecam in the corner, so expressions are easy to see.
- **Lower it** (20 to 30 %) to show your shoulders, hands or room.

The filter only zooms in. If your face is already larger than the value you chose, lowering it changes nothing: move the camera away or show more of the webcam in the scene.

### Maximum zoom
1 to 4x, default 2x. The zoom is digital, so the higher it is, the softer the image.

- **1.5x** for a 720p webcam, **2x** for 1080p.
- **Up to 3x** for 4K, if the source is also 4K in OBS. Inside a 1080p scene, use the 1080p values.
- **1x** turns zoom off. The camera can then only follow you if the webcam is cropped in the scene.

### Vertical face position
25 to 60 %, default 42 %. Where the centre of the face sits, counting from the top of the visible area.

- **Lower it** (30 to 38 %) to move the face up and show more of your body.
- **Raise it** (45 to 55 %) if your hair, hat or headset is being cut off.

## Movement

### Smoothness
0 to 100 %, default 50 %. How fast the camera moves **once it has started**. Use 0 to 35 % if you move a lot, and 65 to 100 % for calm games or talking.

### Motion sensitivity
0 to 100 %, default 50 %. How far you have to move **before the camera starts**, relative to the shorter side of the visible area:

| Value | Distance |
|---|---|
| 0 % | 28 % |
| 50 % | 14 % |
| 75 % | 10 % |
| 100 % | 7 % |

Zoom has its own fixed tolerance: it adjusts when the size of your face changes by about 14 %.

### Which one should I change?

| What you see | What to do |
|---|---|
| The camera moves all the time | Lower **Motion sensitivity** |
| It moves at the right moments, but abruptly | Raise **Smoothness** |
| It takes long to start | Raise **Motion sensitivity** |
| It starts on time, but arrives late | Lower **Smoothness** |

Change one at a time, in steps of 10 to 15 points.

## When you leave the camera

### When the face is lost
- **Return to the full frame:** after the wait, it smoothly opens to the original image. Best for most people.
- **Keep the last framing:** the camera stays where it was. Useful if your face is often lost, for example when you look at a second monitor.

### Wait before widening
2 to 30 s, default 5 s. Only shown with *Return to the full frame*. Use 8 to 15 s if the frame opens when you turn your head, drink or cover your face.

## Visible area

### Centre in the area visible in the scene
On by default. Centres the face in the part of the webcam that really appears: crops (Alt + drag), nested scenes, groups, bounding boxes and the edge of the canvas all count.

Turn it off only if the same webcam appears twice at once with different crops, or if you want the face centred in the full image.

The filter goes by the scene that is on air. In Studio Mode, the preview may look off-centre until you make the transition.

### Do not frame when this scene is opened by itself
On by default, and only shown when the filter is on a **scene**. In OBS, a filter added to a scene that is used inside another one belongs to the scene itself, not just to that place.

- **On:** it is framed only where it is used inside another scene. Opened by itself, it shows the original image.
- **Off:** it is framed in both cases.

## Ready-made profiles

Starting points to adjust to your taste.

| Situation | Face size | Max. zoom | Position | Smoothness | Sensitivity | Face lost |
|---|---|---|---|---|---|---|
| Small facecam, action game | 50 % | 2x | 40 % | 40 % | 50 % | Full frame, 5 s |
| Quiet game, calm camera | 40 % | 2x | 42 % | 70 % | 35 % | Full frame, 8 s |
| Full-screen talk | 30 % | 1.5x | 40 % | 75 % | 35 % | Full frame, 10 s |
| You move or stand up a lot | 35 % | 2x | 42 % | 30 % | 70 % | Full frame, 3 s |
| Less of the room on screen | 45 % | 2x | 42 % | 50 % | 50 % | Keep the last framing |

*Keep the last framing* does not guarantee privacy: the frame starts open until a face is found. To hide something for good, put a **Crop/Pad** filter above this one.

## Troubleshooting

| Problem | What to try |
|---|---|
| The camera does not move | Check **Status**. If it is following a face, raise **Face size** and **Motion sensitivity**, and make sure **Maximum zoom** is above 1x. |
| My face does not reach the centre | You are near the edge of the webcam image. Reposition the camera or move it away. |
| My face is not found | Add light in front of your face and avoid strong light behind you. Full profile and hands on the face also get in the way. |
| The camera follows someone else | If it **started on the wrong person**, ask them to leave the picture for more than 2 seconds. If it **switched while you were away or covered**, return to the same place within 1 minute: it comes back to you, as long as your face is not smaller than theirs. |
| The image is soft | Lower **Maximum zoom** or **Face size**. |
| Back to the defaults | Use the **Defaults** button in the filter window. |
