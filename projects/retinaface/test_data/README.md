# Dense SDS fixture

The recording uses 16 crops of NASA's Eileen Collins portrait per frame.
Eight arrangements vary the scale and mirror alternating tiles. Each image
contains 32 little-endian RGB565 records of 10 rows each. The first strip
of each 320×320 frame advances by 100 ms. The other strips use consecutive
timeslots. Each record fits inside one SDS transport block, and the firmware
submits only complete assembled images for inference.

The portrait is in the public domain. The file is from scikit-image v0.25.2.
[Image and attribution](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.astronaut) · [Source file](https://github.com/scikit-image/scikit-image/blob/v0.25.2/skimage/data/astronaut.png)

From the repository root, create the recording and verify the payloads.

```powershell
.venv/Scripts/python.exe projects/retinaface/test_data/sds_demo.py prepare --workdir tmp/retinaface/sds
.venv/Scripts/python.exe projects/retinaface/test_data/sds_demo.py verify --workdir tmp/retinaface/sds
```
