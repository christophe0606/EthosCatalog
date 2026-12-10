# SdsPictureSink design

See [SDS integration](SdsIntegration.md) for how the picture endpoints fit
into the shared Stream lifecycle.

`SdsPictureSink(name, params, identified=False)` accepts
`picture(uint32_t timeslot, BufferPtr pixels)` on `iev0` and writes one SDS
record per event. Its Python `params` argument is a C++ expression for the
application's `SdsPictureSinkParams`. Declare that parameter object in
`app_config.hpp` after including `SdsPictureEndpoint.hpp`.
[Python description](../../nodes/SdsPictureSink.py) ·
[C++ implementation](../c/SdsPictureSink.hpp) ·
[Parameters](../c/SdsPictureEndpoint.hpp)

For replay and recording in the same graph, connect the picture output to
the sink and route the source's status output to the playback controller.

```python
graph.connect(source["oev0"], sink["iev0"])
```

The application opens the write stream before graph initialization and sizes
its SDS stream buffer for a complete picture including the SDS header. Set
`pictureBytes` to the exact payload size. The producing node and the SDS
recording configuration must agree on the pixel format, dimensions, and
stride. Close the write stream after recording so SDS can flush the capture.

## Payload and ownership

The sink checks the event selector, payload types, and buffer size. It holds
a shared lock while passing the existing pixel address directly to
`sdsWrite()`. Each output record preserves its event's timeslot. The sink
does not keep a reference after the write attempt finishes. If the event
came from `SdsPictureSource`, the last reference returns the block to the
source's configured pool. Other producers can send the same event type with
their own CMSIS Stream `BufferPtr` storage.

## Continuous recording

For a graph with a live picture producer, set `session` and `recorderIndex`
to use a record-only `SdsSession`. With a specified `format`, the sink
accepts the standard `kValue` image event. It writes the pixels and uses
the image's capture time relative to the first frame of that recording as
the SDS timeslot in milliseconds. An idle sink releases the event without
writing. While recording, it attempts one write per frame and reports the
raw SDS result through `lastSdsStatus()`.

Set `preserveSourceTimeslot = true` to write `image::Metadata::timeslot`
verbatim for live typed images. Use it when other streams, such as model
outputs, already carry the same source timestamp. Starting or restarting a
recording leaves those timestamps intact. Opaque records always use the
timeslot supplied in the event.

Use `frame_done=True` in a camera-only recorder graph to route the sink's
`kDo` notification to the frame clock. This requests the next capture
after each successful write or drop, including while the host is idle.

The session opens an endpoint with a nonzero `requiredFlags` mask only
when all the bits are present at pattern start. For a node-local override,
call `setRecordingEnabled(false)` to suppress subsequent writes while its
stream remains open. The next picture is handled normally after re-enabling
the sink. Both controls are optional and sinks start enabled.

## Write backpressure during playback

To record an event payload alongside a shared SDS playback session, set
`session` and `recorderIndex`, leave `format` unspecified, and send
`picture(uint32_t timeslot, BufferPtr payload)`. Set `pictureBytes` to the
payload size, including for non-image data such as inference results. The
sink looks up the current selected recorder for each event and discards the
payload if the pattern did not select that recorder.

The sink allows `timeoutTicks` for a write. Zero makes one SDS attempt.
It retries `SDS_NO_SPACE` and `SDS_ERROR` from a potentially busy stream lock
at one-tick intervals until the deadline. The buffer stays locked and
available for the full transfer. An exhausted retry window with
`SDS_NO_SPACE` returns `CG_BUFFER_OVERFLOW`. A malformed event, null or
wrong-size buffer, short write, persistent `SDS_ERROR`, or other SDS transfer
failure returns `CG_BUFFER_ERROR`. A failed buffer lock or retry delay
returns `CG_OS_ERROR`.

The sink returns failures to the event runtime. The playback source's
overflow policy applies to source operations. `lastSdsStatus()` retains the
most recent raw SDS write result. Host tests check picture address reuse
between read and write, timeslot and payload preservation, bounded write
retries, and release of the pool block after the last reference.
[Playback design](SdsPictureSource.md) ·
[Host tests](../../../tests/test_sds_nodes.cpp)
