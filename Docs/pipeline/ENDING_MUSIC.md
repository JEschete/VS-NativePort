# Asset Pipeline: ending music by semantic id (#62)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.6.1 Ending music by semantic id (#62)

The staff roll asks for its music as `Ending::Credits::kEndingMusic`, an `Audio::XaStreamRequest`. The request holds
the stream id `audio.xa.ending`, the initial disc volume `Audio::kMaximumXaVolume` (0x7FFF) and a start offset (zero).
The original's second XA request argument, long described as a byte count, is that volume. Neither the game code nor
the drive holds a disc sector, `Locate` call or file name for the music (#623).

How the request is resolved:

- `Content::ResolveXaStream(store, id)` finds the conversion manifest output `id` that the `xa-flac` converter registered
  as `"audio.xa." + lowercase stem` (§6.6). The output's source must be a `.XA` file listed in `files.tsv`. Its
  only file must be `XaAudioFile(source)`, and that FLAC must exist under the data root. Each refusal names the id and
  why, for example "run VS.Extract streams".
- `Audio::BeginXaTrack(drive, store, request)` rejects a volume outside 0..`kMaximumXaVolume` or a negative start. It
  then arms the shared XA drive with a `Content::DiscXaRequest` (track id, volume, start), as `BeginXaStream` does. A
  busy drive refuses the request and is left unchanged.
- `Audio::LiveBeginXaTrack(request)` does the same on the live drive and the open data store. The live drive keeps the
  request beside its record (`Content::LiveXaRequest`), as it keeps an asset read's handle; the record's sector and
  byte-count words stay with data reads. The ending logs a warning and plays on without music when it is refused.
- The next drive update hands the request to `Audio::StartXaStream`, which resolves the id again and decodes that
  FLAC from the start offset. A track that no longer resolves, decodes or fits the offset fails the read as a drive
  error.

Stopping is unchanged. `StopMusic` requests the stream stop. A Start-button skip fades the roll out, and the roll then
stops the music, releases its images and stops it again (`WaitForMusicEnd`) before the clear is committed and the
results are shown. `BeginXaStream` resets the drive's read counters, so every ending run starts clean.

The original's presented-frame counter (G01964, `vs_main_frameDuration`, once `xaResumeFrameCount`) is retired.
Nothing native read it, because the FLAC player owns its playback position. Its module pointer at `0x8005E1D8` and
the display host's reset and count hooks are removed.

Limits:

- `RequestXaStreamStop` acts only on a streaming drive. The roll cannot ask earlier: each frame's clock tick
  (`UpdateLivePlayTimeAndLoading`) serves the drive's commands, so the drive streams from the roll's first frame, and
  a Start skip ends the roll only after its 128-frame fade (the `[ending-music]` skip test counts 129 frames).

Tests are tagged `[ending-music]`, with the credits tests in `[ending-results-credits]` and the drive tests in
`[audio-music-streams]`.
