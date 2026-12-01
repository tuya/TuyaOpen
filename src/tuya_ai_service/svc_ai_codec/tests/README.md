# Opus encoder adapter host tests

Run from the SDK root:

```bash
python3 src/tuya_ai_service/svc_ai_codec/tests/verify_encoder_opus.py
```

The test builds the portable fixed-point Opus source and exercises the adapter
without target hardware. It covers:

- null handles and invalid sample rate, channel count, PCM width, and frame size;
- all Opus sample rates and 10/20/40/60 ms frame durations;
- the default 40 ms frame duration;
- partial input accumulation and 80 ms input split into two packets;
- CBR 16 kbit/s, 40 ms output sized at 80 bytes;
- data-callback failure propagation and state reset after failure.

This is a host behavior test. Target CPU time, RAM use, and audio quality still
require board measurements.
