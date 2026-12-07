A command queue that switches looping music clips on bar boundaries, with a crossfade, and reports each command's outcome.

An `AudioLoopTransport` plays one looping clip at a time through an
`AudioEngine` and changes to the next clip at a musical boundary instead of
at once. `AudioEngine::loop_transport` makes one. Every command is queued
and returns an ID; the audio thread admits it at its next read boundary and
applies it at the right sample, and `poll` reports where each command
stands. Clips are fixed-rate stereo at 48 kHz, without seek or pitch. The
transport is built only with the CMake option
`GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT` (off by default). Windows Forms has no
counterpart; `SoundPlayer.PlayLooping` loops one sound and cannot schedule a
change.

Methods
-------
change
    Queues a change to `clip`. The change takes effect at the first boundary
    of the current clip's bar grid strictly after the admission frame plus
    `lead_frames` (the loop's end counts as a boundary); the new clip starts
    from its frame 0 there. Over `fade_frames` samples the old clip fades
    out linearly while the new one plays at full gain; a fade of 0 or 1
    frames cuts at once. Limits: `bar_frames` 1 to the new clip's length,
    `lead_frames` 0 to 480,000 (default 3,840), `fade_frames` 0 to 48,000
    (default 2,400); otherwise `invalid_value`. A change made during a fade
    replaces only the change still pending, keeps its original cutoff and
    waits for the fade to end.
pause
    Queues a pause. Transport time stops; commands are still admitted and
    applied.
resume
    Queues a resume of transport time.
stop
    Queues a stop. Pause state and transport time are kept.
cancel
    Queues the cancellation of command `id`. A change already applied (its
    first new sample played) cannot be canceled; its receipt says
    `too_late`.
poll
    The receipt of command `id`: its status, its phase (`queued`,
    `admitted`, `applied`, `cancelled`, `replaced`, `too_late`,
    `expired_target`, `rejected`, `closed`), the transport epoch and the
    frames at which it was admitted and applied. An ID whose receipt has
    left the history answers `expired`. For a command not yet finished, an
    engine failure shows in the status without changing the phase. Polling
    also frees retired clips on the calling thread.
close
    Closes the transport: output stops, unfinished commands end in the
    `closed` phase and the clips are released. Returns `wrong_thread` off
    the creating thread and `closed` for a transport that holds nothing.
set_gain
    Queues a change of the transport's output gain, 0 to 1
    (`invalid_value` otherwise).

See Also
--------
AudioEngine : The mixer and device the transport plays through.
AudioClip : Decoded sound data.

Notes
-----
Threads: one control thread makes, commands, polls and destroys the
transport; calls from another thread answer `wrong_thread`. The audio
thread never waits on it.

Bounds: 16 queued commands (`quota_exceeded` when full, changing nothing),
32 retained clip slots and 64 receipts. Clip lengths are 1 to 28,800,000
frames (10 minutes at 48 kHz). The mixed overlap of a crossfade can clip.

Device loss, interruption and mixer errors report `backend_error`, which
stays distinct from `closed`. A receipt already in a final phase keeps its
outcome.
