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

Enable `run_control` for a graph that supports external node-boundary pause
or graceful finish at an iteration boundary. Pass the same `StreamRunState`
to `app_params_set_run_state()` and `StreamApplication::run`.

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
pause and finish requests.

Keep scheduler settings in generated configuration. Put runtime pool sizes,
queue sizes, and priorities in the generated `stream_settings.h` as consumed
by `stream_runtime_config.hpp`.

## Generated application parameters

The graph generator writes `app_params.h` and `app_params.c` and defines the
global `AppParams appParams`. Every node's application-supplied parameters must
be stored in `AppParams`, including fixed settings passed at construction.
Each configured node gets one C-compatible struct as its constructor
configuration argument. Pass the whole node struct directly from the
scheduler's `AppParams *params`, for example `params->capture`. Keep C++
types and conversions inside the node implementation.
Never pass individual fields as separate configuration arguments.
Never pass or read standalone global or file-scope static settings, parameter
objects, or pointers to those objects. This rule also applies to raw C++
expressions passed through `addVariableArg()`.

Declare scalar settings in the node descriptor's `params` mapping. The
generator produces a member named after the node instance. Bind it inside the
descriptor with `self.parameters()`. Declare `needsHardware` whenever a node
needs hardware by default. Its generated member includes `HardwareParams hw_`.
The shared-hardware option uses the same spelling as `AppParams.hw_`.
Declare `needsStreamRunState` when a node needs the shared run state. Its
generated or shared C settings include `struct StreamRunState *run_`.
The generator adds a graph-level `appParams.run_` only when `run_control`
enables scheduler checks. The trailing underscores reserve these names
while leaving `hw` and `run` available as node instance names.
Hardware setup can own resources such as pools or sessions and supply their
handles through `AppParams`. Keep node settings in the node's member.

Declare defaults with attribute assignments such as `self.params.outputPool = None`
or assign a mapping to `self.params`. The generator infers `int32_t` and `float`
fields from numeric defaults. A `None` default declares a `void*` field
initialized to `NULL`. Use `params_c_types` to specify another C-compatible
type, including a more specific pointer type. Explicit pointer declarations
also work by type alone. Firmware startup assigns runtime handles before
scheduler initialization. Graph scripts
keep pointer values and type declarations out of node call sites.
Use `params_header` when the C-compatible struct is defined in a shared
header. Regenerate through `app.py`.

Call `app_params_set_hardware()` to populate hardware bindings. Call
`app_params_set_run_state()` when run control is enabled or a node declares
`needsStreamRunState`. It populates every declared `run_` binding. Fill
any remaining runtime fields before scheduler initialization. Define topology, port types, and
sample counts in the graph description. The scheduler provides FIFO and event
queue arguments. Graph constants and feature flags are generated in
`app_sizes.h`.

For every supported graph variant, inspect the generated `AppParams` members
and constructor calls in `scheduler_app.cpp`. Verify that each configured
node receives one struct and that startup provides the expected field values.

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

Between graph runs, wait for the workers to park before releasing resources,
clearing stale events, or resetting private node state. Resume
through the SDK so it resets FIFOs and invokes the node resume hooks. The
generated initializer establishes the initial FIFO state.

# Styling

The graph generation is also generating a `.dot` file that cab be processed with graphviz dot command to generate a `.png` or `.pdf` representing the graph.

The graph style can be customized.

Look at the file `style.md` to know how to customize the style of the graphical representation of the graph.

