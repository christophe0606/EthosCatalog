---
name: update
description: Update an existing project
---

The skill describes what to do when the user ask for an existing project to be updated.

There may be several reasons why a project needs to be updated:

* Compilation tools have changed. So rebuilding the networks and projects may give better results
* The agents may have new guidance and constraints
* The skills may have been updated with new constraints and rules

# Plan of action 

When the user asks to update a new network and gives a project name, you should do:

* Check that the project folder exists. If it does not exist, stop here and return an error.
* Create a .flow folder in the root project folder if none exists. 
In the .flow folder, create a new subfolder, if none exist for the selected project, that will be used for the work and used to save markdown reflecting the state of the work, remaining work to do, problems found. If a folder already exists for the selected project, then use this folder.
The path to this folder will be communicated to each agent at each step
After each step, save a CHECKPOINT.md in this folder that describes where we are, what remains to be done, what is the long term goal. CHECKPOINT.md are never saved in the project folder.
For all next steps, when you launch an agent, explain that it is for an update of an existing project.
* Launch the converter agent to check if new conversion is needed. Current network may have to be regenerated because compilation tools have changed. The network partionning may have to be redone because
in previous release it was not done by executorch. 
* Once the conversion is successful, if anything was changed by the conversion step, launch the benchmarking agent with the
PTE and exported method names. Benchmark each method independently and record
its configurations in `benchmarks.networks` in the project's `model/benchmark.yml`.
Benchmark again what was changed by the conversion step.
* Give the coding agent the inference times for each PTE and method. Include
any measured end-to-end timing and its scope so the agent can plan scheduling.
The coding agent may have to change the demo if benchmarking has strongly changed. Other reasons for reworking the demo : integration rules for CMSIS Stream graph have changed (for instance related to peripheral lifecycle management), rule for CMSIS Stream nodes have changed, new constraint for memory buffers with CMSIS Stream, new SDS integration rules, stream_init is now common to all 
projects and defined in common\stream etc ...
* When updating a CMSIS Stream demo, have the coding agent audit node
  configuration for every supported graph variant. Trace constructor
  arguments from the graph and node descriptors through the generated
  scheduler to `AppParams` and startup. Look for standalone global or
  file-scope static parameter objects, nodes that read global settings
  directly, fixed settings passed as constructor literals, and node
  settings split across multiple constructor arguments. Move those
  settings into generated per-node `AppParams` members and bind them through
  the scheduler's `AppParams *params`. Supply shared resource handles
  through the generated `hw_` binding. Bind per-node `run_` fields using
  `app_params_set_run_state()`. Update shared node descriptors to pass one
  C-compatible configuration struct through `self.parameters()` and have
  the node read its fields internally. Preserve defaults, resource lifetimes, and
  behavior across runs. Follow the graph and SDS
  skills for typed parameters and repository approval rules for restricted
  source edits. Remove obsolete declarations and definitions, regenerate
  via `app.py`, and verify the generated bindings and build for each
  supported variant.
* Launch the review agent with the last checkpoint file.
When updating a project, the review should check if the
implementation and networks are following the rules defined in the agents and the skills to detect anything that needs to be updated.
For each supported CMSIS Stream graph variant, have the review agent inspect
the Python descriptor, generated constructor call, and node implementation.
Verify that each configured node receives exactly one C-compatible configuration struct
from its `AppParams` member and reads its settings and resource handles
from that struct. FIFO and event queue arguments are scheduler wiring.
Check that startup supplies the expected field values. Record split
configuration arguments, C++ parameter types, or generated adapters that
bypass the C struct in the review findings.
If the review agent finds no problems, consider the goal is reached. Otherwise, according to the problems found, you may have to restart the coding step,conversion step and benchmark steps with the feedback from the review.
Run the final release version of the project on the board and let it run. 
9 - Document all the findings in project folder : problems found during quantizations, performances issues, Ethos crashs etc ...

If the step converter or the step benchmarks are failing then we consider that the network cannot be ported to Ethos and the reason should be clearly documented in the project folder.

The first time you build a new project you need to do a rebuild to ensure there is nothing remaining from a previous build.
Make sure to clean the build directory before starting the rebuild to avoid any conflicts or leftover artifacts.

The main session dispatches top-level stages. Collect each stage agent's
result and close its thread before spawning the next stage. The coding
agent may dispatch node_reuse and node_coding, one helper at a time. Coding
collects and closes each helper before spawning the next or returning to
the main session.
