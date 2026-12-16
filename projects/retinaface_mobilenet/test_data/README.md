# RetinaFace MobileNet SDS fixture

The fixture generator arranges 16 crops of NASA's Eileen Collins portrait in each frame. Eight arrangements vary the scale and mirror alternate tiles. Each SDS record holds one complete 320×320 little-endian RGB565 image. Its payload is 204,800 bytes, and frame timeslots advance by 100 ms.

The NASA portrait is in the public domain. The fixture uses the image from scikit-image v0.25.2. [Image and attribution](https://scikit-image.org/docs/stable/api/skimage.data.html#skimage.data.astronaut) · [Source file](https://github.com/scikit-image/scikit-image/blob/v0.25.2/skimage/data/astronaut.png)

Generate and verify the 120-frame recording from the catalog root.

```powershell
.venv/Scripts/python.exe projects/retinaface_mobilenet/test_data/sds_demo.py prepare --workdir projects/retinaface_mobilenet/test_data/sds_run
.venv/Scripts/python.exe projects/retinaface_mobilenet/test_data/sds_demo.py verify --workdir projects/retinaface_mobilenet/test_data/sds_run
```

In the VS Code SDS view, open [retinaface.sdsio.yml](retinaface.sdsio.yml), connect SDSIO Monitor and select **Play**. [RetinaFace_In.sds.yml](RetinaFace_In.sds.yml) describes the image record format. Use [retinaface-record.sdsio.yml](retinaface-record.sdsio.yml) when recording from the camera.
