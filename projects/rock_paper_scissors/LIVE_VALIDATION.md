# DevKit-E8 validation

The standalone ModelNova PTE ran on the Alif DevKit-E8 Ethos-U85-256. The
local PTE matched the pinned SHA-256 in [model notes](model/CONVERSION.md).

## Selected graph and LCD

Both graph modes build as `DevKit-E8@Demo`. The last build uses whichever
graph `app.py` wrote to the single flat `generated/` directory.

The updated playback rendered to the explicit RGB565 scanout layer. After
Test 2, six sampled pixels from the active framebuffer matched
`Scissors.png` after RGB565 conversion. The border pixel matched the cyan
overlay, the display controller had reported 8,277 scanlines and zero
display errors, and the backlight enable pin was configured as an output
and high. These were debugger checks of the display pipeline.

The subsequent event-driven playback also rendered the final Scissors frame
through the dedicated display node. Five pixels in the active framebuffer
matched the fixture after RGB565 conversion, the cyan border matched, and
the display controller reported 5,805 scanlines and zero errors. The final
firmware also matched sampled pixels in the Scissors label glyph.

## SDS USB playback

On the updated demo, the original Test 0 and Test 1 reproduced all 119
ModelNova score records byte for byte. Test 2 classified all 25 frames
from each of Paper.png, Rock.png, and Scissors.png as their named class.
The event-driven playback repeated those checks with identical results and
preserved the input timestamps. The generated graph has zero dataflow
schedule entries and uses zero bytes of FIFO storage.

The separate flag regression replayed the pinned `ML_In.0.sds` fixture
twice. Each run produced 24 score records. Both `ML_Out`
files were byte-for-byte identical to the pinned ModelNova reference,
including record timeslots. The reference and both captures had SHA-256
`fe2318c087a1e31ae674529eb8f2df8aa9e7039efe8086dff625bc26f5f857de`.

The first session opened only the score recorder. The second session set
SDS flag F through the playlist and opened `ML_Result` and `ML_RawOutput`
as well. Both extra files contained 24 records with the input timeslots.
`test_data/verify_sds.py` checked labels, class indices, confidence,
quantized logits, softmax probabilities and padding.

On a second pass through the original playlist with the event-driven
firmware, flag F was set during Test 1 for the upcoming dataset step. Only
Test 2 recorded the two extra streams. All 194 score records were identical
to the flag-clear run. Each extra stream carried 75 records with matching
timeslots, class labels, confidence, quantized logits, and padding.

SDSIO Server sends playlist step flags asynchronously after opening the
input. Playback waits 250 ms at session start before sampling the optional
recorder flags.

## SDS USB camera recording

The earlier recorder validation started and stopped two live recordings without a
firmware reset. The host closed each stream on stop and opened the next on
restart.

| Stream | VGA RGB565 frames | Last timeslot |
| --- | ---: | ---: |
| `Camera.0.sds` | 45 | 5,417 ms |
| `Camera.1.sds` | 38 | 4,555 ms |

The verifier checked the monotonically increasing timeslots and the exact
614,400-byte RGB565 payload in every record.
The updated recorder graph also built and recorded with the live LCD
preview connected. It produced six VGA frames in a short USB capture,
with valid payloads and increasing timeslots through 2,940 ms.
A later capture with the event-driven firmware verified 40 VGA RGB565 frames
with increasing timeslots through 6,984 ms.

After adding the clockwise rotation, the recorder captured 21 packed
480 × 640 RGB565 frames with increasing timeslots through 3,899 ms. The
host test verified the exact clockwise pixel order for a rectangular input
with padded rows. On board, debugger readback matched seven LCD pixels to
the rotated frame and confirmed that the rotation preserved its capture
timestamp and sequence number. The display controller reported zero errors.

## Live camera recognition

The camera and playback graphs now share inference and the LCD result
overlay. The recorder build uses the contiguous DevKit-E8 SRAM1 aperture
for the rotated frame pool and the camera recording ring.

On board, the first live recording wrote 50 camera frames and 50 model
outputs at matching source times from 33,158 to 42,498 ms. The second camera
recording began at 62,379 ms and all 42 camera frames had matching model
outputs. One inference result at 62,184 ms was written before the first
camera frame in that recording. Flag F enabled the class metadata and raw
logit streams for the second run, with 43 verified outputs each.

Camera capture and LCD rendering continued after the USB recording stopped.
At 138,974 ms, the debugger read back the live RGB888 frame and the result
overlay in the active LCD framebuffer with zero display errors. The
playback regression reproduced all 194 score records and their timestamps
byte for byte against the verified baseline.

## Inference benchmark

`DevKit-E8@Benchmark` measured all 11 exported PTE methods. The two
matched fixture images yielded the expected centered int8 logits.
Median `forward` time was 4.812 ms per call, with 4.107 ms on the NPU.
[Method-level benchmark](model/benchmark.yml) · [Raw board samples](model/evidence/board_fully_quantized.json)
