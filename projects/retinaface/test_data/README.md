# Dense SDS fixture

The recording uses 16 crops of NASA's Eileen Collins portrait per frame.
Eight arrangements vary the scale and mirror alternating tiles. Each SDS
record holds one complete 320×320 little-endian RGB565 image. Its payload is
204,800 bytes, and consecutive frame timeslots advance by 100 ms.

The portrait is in the public domain. The file is from scikit-image v0.25.2.
[Image and attribution](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.astronaut) · [Source file](https://github.com/scikit-image/scikit-image/blob/v0.25.2/skimage/data/astronaut.png)

The included `sds_run/RetinaFace_In.0.sds` contains 120 frames.
`retinaface.sdsio.yml` uses this folder for the **dense face detection**
playback step in the VS Code SDS view.
[RetinaFace_In.sds.yml](RetinaFace_In.sds.yml) describes the full image
format for the VS Code media viewer.

Run these commands from the repository root to regenerate and verify the
same recording.

```powershell
.venv/Scripts/python.exe projects/retinaface/test_data/sds_demo.py prepare --workdir projects/retinaface/test_data/sds_run
.venv/Scripts/python.exe projects/retinaface/test_data/sds_demo.py verify --workdir projects/retinaface/test_data/sds_run
```
