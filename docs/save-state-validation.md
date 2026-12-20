# Waternoose gameplay checkpoints

## Using a slot

On Windows, launch the title with Vulkan and networking off. Open the game menu with Guide or Escape, then select **Save state**. After the success notification, continue playing or exit. Open **Load state** from the same game to return to that checkpoint.

Waternoose keeps one local file under `<storage root>/states/<title ID>/` per executable hash, player-one profile and Vulkan render layout. The layout includes both resolution scales and the EDRAM tile count. Changing them can make a different slot appear. A new save replaces only the matching slot. Never share a checkpoint. It contains guest memory, including game and profile data. The integrity check detects accidental file damage and does not authenticate untrusted files.

This feature targets offline games. The dashboard, active network transport, unscaled host clock mode and alternate guest page tables are excluded. Keep the same XMA decoder selected. The audio decoder can have a short transient as it rebuilds stream history. The capture can decline unsupported thread continuations, live network connections, host audio clients or busy devices. If saving fails, keep the running session, wait for gameplay to settle and check the log. A failed write leaves the prior slot in place. Normal in-game saves and other files on disk do not rewind. A state from an incompatible format or a different build of a game may be unusable.

## Implementation

* The GPU worker starts a capture between primary command buffers. The six guest CPU dispatchers rendezvous, then the device gate excludes competing workers. Snapshots encode guest registers and resumable waits, kernel objects and aliases, timing, Vulkan and audio data, and sparse memory.
* A temporary memory buffer holds the snapshot until the GPU and guest workers resume. Budget additional RAM roughly equal to the checkpoint size during capture. The request thread stages the file on the same volume. Only a complete write, checksum and close allow the slot to be replaced. Version the format when the interpretation of any section changes.
* Before relaunch, the loader checks the file size, checksum, identity, thread and object records and device section sizes. It checks identity again against the new executable. Kernel objects, file handles, fibers, CPU contexts and device bindings are rebuilt in a freshly suspended game. Never copy a host stack, native handle or codec pointer into a state.
* A failure after teardown must abort the new launch before guest dispatch. The previous running session is no longer available at that stage. Keep the slot for diagnosis.

## Regression checks

Run `./tools/test-snapshot-components.ps1` with MSYS2 UCRT GCC when changing checkpoint code, the scheduler, kernel objects, memory, graphics or audio. It exercises worker exclusion, scheduler timeouts, CPU records, memory aliases, page protections, invalid input, handle aliases, slot replacement and scaled EDRAM ordering.

For a release test, use a disposable storage root and an offline game. Check the following on Windows.

1. Start 50 Cent: Blood on the Sand. In the street, fire once to go from eight to seven rounds. Save using the menu and wait for confirmation.
2. Move away and fire twice. Check five rounds. Load through the menu and confirm the saved position, seven rounds, animation, movement, firing and audio delivery.
3. Exit Waternoose completely. Launch the same game from the same storage root. Load the slot and repeat the gameplay checks.
4. Save a new checkpoint from that restored session. Spend two more rounds and reload the new checkpoint twice. Long-lived threads parked in their original waits must still be capturable. Repeat at 2× on both axes. Switch back to 1× and check slot isolation.
5. Test a damaged copy in the disposable profile. A failed integrity check must leave gameplay responsive. Verify a failed write leaves the previous checkpoint usable.
6. Confirm normal launch, menu pause and resume, ordinary in-game saves and exit still work. Inspect the log for new errors. Run the same checks with a signed-in local profile when changing profile or storage logic.
7. Start Quantum of Solace with a local profile already signed in and networking disabled. The title must be able to construct a storage path offline without entering a restart loop. In the first mission, capture, move, reload, and observe input, AI, audio decoder errors and continued playback. Exit and load again with the same profile.


## Multi-object waits and campaign regression

Direct kernel WaitAny and WaitAll calls preserve the ordered list of up to
64 targets, their guest identities, alertability, remaining timeout and
pending WaitAny pulses. Restore rebinds the objects before scheduling any
restored thread. Indirect host calls without a safe return address must still
decline capture. Existing single-object and delay records keep their encoding.
Waternoose versions without multi-object support will reject such records.

Use Assassin’s Creed III single-player on Windows for changes to launch module
selection, wait handling or profiles. Use a fresh disposable Arcadia storage root.

1. Verify that Player signs in, choose offline play and name a campaign.
2. Save a state near the cave entrance. Move away, reload it and verify
   position, movement and frame updates.
3. Follow the group to the graffiti wall and into the temple. Wait for the
   game’s autosave to finish. Verify the campaign files in profile storage.
4. Exit completely and restart with the same storage root. Check that the
   first log survives and Player signs in again. Use the game's own campaign
   slot first and verify that the temple loads.
5. Load the Waternoose state. Verify that the active game module is restored
   and Desmond is back outside the cave. Walk, save again and reload the new
   checkpoint. Verify the native campaign is still readable after restart.
