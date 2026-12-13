# MUSES v0.2.60 — Native Audio Integration & Intelligent Mix Advisor

Status: v0.2.60.9.7 — headless callback qualification. Run the existing native --muses-dialogue-test. MUSES RT AB and PRE/POST PERF report elapsed callback time as a percentage of the buffer deadline for 44.1/48/96/192 kHz and 32/64/128/256/512 frames. Each case checks five complete neutral captures, output parity and an idle stereo callback with 63 switches, a 128-frame ramp, edge fades, stop and RMS restart. POST is scaled by 0.5 in the preview fixture. A scoped device flag on a detached engine exercises the monitor path without opening hardware.

Functional failures fail the test. MUSES RT SUMMARY keeps timing OPEN if any deadline is missed, including the baselines. The shared runner measures wall time inside the existing callback profiler, not device latency, thread CPU time, or physical dropouts. The buffer budget is theoretical. No master approval from this test alone.

v0.2.60.9.6 — native Mix Advisor gain history. In PRE/POST FX use the track-labelled undo and redo buttons or Cmd/Ctrl+Z and Cmd/Ctrl+Shift+Z with panel focus. Both entry points share up to 64 confirmed edits in memory per editor. Stop transport and preview first. Restoration rechecks the captured state and exchanges exact float values. Failed attempts retain the cursor, a successful new edit drops the redo tail. Structural changes invalidate the old history. This history covers only Mix Advisor gain changes and is not serialized.

v0.2.60.9.5 — controlled attenuation. From PRE/POST capture, stop transport and monitor, open Mix Advisor, review the indicated whole-track fader reduction and explicitly confirm. Closing cancels review. A new measurement is needed after a commit or refusal. Only measured headroom/full-scale findings qualify. The least attenuation in the proposed range is used. A fader adjustment cannot restore already clipped samples.

This first path requires one static audio clip, no active insert, gate or compressor, no gain/pan clip automation, warp or spectral cache. It rechecks topology, source, clip properties, channel settings and gain, then uses a conditional atomic fader change. It does not edit plug-ins or automation. It does not guarantee detection of all intermediate edits, in-place source changes or external automation.

v0.2.60.9.4 — captured audio preview. Stop transport after capture, then use A (PRE), B (POST) and Stop in PRE/POST FX from MixConsole or dialogue. The aligned stereo excerpt repeats for up to five seconds with edge fades and a 128-sample switch ramp. Matching uses the aligned stereo RMS with a 24 dB guard. Shared attenuation caps sample peaks at 0.98, master attenuation is respected. Preview replaces the first two idle output channels and requires the original device rate. This auditions historical FX, never writes corrections. Physical playback, EBU and deadline qualification remain open. Earlier milestones below describe their original scope.

The initial contract accepts only existing stereo audio-track PRE/POST captures with caller-supplied stable project/source IDs, revision, sample range and declared latency. Native identity/revision publication, bus/master and instrument capture are not implemented. Recheck the key when consuming an observation; stale observations are rejected. No automatic adjustments.

The second portable milestone prepares detached aligned A/B PCM from declared latency and RMS matching. It rejects stale keys, silent or very low-level material and corrections above 24 dB; common attenuation limits sample peaks to 0.98 without limiting or changing the relative RMS. It is not a true-peak or perceptual loudness measurement, and it does not play audio or modify the live project.

The third portable milestone adds aligned short-window RMS spread (complete 10 ms windows above -80 dBFS, at least four active windows), sample-peak/full-scale counts and conservative FFT band resolution flags. No true peak, LUFS, LRA or inferred compressor settings. Existing normalized band energy and level-matched differences are retained. The capture remains detached and bounded.

The fourth portable milestone compares two distinct POST-FX audio-track captures from the same project revision and aligned interval. Resolved spectral overlap, simultaneous broadband activity and relative RMS level provide review candidates, not proven masking. Stereo correlation and mono fold-down loss are measured separately. No target balance, automatic EQ, or live multi-track capture is introduced.

The fifth portable milestone produces typed recommendations with measured versus heuristic evidence, source identity and optional peer identity, observed values and resolved band indices. Only measured high sample peaks/full-scale samples yield a conservative trial attenuation range; this does not restore already clipped audio. Dynamics, spectral overlap and mono observations require listening checks, not inferred plugin settings. No live parameter changes, natural language UI or playback are added.

The sixth milestone adds explicit message-thread inspection of a detached plugin instance, not the live project's processor. Inventory exposes the actual format, identifier, version, parameter names/labels, normalized initial/default values, step count and flags, with stable IDs only where the processor exposes them through AudioProcessorParameterWithID. Native LOVE EQ and FreeSpirit Delay and the dedicated AU/VST3 gain fixture are qualification targets. No semantic parameter guessing, live state inspection, automatic plugin loading from recommendations or edits are introduced.

The seventh milestone prepares detached original/proposed POST-FX gain audition buffers using a measured headroom recommendation and declared latency. Both receive equal monitoring attenuation for a sample peak ceiling, preserving the proposed relative level instead of RMS-matching away a gain change. Explicit approval records an intent only; undo removes that approval without touching PCM. Stale keys invalidate audition and intent. Actual audio-device audition and project Undo/Redo integration remain unimplemented pending native integration and qualification.

The eighth milestone adds a detached JUCE Mix Advisor panel, French by default with English selection, measured/heuristic evidence labels, listening checks, band and gain ranges, A/B sample-peak display, explicit approval and approval undo. Native dialogue smoke exercises both language snapshots, control geometry and stale invalidation. The component is not yet exposed in the live dialogue or mixer; its owner must publish current keys and provide prepared captures. No audio playback, speech or project edits.

The ninth milestone begins native integration: the existing MUSES PRE/POST window now offers a Mix Advisor button after a successful asynchronous capture. The worker shares the single-source recommendation rules with the versioned advisor; the panel presents historical lane, time and evidence in FR/EN without manufacturing project/source IDs or revision values. Historical mode has no approval intent or active A/B controls. Cancellation discards the capture. Live project revision publication, mixer entry, playback and actual edit/Undo remain pending.

Native capture lifecycle hardening: a failed rearm, lane selection change or delay change clears the previous result and disables the historical advisor entry. Delay is fixed at arm time; cancellation while the worker is running discards completion without overriding the cancelled state. Native smoke covers rearm failure, selection invalidation, recapture and cancellation. Historical windows are explicitly read-only and now owned by their capture panel. They close on recapture, failed arm, lane/latency changes, track-count changes, cancellation or panel destruction. The existing mixer/dialogue capture lease remains unchanged.

The mixer now exposes MUSES - MIX ADVISOR (PRE/POST) in the audio-track meter context menu. It preselects the lane, never retargets an in-flight capture, and cancels its capture on mixer exit. The message-thread host lease prevents dialogue and mixer clients from consuming or cancelling one another's captures. The entry remains read-only, with no live parameter changes, no master/bus/instrument capture, and no new audio callback work. Native smoke exercises lane selection and active-capture guards; physical mixer interaction and project identity remain to qualify.

Structural revision guard: both dialogue and mixer PRE/POST controls publish the existing MUSES destination revision and track count. The panel binds them at arm time, rejects missing host identity, invalidates pending/worker/completed captures when either changes, and checks again before opening the advisor. The host lease also rejects capture delivery across structural changes. This is intentionally not a complete mix-state revision (parameter automation, plug-in state, clip content and same-count edits not covered by the existing destination revision remain outside this guarantee). No live edits or playback are enabled.

## Architecture
Audio callback -> bounded preallocated PRE/POST capture -> background analysis -> immutable versioned observations -> deterministic recommendation engine -> MUSES UI and dialogue.
No network, allocations, locks or speech synthesis in the audio callback. No automatic insert or parameter modification without user confirmation; previews must be reversible through existing transaction/undo infrastructure. Reject stale or incomplete observations.

## Proposed milestones
- v0.2.60.1 Native snapshot contract: track/bus/master identity, revision, sample rate, channel layout, time range and latency.
- v0.2.60.2 PRE/POST alignment and level-matched A/B with silence and discontinuity guards.
- v0.2.60.3 Spectrum and dynamics: band energy, peaks, RMS, crest factor, clipping and measurement confidence.
- v0.2.60.4 Mix context: masking candidates, balance, stereo correlation, mono compatibility; no universal target or diagnosis from insufficient data.
- v0.2.60.5 Explainable advice: evidence, suggested parameter range, confidence, listening check; no fabricated plugin capabilities.
- v0.2.60.6 Native device parameter mapping and read-only third-party AU/VST3 metadata.
- v0.2.60.7 Non-destructive preview, A/B, user approval, exact undo and stale revision rejection.
- v0.2.60.8 MUSES dialogue FR/EN, native panel, accessible visual diagnostics, no background speech from the audio thread.
- v0.2.60.9 Regression/latency/CPU and physical hardware qualification.
- v0.2.60.10 MIX ADVISOR MASTER APPROVAL.

## Acceptance
Deterministic synthetic fixtures for gain, latency, EQ, dynamics, masking, stereo and silence; known negative controls; 44.1/48/96/192 kHz, 32/64/128/256/512 buffers; cross-platform AU (macOS) and VST3; bounded memory, no new callback deadline misses; physical interface and real sessions required. Subjective recommendations must be presented as suggestions, not facts. No release without actual qualification.
