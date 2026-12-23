#include "internal.h"
#include "tal_mutex.h"
#include "driver/uart.h"
#include "esp_rom_sys.h"

static MUTEX_HANDLE servo;
static bool powered;

OPERATE_RET sc_servo_init(void)
{
    if (servo) return OPRT_OK;
    // The USB-only TKL console redirects UART calls to USB. Reserve hardware UART1.
    const uart_config_t cfg = {
        .baud_rate = 1000000, .data_bits = UART_DATA_8_BITS, .stop_bits = UART_STOP_BITS_1,
        .parity = UART_PARITY_DISABLE, .source_clk = UART_SCLK_DEFAULT,
    };
    if (uart_param_config(UART_NUM_1, &cfg) ||
        uart_set_pin(UART_NUM_1, 6, 7, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) ||
        uart_driver_install(UART_NUM_1, 256, 0, 0, NULL, 0)) return OPRT_COM_ERROR;
    OPERATE_RET rc = tal_mutex_create_init(&servo);
    if (rc != OPRT_OK) uart_driver_delete(UART_NUM_1);
    return rc;
}

OPERATE_RET stackchan_servo_power(bool on)
{
    if (!servo) return OPRT_COM_ERROR;
    CHECK(tal_mutex_lock(servo));
    OPERATE_RET rc = sc_update(PY32, 5, 1, on ? 1 : 0);
    powered = on && rc == OPRT_OK;
    if (powered) tal_system_sleep(850);
    tal_mutex_unlock(servo);
    return rc;
}

// SCSCL sends the high byte first. Ignore stale write acknowledgements.
static OPERATE_RET exchange(uint8_t *request, int n, uint16_t *position)
{
    if (!powered) return OPRT_COM_ERROR;
    uint8_t sum = 0;
    for (int i = 2; i < n-1; ++i) sum += request[i];
    request[n-1] = ~sum;
    uint8_t rx[32];
    if (position && uart_flush_input(UART_NUM_1)) return OPRT_COM_ERROR;
    if (uart_write_bytes(UART_NUM_1, request, n) != n ||
        uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50))) return OPRT_COM_ERROR;
    if (!position) return OPRT_OK;
    int used = 0;
    while (used < (int)sizeof(rx)) {
        int count = uart_read_bytes(UART_NUM_1, rx+used, sizeof(rx)-used, pdMS_TO_TICKS(20));
        if (count <= 0) break;
        used += count;
        for (int i = 0; i+8 <= used; ++i) {
            const uint8_t *p = rx+i;
            if (p[0]!=255 || p[1]!=255 || p[2]!=request[2] || p[3]!=4 || p[4]!=0) continue;
            sum = 0;
            for (int j = 2; j < 8; ++j) sum += p[j];
            uint16_t raw = p[5]*256 + p[6];
            if (sum == 255 && raw <= 1000) {
                *position = raw;
                return OPRT_OK;
            }
        }
    }
    return OPRT_COM_ERROR;
}

static OPERATE_RET transact(uint8_t *packet, int n, uint16_t *position)
{
    if (!servo) return OPRT_COM_ERROR;
    CHECK(tal_mutex_lock(servo));
    OPERATE_RET rc = exchange(packet, n, position);
    tal_mutex_unlock(servo);
    return rc;
}

OPERATE_RET stackchan_servo_position(stackchan_axis_t axis, uint16_t *raw)
{
    if (!raw || (axis != STACKCHAN_YAW && axis != STACKCHAN_PITCH)) return OPRT_INVALID_PARM;
    uint8_t packet[] = {255,255,axis,4,2,56,2,0};
    return transact(packet, sizeof(packet), raw);
}

OPERATE_RET stackchan_move(stackchan_axis_t axis, int degrees, uint16_t zero, uint16_t duration_ms)
{
    if (axis != STACKCHAN_YAW && axis != STACKCHAN_PITCH) return OPRT_INVALID_PARM;
    if (zero > 1000 || duration_ms < 20) return OPRT_INVALID_PARM;
    if (axis == STACKCHAN_YAW ? (degrees < -128 || degrees > 128) : (degrees < 0 || degrees > 90))
        return OPRT_INVALID_PARM;
    int raw = zero + degrees*16/5;
    if (raw < 0 || raw > 1000) return OPRT_INVALID_PARM;
    uint8_t packet[] = {255,255,axis,9,3,42,raw>>8,raw & 255,duration_ms>>8,duration_ms & 255,0,0,0};
    return transact(packet, sizeof(packet), NULL);
}

// Limit inrush on the CoreS3 BUS_OUT rail before probing the base.
OPERATE_RET sc_base_power(void)
{
    uint8_t state;
    CHECK(sc_read(AW, 2, &state, 1));
    if (state & 2) return OPRT_OK;
    for (int i = 0; i < 8; ++i) {
        if (sc_write(AW, 2, state | 2) != OPRT_OK) goto fail;
        esp_rom_delay_us(i * 16);
        if (sc_write(AW, 2, state) != OPRT_OK) goto fail;
        esp_rom_delay_us(1000);
    }
    uint8_t actual;
    if (sc_write(AW, 2, state | 2) == OPRT_OK && sc_read(AW, 2, &actual, 1) == OPRT_OK &&
        actual == (state | 2)) return OPRT_OK;
fail:
    for (int i = 0; i < 3; ++i) {
        if (sc_write(AW, 2, state) == OPRT_OK && sc_read(AW, 2, &actual, 1) == OPRT_OK &&
            !(actual & 2)) break;
    }
    return OPRT_COM_ERROR;
}
