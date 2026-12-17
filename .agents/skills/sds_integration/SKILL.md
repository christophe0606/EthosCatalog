---
name: sds_integration
description: Integrate the shared SDS implementation into a new EthosCatalog CMSIS Stream demo that replays or records audio, images, or timestamped results. Configure SdsRunService, SdsSession endpoints, SDS node parameters, and matching SDSIO host streams.
---

# Integrate SDS into a CMSIS Stream demo

## Choose the run mode

| Demo behavior | Service and graph setup |
| --- | --- |
| Host replay with optional output recording | Give `SdsRunService` a playback endpoint and zero or more recorder endpoints. The graph waits for host Playback and runs one pattern at a time. |
| Continuous live input with optional host capture | Pass `nullptr` for the playback endpoint and add recorder endpoints. Keep the live source in the graph. The graph starts immediately and keeps running when host Record opens or closes the streams. |
| Host chooses Playback or Record for each run | Keep the playback endpoint and set `Config::allowLiveRecording = true`. Use `SDSCamera` or `SDSMicrophone` to switch the input. The runner parks and resets the graph between runs. |
| Live demo without SDS | Use live peripheral nodes and pass a null service to `stream_run_app()`. |

## Bind the service and endpoints

1. In the demo's hardware setup, create a `SdsSession::Endpoint` for each stream. Supply `name`, `buffer`, and `bufferSize` in bytes. Leave `stream` null initially. Match the names in the SDSIO host configuration. Give each endpoint its own ring, large enough for its largest complete payload plus the SDS record header (two `uint32_t` fields). Allow extra capacity for refill or drain latency. USB chunking still requires room for the whole record in the ring.
2. Construct `SdsRunService(playback, recorders, recorderCount, config)` and call `init(&run)` from application-side hardware setup. Check for `SDS_OK` before taking `&service.session()`. The service owns the `SdsSession` and handles transport setup and teardown. Playback-capable setup initializes the transport up front. With no playback endpoint, it defers transport initialization to polling so live workers start without waiting for USB.
3. Put `&service.session()` in `HardwareParams.sds`. Managed SDS descriptors declare `needsHardware` and read the session through the generated `hw_.sds`. Every SDS node setting and resource handle comes through `AppParams`. Hardware setup owns the service, endpoints, rings, and pools. Give `app_params_set_run_state()`, `StreamApplication::run`, and `service.init()` the same `StreamRunState` when the graph uses run state. Nodes that declare `needsStreamRunState` receive it through `run_` in their own C settings. Enable `mk_app(..., run_control=True)` for scheduler pause or finish checks.
4. Call `app_params_set_hardware()` and populate any runtime SDS node fields in `appParams` before initializing the scheduler. Populate `StreamApplication` with the generated init, free, scheduler, FIFO reset, and identified-node lookup, plus the identified-node count and schedule length. Call `stream_run_app(app, &service)` on the application thread. Keep the run state, service, endpoint table, rings, and referenced handle slots alive until it returns. Then call `service.uninit()` and clear the demo's SDS pointers. Keep image pools alive until all queued and retained `BufferPtr` references have been released.

The graph generator emits `STREAM_APP_USES_SDS`, `STREAM_APP_USES_SDS_PLAYBACK`, `STREAM_APP_USES_SDS_RECORDER`, and `STREAM_APP_SDS_RECORD_ONLY` in `app_sizes.h` according to graph topology. `STREAM_APP_USES_SDS_SESSION` identifies graphs with session-backed nodes. Use the topology flags or selected variant to gate hardware setup.

On DevKit-E8, use `ARM::SDS@3.1.0` and the USB SDSIO layer in the demo build. Compile `SdsRunService.cpp` with the SDSIO client headers. Use the shared board SDS USB transmit wrapper with DMA-visible staging and the compiler's linker wrapping mechanism.

## Session and host control

`SdsSession` owns open handles and shared `SdsPlaybackTiming`. Each sink selects a recorder by zero-based table index. Set an endpoint's `requiredFlags` mask to open it only when all those bits are set at pattern start. Set `recordOnly = true` for recorder endpoints reserved for live capture, including the Record branch of a dual-mode graph. A sink's `setRecordingEnabled()` can suppress its writes while its stream stays open.

| `SdsRunService::Config` | Effect |
| --- | --- |
| `idlePollMs` (default `100`) | Interval between checks while a playback-capable service waits for the next host request. |
| `clearFlagsOnClose` (default `0`) | Extra host bits cleared with `SDS_FLAG_START` after close succeeds. |
| `retryOpenFailure` (default `true`) | In a playback-capable service, clean up a failed open and wait for the next request if cleanup succeeds. Set false to return the open error. |
| `playbackFlagSettleMs` (default `0`) | Wait and exchange flags after opening playback input and before selecting recorders. Set it when recorder masks depend on asynchronous SDSIO playlist-step flags. |
| `allowLiveRecording` (default `false`) | Accept host Record alongside Playback when the graph can switch to live input. |

- A playback-capable service prepares each run before worker start or while workers are parked. `SDS_FLAG_ALIVE` and `SDS_FLAG_START` authorize the run, and `SDS_FLAG_PLAYBACK` selects replay. The session resets timing, opens playback input first, then opens selected outputs. A partial open attempts cleanup.
- Keep host polling and pattern policy on the application thread through the service and runner. Graph workers transfer records. Session-backed audio nodes resolve the current handles for each block. Picture playback uses the bound handle or handle slot, or the session handle for `SDSCamera`.
- At clean session-backed dataflow EOF, `stream_run_app()` drains participating outputs while event dispatch is active, then waits for the workers to park. This drain requires `CG_STOP_SCHEDULER`, `endOfInput`, and a clear `stopRequested` flag. Let the runner handle EOF. `stream_request_pause()` returns immediately and can suppress the drain if it sets `stopRequested` before the runner checks it. Leave RTOS park acknowledgements to the runner.
- For runs managed by a playback-capable service, the runner clears stale events after the park acknowledgement and calls `finishRun()` once workers are parked or released. The session closes recorders before playback so the host can flush captures before advancing. A failed close retains its handle for retry. Between successful patterns, the runner keeps the graph and workers allocated. The service opens the next pattern while parked, then the runner resets identified `ResettableStreamState` nodes and resumes through the SDK, which resets FIFOs and calls the node resume hooks.
- In a continuous record-only session, `SdsRunService::poll()` opens and closes capture streams while the live graph continues. `SdsSession::recordingWrite()` guards an in-flight write. Close disables admission of new writes and waits for admitted writes to return. Idle sinks consume or release their inputs. Active live sinks make one attempt per record, so backpressure may leave timestamp gaps while the graph continues. FIFO and node state persist across captures.
- Use the service hooks for demo-specific handling. `onHostFlags` observes exchanged flags. In a playback-capable service, `onRunStarted` can reset per-run statistics, `onRunFinished(result, closeStatus)` can log the parked run's result, and `runResult` can decide whether to prepare another run after a successful close. Check `lastSdsStatus()` on a node to diagnose transfer failures or backpressure.

## Configure the graph nodes

Import the graph nodes from `common.nodes`. `SdsAppParams.h` defines their C settings structs. SDS records contain raw payload bytes with size and time framing. Match the host's type, byte order, channel or image layout, and millisecond timeslots to each endpoint.

Instantiate SDS nodes with their instance name and any port or settings
options. Each descriptor uses `self.parameters()` so the scheduler passes
one C-compatible settings struct directly to the constructor. Use
`direct=True` for an application-managed
stream and populate the node's handle fields before scheduler initialization.

### Dataflow blocks and audio

Use the default session bindings with the common runner. The descriptors put
the scalar values supplied by the graph in the generated node members and
bind the session through `hw_.sds`.

- Use `SdsSource(name, type, samples, sample_rate=..., frames_per_record=...)` on dataflow port `o`. Each firing reads `samples * sizeof(type)` bytes. `samples` counts all values and `frames_per_record` counts samples per channel. The frame count must divide the sample count, and the period must be a positive whole number of milliseconds and RTOS ticks. The source validates the timeslot step and paces the graph. A stereo 16 kHz block of 128 frames uses `samples=256` and advances by 8 ms.
- For fixed-size records at variable intervals, use `SdsSource(name, type, samples, max_gap_ms=...)` with a positive cap in place of the rate and frame arguments. It preserves the recorded timeslots and caps the wait between releases. `SdsSourceRecordedSettings` also exposes `readTimeoutMs` (default `2000`) and `writeTimeoutMs` (default `500`) for the read and downstream write windows.
- Use `SdsSink(name, type, samples, recorder=..., period_ms=...)` on dataflow port `i`. In replay it uses the source's latest `timing.timeslot` and retries through `timing.nextReleaseTick`. For an enabled playback or direct-handle sink that is writing, advance the input FIFO only after SDS accepts a full record. A disabled sink or an unselected playback recorder still consumes its input. Schedule each write after its intended source block. For continuous live recording, set a positive `period_ms` matching the sink block duration. The sink starts at zero for each capture and advances even if a write is dropped. In dual-mode live microphone recording, `period_ms=0` uses the source timeslot. Use an explicit period if the sink writes a different block duration.
- With `direct=True`, initialize the source and sink node members' `stream` and `timing` from the open handles and their shared timing state. Supply `sample_rate` and `frames_per_record` to the source descriptor. Open direct handles before scheduler initialization and call `bindStream()` only while parked. Use the session constructors for host-managed runs.
- When `SdsSource` gets `SDS_EOS` from `sdsRead()`, it returns `CG_STOP_SCHEDULER` before advancing its output FIFO. It marks `endOfInput` in the shared run state when it uses a session. The scheduler exits before the next firing. Verify the schedule has already delivered the final block to its sinks. Reblocking or an algorithmic tail may need padding or explicit final processing. Output drain handles buffers the graph has already produced.

### Picture replay

`SdsPictureSource(name, identified=True)` reads one record on `iev0` per `kDo`. Populate its `AppParams` member before initializing the graph.

| Parameters | Set them for the endpoint |
| --- | --- |
| Stream and stop state | The default binding takes the playback handle slot from `hw_.sds` and the stop flag from `run_`. The service opens the first handle before node init and updates the slot while parked. With `direct=True`, fill `stream` for a fixed handle or `streamHandle` for a slot. Keep the source identified for timestamp reset between patterns. |
| `pool`, `pictureBytes` | Supply a CMSIS-RTOS2 memory pool and exact payload size. Allocate blocks of at least `sdsPicturePoolBlockBytes(pictureBytes, format)`. Allow for every queued or retained frame, plus a reserved discard block with `Skip`. |
| `format`, `width`, `height` | Set the image layout for typed `kValue(format, BufferPtr)` events on `oev0`. The replay header uses packed stride `width * bytesPerPixel(format)`. With `IMAGE_FORMAT_UNSPECIFIED`, `oev0` sends `picture(timeslot, BufferPtr)` with opaque bytes. |
| `timeoutTicks` | Bound read retries in RTOS ticks. Zero makes one attempt. |
| `framesPerSecond`, `maxGapMs` | With `maxGapMs=0`, the `kDo` cadence sets playback speed. Nonzero fps validates intervals from the floor to the ceiling of `1000 / fps` milliseconds. Zero fps checks timestamp order. For recorded-time pacing, set a positive `maxGapMs`, leave fps zero, and request the next frame after the current one is handled. |
| `overflowPolicy`, `statusHandlesErrors` | `Fail` is the default. `Skip` permits drops on pool or queue exhaustion and excessive fixed-rate timestamp gaps. Leave `statusHandlesErrors` false unless a status consumer takes responsibility for propagating fatal errors. |

Start requests when the graph is ready. Use a frame clock or controller with one request outstanding at a time. Clear its pending state when a picture or status completes the request or when enqueue fails. For session-managed event-only replay, connect source `oev1` to `SdsPicturePlaybackStop` on `iev0` so `pictureEnd` marks completion and asks the runtime to park. Stop issuing requests on EOF or fatal `pictureError`. Treat `pictureDropped` as recoverable. Keep the relevant stream handles valid while the event worker can still transfer records. Keep the pool alive through source teardown, including release of the `Skip` discard block, and until the last outstanding picture buffer is released.

### Picture and event recording

| Sink | Event and parameters |
| --- | --- |
| `SdsPictureSink(name, frame_done=...)` | Accepts typed `kValue(format, BufferPtr)` on `iev0`. Set its generated `format` and `pictureBytes` to match the pixels. It writes the pixel payload. Replay preserves the input image timeslot. Use `preserve_source_timeslot=True` to preserve it during live capture for alignment with other streams. |
| `SdsEventSink(name, block_done=...)` | Accepts `(uint32_t timeslot, BufferPtr payload)` on `iev0`, including opaque replay pictures or timestamped inference results. It preserves the incoming timeslot. Set its generated `recordBytes` to enforce a fixed payload size or leave zero to use each buffer's size. |

For either sink, supply `recorder` in the descriptor to select the session's recorder. With `direct=True`, fill the generated `stream` with the open handle. Use `timeoutTicks` for bounded playback or direct write retries. Live session writes make one attempt. Enable `frame_done` or `block_done` to expose `oev0` with `kDo` after handling an input, including while idle. Use this feedback when the sink drives the next capture.

### Sources that switch between live input and replay

- `SDSCamera(name)` binds `hw_.sds`, `hw_.camera` (`CameraCaptureSession*`), and `run_` automatically. Set the generated picture fields and use the picture source's `kDo` and status wiring. Camera and replay must share a typed format, dimensions, and stride. Start capture on demand so the first frame belongs to the current run. The first live frame has timeslot zero.
- `SDSMicrophone(name, samples, sample_rate=...)` binds `hw_.sds` and `hw_.microphone` (`MicrophoneInput` with hardware block size and start, read, and stop callbacks). It produces mono signed 16-bit PCM. Match replay and live sample rate and block size. Start fresh on each capture and discard queued hardware samples on stop. The node derives live timeslots from the sample count.

## Verify the integration

- Inspect the generated constructors for each supported graph variant. Verify that the node settings and resource handles, including the picture and event parameter expressions, come from `AppParams`.
- List the endpoint names in the host `.sdsio.yml` and provide matching `.sds.yml` metadata and fixtures. Compare captured record counts, payload sizes, and timeslots with the graph schedule and fixture. Verify layout and timestamp alignment across related streams.
- Run consecutive playback patterns and check fresh timing and state, clean EOF, and capture flush before advancement. For continuous recording, verify startup without a host, repeated Record/Stop without graph reset, and continued live processing under backpressure. Exercise both modes when the host can switch the input.
- Verify USB on the intended demo target. For an SDS-free variant, check startup with its live peripherals.

## vscode integration

Generate the configuration files so that the user can do a replay from vscode SDS extension.
If record is also supported by the demo with perhaps a different record graph, then generate a different SDS configuration for vscode recording.

Use filenames that Arm SDS for VS Code can discover. The extension expects
the last segment before `.sds` or `.p.sds` to be a decimal number. Keep the
stream name before the first dot and use that name for its `<stream>.sds.yml`
metadata in the playlist's `metadir`.

- Use a quoted numeric playlist label such as `"0"` for a simple fixture.
  This gives names such as `Image_In.0.sds` and `Image_Out.0.p.sds`.
- End descriptive labels with a numeric segment, for example `dense.0`.
  Generate the input as `Image_In.dense.0.sds` and use `labels: [dense.0]`
  in the playlist. The server uses the same label for the recorded output
  `Image_Out.dense.0.p.sds`.
- List raw image streams with `view: image` and provide image metadata for
  both playback and recorded streams. Check both files from their stream
  groups using **Open Media Viewer** in the SDS view.
