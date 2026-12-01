# Raw Opus decoder host tests

Run from the SDK root:

```bash
python3 src/audio_player/tests/verify_decoder_opus.py
```

The test builds the raw Opus player decoder and the portable fixed-point Opus
source. It verifies decoder registration, argument validation, fixed-size packet
consumption, partial-frame handling, and PCM output metadata for 16 kHz mono
40 ms frames at 16 kbit/s.

The current test assumes CBR packets of 80 bytes. Target CPU time and real cloud
stream behavior still require board measurements.
