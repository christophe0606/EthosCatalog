# SdsPictureSink design

See [SDS integration](SdsIntegration.md) for how the picture endpoints fit
into the shared Stream lifecycle.

## Recording timestamped buffers

Use `SdsEventSink(name, params)` for an event with the arguments
`(uint32_t timeslot, BufferPtr payload)`. The sink uses the event's timeslot
and writes the full buffer as one SDS record. The selector and payload
contents are independent of the recording. Configure the stream, or session
and recorder index, in `SdsEventSinkParams` from
[SdsEndpoint.hpp](../c/sds_nodes/SdsEndpoint.hpp). Set `recordBytes` to enforce a fixed
size. With the default of zero, each record uses the size of its buffer.
Size the SDS ring for the largest record plus its header. Set
`block_done=True` to post `kDo` after a block has been handled.

## Typed image events

`SdsPictureSink(name, params, identified=False)` accepts typed
`kValue` image events on `iev0`. Its Python `params` argument is a C++
expression for the application's `SdsPictureSinkParams`. Declare that parameter object in
`app_config.hpp` after including `sds_nodes/SdsPictureEndpoint.hpp`.
[Python description](../../nodes/SdsPictureSink.py) ·
[C++ implementation](../c/sds_nodes/SdsPictureSink.hpp) ·
[Parameters](../c/sds_nodes/SdsPictureEndpoint.hpp)

For replay and recording in the same graph, configure the source to send
typed image events and route its status output to the playback controller.

```python
graph.connect(source["oev0"], sink["iev0"])
```

The application opens the write stream before graph initialization and sizes
its SDS stream buffer for a complete record including the SDS header. Set
`pictureBytes` to the exact pixel payload size and set `format` to the matching
image format. The producer and recording configuration must agree on pixel
format, dimensions, and stride. Close the write stream after recording so SDS can
flush the capture.

## Payload and ownership

The recorder holds a shared lock while passing the existing payload address
directly to `sdsWrite()` and releases its reference when the write attempt
finishes. If the event came from `SdsPictureSource`, the last reference
returns the block to the source's configured pool. Other producers can use
their own CMSIS Stream `BufferPtr` storage.

## Continuous recording

For a graph with a live picture producer, set `session` and `recorderIndex`
to use a record-only `SdsSession`. The sink writes the pixels and uses
the image's capture time relative to the first frame of that recording as
the SDS timeslot in milliseconds. An idle sink releases the event without
writing. While recording, it attempts one write per frame and reports the
raw SDS result through `lastSdsStatus()`.

Set `preserveSourceTimeslot = true` to write `image::Metadata::timeslot`
verbatim for live typed images. Use it when other streams, such as model
outputs, already carry the same source timestamp. Starting or restarting a
recording leaves those timestamps intact. `SdsEventSink` always takes its
timeslot from the input event.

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
`session` and `recorderIndex`. The sink looks up the selected recorder for
each event and discards the payload if the pattern did not select it. The
image adapter takes the timeslot and pixel address from typed image events
in Playback mode.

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
