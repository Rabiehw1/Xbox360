# Waternoose save state development

Save state and Load state are disabled. This branch contains CPU and memory components. There is no playable state file format yet. Do not use a memory image to resume a game.

## Windows checks

Run `./tools/test-snapshot-components.ps1` with MSYS2 UCRT GCC. The tests exercise the six CPU dispatchers, timeout and shutdown behavior, register and wait records, sparse backing memory, aliasing, allocation records, page protection and invalid input.

The separate validation branch at cb9056a includes instrumentation and a non-publishing workflow. Keep that instrumentation out of release builds.

* In a disposable working directory, run the validation executable with `--list-settings` and process environment `WATERNOOSE_TEST_BACKING=write`, then in a new process with `WATERNOOSE_TEST_BACKING=read`. Both exited successfully on Windows with a 546,371,004-byte synthetic RAM image. This checks the real Memory manager across process exit.
* In a separate profile without the test variable, run 50 Cent Blood on the Sand with Vulkan at native resolution. Open the game menu during the street objective. The validation executable samples the CPU before suspending the game. One title capture and ten gameplay captures recorded 15 guest threads each, with identical bytes after decoding and encoding. These checks do not execute the restored continuations.
* The previous build eedf73f missed one or two PCs on two of seven gameplay samples. A waiter can be ready but still inside BlockCurrentThread. Keep the continuation until the actual fiber resumes. Preserve the live registry check for threads without guest handles, and reject nested host entries.

## Conditions for a complete state

1. Stop new guest work and synchronize the audio callback worker, GPU command thread and deferred I/O with the CPU barrier. AudioSystem::WorkerThreadMain can enter guest code independently. XFile::RunPostedIo and CommandProcessor::CallInThread queue host functions that cannot be persisted as addresses. Drain or encode outstanding work, with timeout and rollback.
2. Capture CPU, RAM, guest clock, kernel objects, handle aliases, open files and offsets, timers, APCs, wait ordering, scheduler state, GPU registers, EDRAM, pending commands and audio clients at one consistent instant. Reject unsupported device configurations before touching an existing slot. Vulkan currently skips scaled EDRAM restoration.
3. Recreate the kernel objects and device bindings on a fresh machine. Rebuild fibers with validated executable PCs and restored registers. Complete pending waits with the right status and APC behavior. Do not serialize native stacks, host handles or native callbacks.
4. Validate title, media, profile, version, section lengths and integrity before changing the running session. Write to a temporary file and replace the slot atomically only after success. Failures must preserve both the running game and the previous slot.
5. Connect the menu actions. On Windows save with seven rounds, fire twice, reload and verify seven rounds, position, controls, sound and graphics. Fully exit Waternoose, relaunch, reload the same slot and repeat. Check rejection of truncated, wrong-title and incompatible snapshots. Keep main unchanged until these pass.
