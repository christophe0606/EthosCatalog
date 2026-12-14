# Rgb565RotateClockwise

Connect an RGB565 image event to `iev0`. The node emits the rotated image
on `oev0` using the shared image event format. An input pixel at `(x, y)`
moves to `(inputHeight - 1 - y, x)`. The output swaps width and height, packs
the rows, and preserves the sequence and timestamps.

Supply an application-owned CMSIS memory pool large enough for the image
metadata and one packed RGB565 frame per outstanding output. The node reads
the input stride when rotating and shares the resulting buffer with its
subscribers. [Image event format](../c/BufferEvent.hpp)
