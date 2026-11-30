# DMA2D (IPA) self-test

Exercises the GD32H77X image processing accelerator through the common
`tal_dma2d` API:

- RGB565 full-frame copy
- RGB565 block copy with axis offset and partial width/height
- RGB565 to RGB888 conversion
- RGB888 full-frame copy (byte-exact)
- UYVY422 to RGB565 conversion, compared against the software converter
- Multiple handles sharing one hardware instance

The project selects `CONFIG_ENABLE_DMA2D=y` through its Kconfig, so no manual
configuration is required. Build it from this directory:

```shell
tos.py build
```

Flash `dist/selftest_1.0.0/selftest_QIO_1.0.0.bin` and open the serial console.
The result is printed as `DMA2D selftest: <pass>/<total> passed`, followed by
one `PASS ...` line per successful case.
