# SdsSink design

See [SDS integration](SdsIntegration.md) for hardware setup, graph wiring, and
the pattern lifecycle.

`SdsSink<IN, inputSamples>` transfers one graph block to an open SDS write
stream per firing. The shared constructor takes a `SdsSession` and recorder
index. In a session with playback, the sink reads the source's timing from
the session. In a recorder-only session, a configured `period_ms` determines
the per-record timeslot increment.
Each record contains `inputSamples * sizeof(IN)` bytes. The sink uses the
most recently published source timeslot for its record and the next source
release tick for its retry deadline. In the host reblocking test, each
output combines two source blocks and uses the second block's timeslot.
[Sink](../c/sds_nodes/SdsSink.hpp) ·
[Source timing](SdsSource.md)

The generated synchronous schedule provides a full input block at each
firing. In a playback session, the source must publish timing before the first write. If
`timing.started` is false, `run()` returns `CG_BUFFER_ERROR`. The sink
keeps the block queued until `sdsWrite()` accepts the full payload.
For `SDS_NO_SPACE` or `SDS_ERROR` from a busy stream lock, it sleeps one tick
and retries within the current hop. If SDS still reports `SDS_NO_SPACE` at
the deadline, the sink returns `CG_BUFFER_OVERFLOW`. A short write, another
SDS transfer error, or a persistent `SDS_ERROR` gives `CG_BUFFER_ERROR`.
A failed retry delay gives `CG_OS_ERROR`. `lastSdsStatus()` retains the
most recent raw SDS result.

During playback, after SDS accepts the full payload, the sink consumes the block from the graph
FIFO. The SDS worker can send the buffered record to the host later. The
application closes the write handle after the graph finishes producing the
expected output so SDS can flush the capture.

During continuous recording, each firing consumes its input. An idle sink
discards it. An active sink attempts one write and advances the timeslot
even if the SDS buffer cannot accept the block. The session disables new
writes and waits for any active write before closing the stream.

The session opens an endpoint with a nonzero `requiredFlags` mask only
when all the bits are present at pattern start. A sink whose endpoint was
skipped drains its FIFO during that pattern. To suppress subsequent writes
while keeping a stream open, call `setRecordingEnabled(false)`. The live
sink keeps advancing its timeslot while the node-local control is disabled
and the stream is open. Both controls are optional and sinks start enabled.
Set `SdsRunService::Config::playbackFlagSettleMs` when an SDSIO Server
playlist supplies flags. The server sets those flags while opening the
playback input and sends them asynchronously. The service waits for the
configured interval, then samples the flags before opening recorders.

For playback, the session replaces its handles while the graph is paused.
Each sink uses the current handle on its next firing. With the explicit `SdsSinkDirectSettings`
constructor, the caller supplies the handle and timing and uses
`bindStream(sdsId_t)` to replace the handle while paused.
[DTLN pattern transition](../../../projects/dtln_aec/documentation/SDS_TESTS.md#reset-state-and-resume)

In DTLN the input is one mono hop of 128 floats. The graph also connects the
processed hop to dedicated LCD and speaker nodes. Host tests check the timeslot
and payload, write retry timing, and FIFO preservation on failure.
[DTLN graph](../../../projects/dtln_aec/app.py) ·
[Host tests](../../../tests/test_sds_nodes.cpp)
