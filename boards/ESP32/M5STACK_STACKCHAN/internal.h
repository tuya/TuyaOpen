#pragma once
#include "board_com_api.h"
#include "tal_api.h"
#define CHECK(call) do { OPERATE_RET status_ = (call); if (status_ != OPRT_OK) return status_; } while (0)
#define AXP 0x34
#define AW 0x58
#define PY32 0x6f
#define SI12T 0x68
OPERATE_RET sc_write(uint8_t dev, uint8_t reg, uint8_t value);
OPERATE_RET sc_read(uint8_t dev, uint8_t reg, uint8_t *data, size_t n);
OPERATE_RET sc_update(uint8_t dev, uint8_t reg, uint8_t mask, uint8_t value);
OPERATE_RET sc_send(uint8_t dev, const uint8_t *data, size_t n);
OPERATE_RET sc_servo_init(void);
OPERATE_RET sc_media_init(void);
OPERATE_RET sc_audio_register(char *name);
OPERATE_RET sc_display_register(char *name);
OPERATE_RET sc_base_power(void);
OPERATE_RET sc_nfc_init(void);
