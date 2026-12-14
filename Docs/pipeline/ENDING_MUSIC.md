# Asset Pipeline: ending music by semantic id (#62)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.6.1 Ending music by semantic id (#62)

The staff roll asks for its music as `Ending::Credits::kEndingMusic`, an `Audio::XaStreamRequest`. The request holds
the stream id `audio.xa.ending` and the initial disc volume `Audio::kMaximumXaVolume` (0x7FFF). The original's second
XA request argument, long described as a byte count, is that volume: the drive record carries it to
`StartXaStream` as `.volume`. The game code holds no disc sector, `Locate` call or file name for the music.

How the request is resolved:

- `Content::ResolveXaStream(store, id)` finds the conversion manifest output `id` that the `xa-flac` converter registered
  as `"audio.xa." + lowercase stem` (§6.6). The output's source must be a `.XA` file listed in `files.tsv`. Its
  only file must be `XaAudioFile(source)`, and that FLAC must exist under the data root. Each refusal names the id and
  why, for example "run VS.Extract streams".
- `Audio::BeginXaTrack(drive, store, request)` rejects a volume outside 0..`kMaximumXaVolume`. It then starts the
  shared XA drive at the resolved file's first sector, as `BeginXaStream` does. A busy drive refuses the request and
  is left unchanged.
- `Audio::LiveBeginXaTrack(request)` does the same on the live drive and the open data store. The ending logs a warning
  and plays on without music when it is refused.
- Playback is unchanged: `XaPlayback` maps the drive's sector back to the converted FLAC.

Stopping is unchanged. `StopMusic` requests the stream stop. A Start-button skip fades the roll out, and the roll then
stops the music, releases its images and stops it again (`WaitForMusicEnd`) before the clear is committed and the
results are shown. `BeginXaStream` resets the drive's read counters, so every ending run starts clean.

The original's presented-frame counter (G01964, `vs_main_frameDuration`, once `xaResumeFrameCount`) is retired.
Nothing native read it, because the FLAC player owns its playback position. Its module pointer at `0x8005E1D8` and
the display host's reset and count hooks are removed.

Limits:

- The drive record still carries a start sector: `LiveBeginXaTrack` passes the catalogued track's sector to the
  drive, and the sector-addressed `LiveBeginXaStream` remains for tests. No event script starts XA (#202); moving the
  drive to track ids is [#623](https://github.com/JEschete/VS-NativePort/issues/623).
- `RequestXaStreamStop` acts only on a streaming drive. The roll cannot ask earlier: each frame's clock tick
  (`UpdateLivePlayTimeAndLoading`) serves the drive's commands, so the drive streams from the roll's first frame, and
  a Start skip ends the roll only after its 128-frame fade (the `[ending-music]` skip test counts 129 frames).

Tests are tagged `[ending-music]`, with the credits tests in `[ending-results-credits]` and the drive tests in
`[audio-music-streams]`.
