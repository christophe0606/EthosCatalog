Reusable processing stages live here. Each Stream node owns its C backend
declarations in an `extern "C"` section of its C++ header, together with any
node-specific state types. The C implementation includes its owning header;
C++ runtime code is guarded so C compilation sees only that node's interface.
There is no public umbrella header exposing all processing functions. Audio
tests declare their required interfaces independently. Both templates use the
Stream wrappers rather than project-local raw processing declarations.

- `c/`: portable processing, CMSIS-DSP calls, and CMSIS Stream C++ wrappers.
  The Stream wrappers and their shared `NodeSupport.hpp` live beside the
  processing functions they call. The reusable microphone wrapper uses injected
  hardware callbacks and contains no board-specific code. CMSIS-DSP chooses its
  scalar or accelerated implementation at build time. `embedded_runtime.cpp`
  is necessarily C++ because EmbeddedModule is a C++ API; it has no board code.
- `helium/`: reserved for implementations that require Helium intrinsics.
  No node currently requires that restriction; the CMSIS-DSP build supplies
  acceleration on the M55 and remains usable on other supported cores.
- `alif_e8/`: PDM microphone, LCD, touch, pin, cache and power configuration.

The selected board layer supplies the board-specific driver interface and
hardware configuration. The DevKit-E8 microphone block size, LCD pixel count,
and driver declarations live in `board/DevKit-E8/board_nodes.h`, not in `common`.
Portable Stream wrappers receive their hardware callbacks and parameters from
the project adapter.

Common nodes must be reusable across projects; portability alone is insufficient.
The spectrum `LCD` and `SendToLCD` nodes live in
each template's `nodes_impl/`, alongside its model-specific `EthosGain`.
Spectrum rendering, animation, touch interaction and publication policy belong
to its project. The shared LCD driver only initializes the panel, presents
framebuffers and reports touch coordinates; it imposes no drawing or UI policy.

The project supplies model bytes and persistent method/scratch pools to
`initialize_runtime()` once. The returned module, its loader and allocators
live until reset. `runtime_memory_usage()` exposes allocator high-water marks
for the project benchmark. Only the application's audio thread calls `forward()` after
the startup self-test. Pool sizes and linker placement belong to each project.

DC removal, window multiplication, FFT and packed RFFT magnitude are separate
calls with caller-owned storage and no scheduling or UI state. Their
[CMSIS Stream wrappers](../stream/README.md) expose them individually in the
MRAM and OSPI graphs. The Stream sliding-buffer node builds frames directly in
its output FIFO and retains only the overlap between firings.

`window.c` uses CMSIS-DSP for Q15-to-float conversion, mean and offset for DC
removal, periodic Hann generation, and elementwise window multiplication.
Q15 conversion maps -32768 to -1 and 32767 to 32767/32768 exactly; this direction
requires no saturation. DC removal and window application support in-place
processing. Hann initialization returns the one-sided amplitude scale 2/sum(window).

`RFFTMagnitude.hpp` owns the packed-RFFT magnitude interface. Its Stream node
accepts CMSIS-DSP fast F32 RFFT output only: DC and Nyquist share the first
pair of floats. It is not a general complex-spectrum magnitude node.

The microphone is a single-consumer source of signed PCM blocks. Each project's
`app.py` generates `MIC_SAMPLE_RATE` and `MIC_BLOCK_SAMPLES`; its hardware adapter
passes both to `microphone_start_configured()`. The spectrum templates select
512 samples at 48 kHz; KWS selects 320 samples at 16 kHz. The portable
`MicrophoneSource` node is the same in all three graphs. The board driver supports
16/48 kHz and blocks up to the board's 512-sample capture capacity.
Both spectrum templates were rebuilt and run at 48 kHz after this change;
[microphone-rate-validation.json](../../documentation/microphone-rate-validation.json)
records their startup checks, live audio/LCD progress and zero error/drop counters.
Its interrupt handler reserves one ring slot for the next capture,
drops new blocks when full, and signals the audio thread. Per-block sequence
numbers identify discontinuities. PDM overflow powers down and restarts capture
in the consumer thread. The template graphs assume continuous input and do not
propagate discontinuity metadata or reset their sliding history on a gap.
KWS counts discontinuities and suppresses inference until a fresh full context
has replaced the affected history.

`MFCC.hpp` owns the portable MFCC backend interface and its Stream wrapper.
It uses CMSIS-DSP FFT, magnitude, multiplication and dot products with injected
window, mel and DCT tables and a configurable log floor. Working storage belongs
to the node; model-specific tables stay in the project. KWS uses `FLT_MIN` to
match ML Eval Kit; the stock `arm_mfcc_f32` uses a different floor.

The LCD takes two caller-owned, 32-byte-aligned RGB565 buffers in DMA-visible
SRAM. `lcd_present()` cleans the submitted buffer and waits for two scanline
events before the old front buffer can be reused. Only the LCD thread presents
and polls touch. `lcd_init()` runs before audio starts, serializing enclave
services and peripheral setup.

Image events carry `uint32_t format` and `BufferPtr image`. `ImageFormat.h`
defines the stable format IDs. `BufferEvent.hpp` defines the 32-byte header
followed by pixels in row order, with a byte stride, sequence and timestamps.
`buffer::receiveImage` checks the event's format tag, and `buffer::readImage`
validates the layout before exposing the pixels. `buffer::readBuffer` and
`buffer::writeBuffer` expose the full byte buffer for raw payload access.
Nodes that produce pixels receive a pool handle as an explicit node parameter.
Pass the same handle to producers that need the same block size, and size the
pool for their maximum simultaneous leases. `StreamBufferPool.hpp` returns
each block to its pool when the last buffer reference is released.

`CameraCapture` borrows the DevKit-E8 DMA buffer. Its custom deleter returns
the buffer to `CameraCaptureSession` when the last reference is released.
Object Detection requests another snapshot after LCD presentation. RetinaFace
enables prefetch, which starts after preprocessing has copied the letterbox
preview and released the raw frame. Each project records its own counters.

`SdsRunService` runs the host handshake and owns transport setup, pattern
open and close, and stop and terminate handling. Use it with `SdsSession`
endpoints and the graph's `StreamRunState`. A project supplies its stream
names and ring buffers, and overrides hooks for reset, per-pattern state,
diagnostics, or recovery. DTLN AEC uses the hooks for talk flags and speaker
recovery. RetinaFace configures the full-frame ring and picture pool and
retains its per-pattern statistics.
