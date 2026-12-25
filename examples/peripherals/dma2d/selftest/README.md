# DMA2D (IPA) self-test

Exercises the GD32H77X image processing accelerator through the common
`tal_dma2d` API:

- RGB565 full-frame copy
- RGB565 block copy with axis offset and partial width/height
- RGB565 to RGB888 conversion
- Packed R, G, B bytes to RGB565, checked against independently packed pixels
- RGB888 full-frame copy (byte-exact)
- UYVY422 to RGB565 conversion, compared against the software converter
- Multiple handles sharing one hardware instance

The block test copies 24 RGB565 pixels per row. It uses the hidden platform
settings `DMA2D_DST_ADDR_ALIGN` and `DMA2D_DST_STRIDE_ALIGN` to align the
destination and calculate the row pitch in bytes. With 32-byte alignment,
each row contains 48 bytes of pixels followed by 16 bytes of padding.
The test checks the pixels, row padding and remaining buffer separately.
The RGB888 tests also check row padding. Each pixel takes three bytes, so
the pitch must fit whole pixels. At 32-byte alignment a 48-pixel RGB888
row uses a pitch of 64 pixels (192 bytes), including 48 bytes of padding.

The project selects `CONFIG_ENABLE_DMA2D=y` through its Kconfig, so no manual
configuration is required. Build it from this directory:

```shell
tos.py build
```

Flash `dist/selftest_1.0.0/selftest_QIO_1.0.0.bin` and open the serial console.
Each successful case prints a `PASS` line. The final summary should read
`DMA2D selftest: 7/7 passed`. Without a serial console, inspect
`sg_selftest_passed` in the debugger after the tests finish.
