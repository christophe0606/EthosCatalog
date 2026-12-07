---
name: cmsis-stream-graph
description: This skill must be used to create new graphs for CMSIS Stream.
---

# CMSIS Stream graph

A CMSIS Stream graph is a collection of interconnected nodes that define the flow of data and events within a system. It allows users to visually design and manage the relationships between different components, facilitating the creation of complex processing pipelines.

The graph is defined in Python and the python script when run will generate C++ source files and headers that must be built into the project.

The philosophy of the CMSIS Stream dataflow graph is that by giving the amount of samples produced on a port or consumed on a port, CMSIS Stream will able to size the FIFO and schedule the nodes in an optimal way.
For instance, you can connect a node producing 128 samples to a node consuming 256 samples.

As consequence, it is often better to expose block of samples rather than block datatypes on CMSIS Stream I/O ports. Instead of sending one block of 128 samples it may be better to expose that the output produce 128 samples.

It depends on the graph and the node to be connected. But a node that produces samples datatype is more flexible and can be reused in more context since it allows to connect node with different producing / consuming rates.

On the other hand, if the schedule length computed by CMSIS Stream is very big it indicates that the consuming rates are really not compatible (like coprime rates) and thus the nodes may have to be reworked.

## Generated C++ Source Files and Headers

Build the generated files against the project's CMSIS Stream pack and RTOS
runtime. Keep RTE configuration files as thin includes of shared configuration
where the projects use the same runtime. Put generated graph bindings and
peripheral selection in the owning project.

## Python description

Keep the graph description in the project directory, runnable from both that
directory and the repository root. In EthosCatalog, use the shared
`configuration()` and `mk_app()` helpers from `common.stream_graph`. They set
synchronous scheduling, node identification, FIFO memory optimization, and
the repository naming conventions for `scheduler_app` and `AppParams`.

```python
mk_app(
    graph,
    PROJECT / "generated",
    globals={"AUDIO_SAMPLE_RATE": sample_rate},
    runtime={"CMSISSTREAM_EVENT_QUEUE_LENGTH": queue_length},
    config=configuration(),
    run_control=True,
)
```

Enable `run_control` for a graph that supports external node-boundary pause,
graceful finish at an iteration boundary, or per-iteration timing. Set
`appParams.run` and `StreamApplication::run` to the same `StreamRunState`.

## AppNodes.hpp

The files `AppNodes.hpp` is generated in the project from the list of nodes in the graph after the `computeSchedule` step.

As a convention, we assume that if a node object as a python property `folder` then it is a node provided by this solution and such should be included in `AppNodes.hpp`
If the node does not have this property, then it is a default
CMSIS Stream node and does not need to be included in `AppNodes.h`

## app_config.hpp

Generated schedulers include the shared scheduler configuration. Preserve
the RTOS pause and stop checks in `CG_BEFORE_NODE_EXECUTION` and the FIFO
buffer alignment required by memory optimization. Use the shared
`CG_APPLICATION_BEFORE_NODE_EXECUTION` extension point when an application
needs a node-boundary check. The common run-control hooks already process
pause and finish requests and can record completed-iteration timing.

Keep scheduler settings in generated configuration. Put runtime pool sizes,
queue sizes, and priorities in the generated `stream_settings.h` as consumed
by `stream_runtime_config.hpp`.

## Generated application parameters

The graph generator writes `app_params.h` and `app_params.c`. A node that
declares `params` gets a parameter structure. A node that declares
`needsHardware` gets a `HardwareParams hw_` member in that structure. A shared
peripheral can use `AppParams.hardware` through the generator's shared-hardware
option. The SDS audio nodes use this path for `params->hardware.sds`.
`app_params_set_hardware()` populates both kinds of hardware bindings before
scheduler initialization. With run control enabled, set `appParams.run`
separately. Graph constants and feature flags are generated in `app_sizes.h`.

## hardware_params.h

Define the interface to initialize the hardware on a platform.
It is project specific because we do not want to enable all hardware peripherals.

callbacks in the struct should be avoided. If it cannot be avoided, a detailed explanation of why it cannot be avoided mut be generated.

An example:

```c
#ifndef HARDWARE_PARAMS_H
#define HARDWARE_PARAMS_H

#include <stdint.h>
#include <stddef.h>

#define HARDWARE_MICROPHONE_FRAME_EVENT (1U << 0)
#define HARDWARE_MICROPHONE_OVERFLOW_EVENT (1U << 1)

typedef struct {
    void *microphone_stream;
    void *microphone_event;
    int32_t microphone_sample_rate;
    int32_t microphone_num_channels;
    const uint8_t *model_weights;
    size_t model_size;
} HardwareParams;

int hardware_params_init(HardwareParams *params);
void hardware_params_uninit(HardwareParams *params);
int hardware_audio_pause(HardwareParams *params);
int hardware_audio_resume(HardwareParams *params);

#endif /* HARDWARE_PARAMS_H */
```

The `HardwareParams` is project specific because it may contain only a subset of all peripherals : only the ones
needed by the project. But for a given board, each peripheral should be described in the same way in different 
projects. We want to be able to reuse nodes between projects. 

The API to init and uninit are always present.

Other API may be node specific. For instance, with an audio node implementing the context swwitch protocol to switch between two graph, there may be the need to pause / resume the audio.

Initialize peripherals in the project's `hardware_params.c` or
`hardware_params.cpp` and expose the setup and teardown API through
`hardware_params.h`.
Each project may need a different set of hardware peripheral.

The hardware_params.h struct generally contains the data and pointers
required to interact with the peripherals. Those
peripherals are initialized by hardware setup before the CMSIS Stream nodes
use them.

Important:
hardware_params is for init / uninit / reset / pause / resume / enable / disable of peripherals but not
to implement the features which are implemented in the CMSIS Stream 
nodes. In short, it manages the lifecycle but does not implement the features that rely on the peripheral.

## hardware_params.c

It implements the interface and initialize the hardware.
It can also (by relying on a cpp file_) get a pointer to an embedded module to initialize a field of
this hardware structure. The reason why the embedded module is in the hw_ field is because the module may contain several networks used by different nodes.
So it is an initialization that cannot be done in a specific node.

# RTE files

RTE includes files that provides the customization of the CMSIS Stream runtime

Those files are

## stream_runtime_config.hpp

This can be copied from the RTE. It contain configuration values (pool size, priorities etc ...)
Default values are generally ok.

## Identified node interfaces

Use the shared `cstream_node.h` and `IdentifiedNode.hpp` when the project uses
the common runner. Mark nodes with `identified=True` when the runtime needs to
look them up for lifecycle operations. `createStreamNode()` exposes the
optional C tables for C++ nodes implementing `ContextSwitch`,
`ResettableStreamState`, or `DrainableStreamOutput`. The tables expose
pause and resume, reset of private state, and bounded output drain.

## Application lifecycle

In `app_main()`, initialize hardware, populate generated parameters, bind
the generated scheduler functions in a `StreamApplication` descriptor, call
`stream_run_app()`, and uninitialize the hardware after it returns. Keep the
typed adapters for scheduler initialization and node lookup with those
bindings. In EthosCatalog, `common/stream/stream_init.cpp` implements the
runner and uses the SDK's `stream_runtime_init.hpp` lifecycle API for
runtime memory, worker startup and teardown, and resume. A graph without
a hardware service starts immediately. A configured service can prepare,
poll, and finish successive runs on the application thread.

For a pattern transition, wait for the workers to park before closing
endpoints, clearing stale events, or resetting private node state. Resume
through the SDK so it resets FIFOs and invokes the node resume hooks. The
generated initializer establishes the initial FIFO state.

## SDS audio integration

Use the shared-session constructors for `SdsSource` and `SdsSink` when using the
common runner. Configure an optional named playback stream and the named
recorders in hardware setup. Give each recorder a distinct zero-based index
and a buffer that holds at least one complete record plus its header. For
recording without playback, set a positive `period_ms` matching each
recorder's block duration. The graph generator exposes feature flags
`STREAM_APP_USES_SDS_SESSION`, `STREAM_APP_USES_SDS_PLAYBACK`, and
`STREAM_APP_USES_SDS_RECORDER` for optional hardware setup.

Use one `StreamRunState` for the session, app parameters, and runner. With a
shared session, the source marks end of input on `SDS_EOS` and returns
`CG_STOP_SCHEDULER` before committing another block. The runner can drain
already-produced output while the event worker is active. The RTOS then
parks both workers. The hardware service waits for the runner's park
acknowledgement before closing recorders and playback, and opens the next
pattern while the graph remains allocated. An extra external pause during
that stop sequence can wait for an acknowledgement the runtime has consumed.

The source owns dataflow I/O and pacing. The session owns stream handles.
Hardware setup initializes the transport and its service owns host polling
and pattern policy.
A graph without shared SDS endpoints can skip SDS hardware setup and run with
a null service. Picture endpoints use event-driven requests and explicit SDS
parameters, with their event controller managing the stream and pool lifetime.

# Styling

The graph generation is also generating a `.dot` file that cab be processed with graphviz dot command to generate a `.png` or `.pdf` representing the graph.

The graph style can be customized.

Look at the file `style.md` to know how to customize the style of the graphical representation of the graph.

