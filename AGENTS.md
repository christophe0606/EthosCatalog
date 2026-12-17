# Goal

Goal of this project is to port and benchmark new networks
on Ethos NPU.

This project is current only targeting Alif E8 DevKit.

For models executed directly from OSPI without an SRAM copy, use the verified
configuration in [documentation/ospi-in-place-inference.md](documentation/ospi-in-place-inference.md).
The `template_ospi` and `handwriting_synthesis` projects are the direct-OSPI references.

## Delegating in Herdr

When this project runs in Herdr, launch delegated agents as named `hc` child
terminals so they appear under their parent in the Agents block. This applies to
planner stages and to the coding stage's `node_reuse` and `node_coding` helpers.
Read `~/.config/herdr-app/AGENTS.md` and `hc --skill` before delegating in Herdr.
Herdr gets its helper list from child terminals. Start parent sessions with
`codex --no-daemon` so their commands use the correct terminal identity.

- Confirm the calling agent's live address with `hc get` and check its project
  and foreground process. Use `hc ls --table` and `herdr-app ls` to resolve a
  missing or stale `HC_TERMINAL_ID`. Pass the confirmed address as `--parent`.
  A coding-stage helper uses the coding agent's terminal as its parent.
- Start each worker interactively with `hc run --bg --no-notify` and
  `codex --no-daemon`, using the repository root as `--cwd`. Use the model and
  reasoning effort from `.codex/agents/<role>.toml`. In the initial prompt,
  tell the worker to read and follow its role file. Include the task scope,
  relevant user requirements, checkpoint path when available, and the reporting
  instructions below. This example launches the analysis stage after setting
  `$parent`, `$repo` and `$brief`.

  ```powershell
  hc run --json --bg --no-notify --parent $parent --name analyze --cwd $repo -- codex --no-daemon --model gpt-6-luna -c model_reasoning_effort=high $brief
  ```

- Verify the child address and parent with `hc get`. Expand the parent's
  helpers in the Agents block if folded. If a sandboxed `hc` call gets Windows
  pipe access denied, use the normal tool approval flow for the specific call.
- Collect the worker's result with `hc wait` and `hc read` or its checkpoint
  handoff. Tell workers to write progress, blockers, questions, and final
  results to the handoff file or their own terminal. Workers must never use
  `hc send` to report into the parent's terminal because it types into the
  parent's Codex input. After collecting the result, use `hc kill` and `hc rm`
  on the worker you launched.
  Keep the planner's existing stage order and one-helper-at-a-time rule.
- Use Codex agent threads when running outside Herdr. If a Herdr session's
  terminal launch is blocked, surface that before using Codex threads.

## Updating the Herdr project strip

During a Herdr project task, the coordinating agent owns the shared
`out/herdr-status.json` file. Write an update at the start of work as soon as
the project is known, when switching projects or planner stages, when blocked,
and before finishing or pausing. Delegated workers report progress to the
coordinating agent, who updates the strip.

Write UTF-8 JSON without a byte order mark. Set `project` to the directory name
under `projects/` or to `EthosCatalog` for repository-wide work. Set `message`
to a short description of the current stage, blocker, or outcome. Preserve
the existing `followCmsisSelection` setting if present. When enabled, Herdr
uses the selected CMSIS solution for the displayed project name and still
reads the message from this file.

## Mandatory Repository guidelines

* This repository uses executorch. Network saved in .pt2 / .safetensor format are loaded from pytorch and use the executorch flow to be compiled by vela.

* Each application owns its generated `projects/<project>/ai_layer/`, referenced by its cproject.
Generate the layer when its model, quantization or Vela/storage settings change.
Switching projects does not require regeneration. Select the intended target set
when building or loading firmware for the board.

* For new [benchmark records](documentation/HOWTO.md#benchmark-records), measure
  each PTE method independently and give it a named entry in `benchmarks.networks`
  with the project-relative PTE path, exported method name and its own configurations.

* Format of the solution must be respected : folder organization, purpose of each folder. The constraimts are detailed in the agents that need them.

* Nothing covered by GPL license must be included in this project. GPL use is forbidden. Network dual licensed can be used if the other license is not GPL.

* For open source reuse, copyright and licenses must be preserved. License must be compatible with Apache but we accept the licenses that prevent commercial use and this
restriction must be clearly documented in the project. When there is a license restriction we link to it on the root catalog list.

* Don't record any reference (in documentation, comments or scripts) to a local project outside of this one. Only use references to public project available on the web, local path pointing inside this project. If there is a the need to refer to an external project, the scripts should use a command line argument to receive the path to this project. A script must never hardcode any absolute path or use local paths that point outside of this project

* If you need to reference an external project for test or validation or quantization, check if it is possible to copy some files from the external project:
  * Only a few files is acceptable. We must not copy the full external project
  * The license of those files must be compatible with Apache
  * If it is not possible to copy the files because of size (too many files, or too big files)
    ask the user if you can download and install the external project somewhere outside of this project and then use command line arguments to give the path to this project where it is needed

* Demos using LCD uses the LCD in landscape mode

* Real-time audio demos must deliver generated audio to the audio output as soon
  as it is available, with generation and playback overlapping. Do not accumulate
  the entire utterance in a large intermediate audio buffer before playback.
  A small, bounded buffer is acceptable to absorb processing and scheduling
  variability; keep its duration reasonable and document the buffering latency.

* You are not allowed to modify files from imported libraries and packs. You can only modify files from this project.

* Don't use inline asm since it will make a port to Cortex-A more difficult

* You MUST NOT open a new vscode window or launch a new vscode instance

* A project cannot include files from another project. It can only reference code from common folder or board folder.

* thirdparty code must not be modified

* A project should build with no warnings generated by the project files (we accept warnings generated by the dependencies : third parties, CMSIS packs, external libraries or code that has been imported)

* Don't use computer use on windows

* Don't change anything in common\stream. If you need
to change something in this folder you need to explain to
the user why it is needed, what is the change you want to do
and wait for an authorization from the user

* Don't change template_mram and template_ospi. If you need
to change something in those projects, you need to explain to
the user why it is needed, what is the change you want to do
and wait for an authorization from the user

* If the user asks for some optimizations or changes after the
porting work has been done for a project, then you may have to 
rerun the benchmarks if the changes requested may impact the 
performances (for instance the user may have asked to optimize some 
part of the demo). Use guidance from the planner skill to know
what to redo

* Document the code with Doxygen comments and C/C++ comments. Explain what the code does and why.

* The generated folder of the demo MUST NOT contain subfolders. It only contains the files
generated by the graph selected by the user. If several variants of the graph are possible,
only one at a time can be active and the generated folder contains the files for 
the active graph. The demo should be able to build with any variant. The user just has
to run the app.py script with a different option and rebuild to get a variant of the demo.

* Modification of existing SDS code in common\nodes_impl\c\sds_nodes
requires approval from the user. You need to explain the user
why the change is needed and what change you want to do.


* Format all C and C++ headers and sources you create with
uvx --from "clang-format==19.1.2" clang-format --style=file -i <the path to the file to format>

* For code size estimations, MRAM should not be considered as RAM but as read-only memory
