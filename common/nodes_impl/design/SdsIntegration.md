# SDS integration with CMSIS Stream

The shared SDS audio nodes support playback, recording, or both. One
`SdsSession` can provide a playback endpoint and several named recorders. The
same application entry point can run a graph with live peripherals by omitting
the SDS service from its hardware setup. For images, use the event-driven
[picture playback and recording](#picture-playback-and-recording) path.

## Ownership

| Component | Responsibility |
| --- | --- |
| Hardware setup | Initialize and uninitialize the SDS transport, provide named endpoints and their buffers, and bind the session and optional service. DTLN uses the DevKit-E8 USB transport. |
| `StreamRunService` | On the application thread, wait for a playback request and open each pattern while the workers are parked. For a graph with only recorders, service the host while the graph runs. Own host policy such as playback mode, flags, and termination. |
| `SdsSession` | Own the endpoint handles and shared playback timing. Open playback before recorders. Flush and close all recorders before closing playback. |
| `SdsSource` and `SdsSink` | Transfer whole records on the dataflow thread. The source owns pacing, timeslot validation, and detection of end of input. Each sink owns its write attempts and, in record-only mode, its timeslot counter. |
| Common `stream_run_app()` | Own the scheduler, event queue, and worker lifecycle. Coordinate pause acknowledgement, node reset, resume, optional output drain, and safe teardown. |

[Shared session](../c/sds_nodes/SdsSession.hpp) · [Runner API](../../stream/stream_init.hpp) · [DTLN hardware example](../../../projects/dtln_aec/hardware_params_sds.cpp)

## Enable audio endpoints in a graph

Use the shared constructor forms from `common.nodes`. The sample count is the
number of values transferred per firing. `frames_per_record` is the number of
samples per channel, so this example plays 128 frames of two interleaved
channels at 16 kHz. Each recorder writes a mono 128-sample block.

```python
from cmsis_stream.cg.scheduler import CType, F32
from common.nodes import SdsSink, SdsSource

audio = CType(F32)
source = SdsSource("replay", audio, 256, sample_rate=16000, frames_per_record=128)
processed = SdsSink("processed", audio, 128, recorder=0, period_ms=8)
monitor = SdsSink("monitor", audio, 128, recorder=1, period_ms=8)
```

Connect the source's `o` and each sink's `i` to the appropriate dataflow
ports. The hardware setup supplies the endpoint table and matches its
zero-based indices to the sinks in the graph.

For both audio and picture nodes, `app_sizes.h` defines the applicable flags
from the graph topology:

| Define | Present when the graph has |
| --- | --- |
| `STREAM_APP_USES_SDS` | Any SDS source or sink |
| `STREAM_APP_USES_SDS_PLAYBACK` | An SDS source |
| `STREAM_APP_USES_SDS_RECORDER` | An SDS sink |
| `STREAM_APP_SDS_RECORD_ONLY` | An SDS sink and no SDS source |
| `STREAM_APP_USES_SDS_SESSION` | A node uses a shared SDS session |

Hardware setup places the session in `HardwareParams.sds`. Session-backed
descriptors declare `needsHardware` and bind through the generated `hw_->sds`.
Nodes that need cancellation or completion declare `needsStreamRunState`
and use `run_` in their C settings. A picture source obtains the current
playback handle from the session. Each endpoint
needs a stable host stream name and a buffer large enough for a full SDS
record and its header. Keep the endpoint table, buffers, session, and run
state alive until the runner returns. Call `app_params_set_hardware()` before
scheduler initialization. Bind the generated scheduler
entry points in `app_main()`, call `stream_run_app(app, service)`, then
uninitialize hardware after it returns. Hardware parameters can hold pointers
to the session and service objects.

For playback with recording, the sinks stamp each output with the last
timeslot published by the source and use its next release deadline for
write retries. Wire the graph so each recorder's firings have the intended
timestamp relationship to the source. For recording from a live peripheral,
omit the playback endpoint and set each sink's `period_ms` to the duration
of its block. Each recorder starts its timeslots at zero for each capture.
Set `recordOnly` on a recorder's `SdsSession::Endpoint` to open that output
only in Record mode. It defaults to `false`, which allows playback recordings.
Without SDS endpoints, hardware setup can leave the service null
and the runner starts immediately. The live source still has to provide the
types, rates, and channels required by the rest of the graph.

[Graph generator](../../stream_graph.py) · [DTLN graph](../../../projects/dtln_aec/app.py) · [DTLN application entry](../../../projects/dtln_aec/app_main.cpp)

## Continuous recording

Omit the playback endpoint to start the graph immediately, even if SDS USB
has yet to connect. `SDS_FLAG_START` with `SDS_FLAG_PLAYBACK` clear opens the
recorders and enables writes. Stopping closes the recorders after any
in-flight writes have returned. The live graph keeps running and retains
its FIFO and node state across captures. Idle sinks consume input without
writing. Active sinks attempt one write per record so SDS backpressure
cannot stall the live graph. The timeslots retain gaps when records are
skipped.

## Record and Playback with the same graph

Keep the session's playback endpoint and set
`SdsRunService::Config::allowLiveRecording = true` when the graph uses
`SDSCamera` or `SDSMicrophone`. The service waits for a host command. Playback
opens the input recording and uses its timestamps. Record opens the selected
outputs and takes input from the live source. The runner parks the graph at the
end of either run and resets the graph before starting the next run. Generate
the graph with `run_control=True` and pass the same run state to the runner
and session.

- `SDSCamera("capture")` accepts the same `kDo` requests as
  `SdsPictureSource`. Populate the typed layout in its generated settings and
  supply the camera and session through `hw_`. The recording and live camera must have matching
  format, dimensions and stride. Initialize the camera without speculative
  capture so the first frame belongs to the current recording. The first
  captured frame has timeslot zero. On Playback EOF the camera source
  requests graph completion. Its second output publishes playback status.
- `SDSMicrophone("microphone", samples, sample_rate=rate)` produces mono
  signed 16-bit PCM. Supply the session and microphone input through `hw_`.
  The project provides the hardware block size and the start, read and stop
  functions. Start must prepare a fresh capture. Stop must release the device
  and discard queued hardware samples. The node discards its partial block
  when parked and calculates timeslots from the sample count starting at zero.

Point both the source and sinks at the same session. Use a typed picture
sink's `preserve_source_timeslot=True` setting to keep the camera timeslot. An audio sink
with `period_ms=0` uses the microphone timeslot. Set an explicit period when
one sink write represents a different number of samples than one source firing.
Use a separate named output endpoint to save live input for subsequent replay.

## What `run_control` enables

`run_control` is an optional argument to the graph generator `mk_app()`.
It defaults to `False`. With `run_control=True`, the generator adds the
`appParams.run_` pointer and enables scheduler checks that use a shared
`StreamRunState`. A node that declares `needsStreamRunState` receives
its own pointer independently of the scheduler checks.

| Feature | Scheduler behavior |
| --- | --- |
| `stream_request_pause()` | With shared run state, stop before the next node fires. The RTOS parks the workers so the controller can reset and resume the graph. |
| `stream_request_finish()` | Stop at the next iteration boundary and mark the run as gracefully complete. The common runner can then drain pending output before the RTOS parks the event worker. |

Pass the **same** `StreamRunState` to `app_params_set_run_state()` and
`StreamApplication::run` before starting the graph. If it uses `SdsSession`, give
the session that state too. The SDS source marks `endOfInput` there when it
sees `SDS_EOS`, allowing the runner to recognize clean completion and drain
outputs. The argument applies to any dataflow graph using the shared
scheduler configuration, including a microphone graph. SDS transport
selection and initialization are handled by hardware setup.

[Scheduler checks](../../stream/app_config.hpp) · [Run state](../../stream/StreamRunState.hpp) · [Runner API](../../stream/stream_init.hpp)

## Transition between patterns

1. The hardware service prepares the first pattern before the workers start.
   On later patterns it prepares new endpoints while the existing graph is
   parked. `SdsSession::startPattern()` opens the streams and resets shared
   playback timing. If an open fails partway through, the session attempts to
   close the handles that opened successfully.
2. At `SDS_EOS`, `SdsSource::run()` sets `StreamRunState::endOfInput` and
   returns `CG_STOP_SCHEDULER` before advancing its output FIFO. The generated
   schedule exits before the next node. For graceful completion, the common
   wrapper first starts all participating `DrainableStreamOutput` nodes, then
   waits for their bounded completions while event dispatch is still active.
   DTLN uses this step for speaker playback and final LCD presentation.
3. The CMSIS-RTOS runtime pauses the event queue and runs node pause hooks. It
   reports `kStopGraph` and acknowledges the pause. The runner waits for that
   acknowledgement and clears remaining queued events before calling the
   hardware service to finish the pattern. The pattern controller uses this
   acknowledgement as its boundary for closing the handles.
4. `SdsSession::finishPattern()` closes the recorders before the input stream.
   It clears `SDS_FLAG_START` only after closing succeeds. A failed close
   retains its handle for retry. This ordering lets the SDS host flush each
   capture and advance its playlist.
5. The runner resets the private state of identified nodes that implement
   `ResettableStreamState`. It calls the SDK resume function, which resets
   the FIFOs and calls node resume hooks. The existing nodes and worker
   threads handle the next pattern. The first firing waits until both
   workers acknowledge resume, so an empty pattern can finish immediately.

An external cancellation can request a pause at the next node boundary
through `stream_request_pause()` or the hardware service's `poll()` result.
For an explicit graceful finish of a runner-controlled dataflow graph, use
`stream_request_finish()` to finish at an iteration boundary. For a healthy
pattern transition, the runner handles the stop-to-pause path and reuses
the graph. The service closes endpoints on the application thread once
workers are parked or joined. The runner joins workers before releasing
scheduler resources during teardown.

EOF establishes that the input stream is exhausted. The schedule determines
whether all input has reached every sink at that point. DTLN reads its next
record at the start of each hop, after the previous hop reached the sinks.
Reblocking, algorithmic delay, and trailing samples may require input padding
or application-specific processing to finish the last output. Output drains
handle samples and events the graph has already produced.

[DTLN pattern sequence](../../../projects/dtln_aec/documentation/SDS_TESTS.md) · [RTOS stop and resume implementation](../../../thirdparty/CMSIS-Stream/platform/cmsis_rtos_runtime/stream_runtime_init.cpp)

## Audio with explicit stream handles

Applications that manage handles directly select `direct=True` and supply
the open handles in their generated node settings. Audio nodes also share
the timing object. Use `bindStream()` while workers are parked. EnCodec
uses direct audio nodes, and SPAN uses direct picture and event nodes.
Session-backed descriptors set the shared-session generator flag.

[Audio source](SdsSource.md) · [Audio sink](SdsSink.md) · [EnCodec example](../../../projects/encodec/app.py)

## Picture playback and recording

Use `SdsPictureSource` to replay frames on the event thread.
`SdsPictureSink` records typed image events with a configured image format.
For direct replay and capture of timestamped buffers, connect the source's
opaque picture output to `SdsEventSink`. The two parameter names below refer
to C++ objects visible to the generated scheduler.

```python
from cmsis_stream.cg.scheduler import Graph
from common.nodes import SdsEventSink, SdsPictureSource

graph = Graph()
replay = SdsPictureSource("replay", direct=True, identified=True)
record = SdsEventSink("record", direct=True)
graph.connect(replay["oev0"], record["iev0"])
```

| Port or event | Purpose |
| --- | --- |
| Source `iev0` with `kDo` | Request one picture record. |
| Source `oev0` and sink `iev0` with `picture(uint32_t timeslot, BufferPtr pixels)` | Transfer one picture and its recorded timestamp. The sink preserves the incoming timeslot. |
| Source `oev1` with `pictureEnd` | Notify the controller that playback reached EOF. |
| Source `oev1` with `pictureError(status)` or `pictureDropped(status)` | Report a fatal source error or a recoverable dropped picture. The source also delivers these two statuses to the application handler. |

### Set up streams and buffers

Initialize the transport and open the required SDS streams before initializing
the graph. Supply the input handle and image pool in `SdsPictureSourceDirectSettings`,
and the output handle in `SdsEventSinkDirectSettings`. Set the source's `pictureBytes`
and the sink's `recordBytes` to the pixel payload size. The producer, consumer, and
host format must agree on pixel format, dimensions, and stride at that
endpoint. Size each SDS stream buffer for a complete record and its header.

The source reads the pixels directly into an RTOS memory-pool block of at
least `sdsPicturePoolBlockBytes(pictureBytes)` bytes. The event's
`BufferPtr` returns that block to the pool after the final reference is
released. Size the pool for the maximum number of queued or retained pictures,
plus one reserved discard block when using `SdsPictureOverflowPolicy::Skip`.
The sink writes from the event's existing buffer under a shared lock.

### Drive playback and finish a capture

Start the playback controller after the graph is ready. Issue `kDo` requests
from a timer or a controller thread at the desired playback rate. Keep one
request outstanding until its picture or status arrives, and clear the pending
request if the event queue rejects it. `playback.framesPerSecond` validates the incoming
SDS timeslots. The controller's request cadence determines playback speed.
Use `playback.timeoutTicks` for picture read retries and `recording.timeoutTicks`
for picture write retries. The opaque event sink uses `timeoutTicks` directly.

The [replay clocks](../c/sds_nodes/SdsReplayTiming.hpp) own picture read
stamps, timestamp validation, and audio and picture release timing.
[Transfer deadlines](../c/sds_nodes/SdsTiming.hpp) handle bounded retries.
The [capture and recording clocks](../c/sds_nodes/SdsCaptureTiming.hpp)
derive live timeslots from samples or capture ticks and reset their origin
when a recording changes.

Route `replay["oev1"]` to the playback controller's status node. On
`pictureEnd`, stop requesting frames, allow pending picture writes to finish,
and have the application thread stop or pause the graph before closing the
capture stream. On `pictureError`, signal the application thread to handle the
failure. A `pictureDropped` status frees the controller to issue the next
request. Keep the pool alive until queued events and retained `BufferPtr`s
have been released, including references that outlive the graph.

The picture constructor path uses explicit handles and an event controller.
For a new input or output handle, construct the picture nodes with the new
parameters. In an event-only application using the common runner, the
controller turns `pictureEnd` into an application stop or pause request.
`run_control` governs dataflow boundaries, so it is optional for picture-only
graphs.

[Picture source design](SdsPictureSource.md) · [Picture sink design](SdsPictureSink.md)

## Validation

The SDS node host tests cover playback pacing, retry deadlines, multiple
recorders, record-only timing, FIFO commit behavior, and close retry. They also
cover picture event wiring, timeslot and payload preservation, EOF and dropped
picture notifications, and pool block release after the last reference. The
DTLN runner host tests cover consecutive patterns, an empty pattern, node
and FIFO reset, graceful finish, and final speaker and LCD output. For a
board demo, validate the actual transport separately. Check that each
capture flushes before the host advances and that a graph configured without
SDS starts from its own peripherals.

[SDS node tests](../../../tests/test_sds_nodes.cpp) · [DTLN runner tests](../../../tests/test_dtln_stream.cpp) · [USB replay procedure](../../../projects/dtln_aec/documentation/SDS_REPLAY.md)
