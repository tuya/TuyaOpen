#include <assert.h>
#include <string.h>
#include "internal.h"

typedef int MUTEX_HANDLE;
typedef struct { int baud_rate, data_bits, stop_bits, parity, source_clk; } uart_config_t;
enum {UART_NUM_1=1, UART_PIN_NO_CHANGE=-1, UART_DATA_8_BITS=8, UART_STOP_BITS_1=1,
      UART_PARITY_DISABLE=0, UART_SCLK_DEFAULT=0};
#define uart_param_config(p,c) ((c)->baud_rate != 1000000)
#define uart_set_pin(p,t,r,x,y) ((t)!=6 || (r)!=7)
#define uart_driver_install(...) 0
#define uart_driver_delete(...) ((void)0)
#define tal_mutex_create_init(m) (*(m)=1,0)
#define tal_mutex_lock(m) 0
#define tal_mutex_unlock(m) ((void)0)
#define tal_system_sleep(ms) ((void)0)
#define esp_rom_delay_us(us) ((void)0)
#define uart_wait_tx_done(...) 0
#define uart_flush_input(p) 0
#define pdMS_TO_TICKS(t) (t)

static unsigned char sent[13], reply[] = {255,255,1,4,0,1,204,45};
static int writes, cursor;
static int uart_write_bytes(int port, const void *p, int len)
{
    assert(port == 1 && len <= sizeof(sent));
    memcpy(sent,p,len);
    writes++;
    return len;
}
static int uart_read_bytes(int port, unsigned char *data, size_t len, int ticks)
{
    if (cursor == sizeof(reply)) return 0;
    *data = reply[cursor++];
    return 1;
}
int sc_update(uint8_t dev, uint8_t reg, uint8_t mask, uint8_t value)
{
    assert(dev == PY32 && reg == 5 && mask == 1);
    return 0;
}
int sc_write(uint8_t dev, uint8_t reg, uint8_t value) {return -1;}
int sc_read(uint8_t dev, uint8_t reg, uint8_t *data, size_t n) {return -1;}
#include "../idf/servo.c"

int main(void)
{
    assert(!sc_servo_init());
    assert(stackchan_move(STACKCHAN_YAW,0,460,200) != 0);
    assert(!stackchan_servo_power(true));
    assert(stackchan_move(STACKCHAN_PITCH,-1,620,100) != 0);
    assert(stackchan_move(STACKCHAN_YAW,129,460,100) != 0);
    assert(stackchan_move(STACKCHAN_PITCH,90,900,100) != 0);
    assert(stackchan_move(STACKCHAN_YAW,0,460,1) != 0);
    assert(!writes);
    assert(!stackchan_move(STACKCHAN_YAW,0,460,200));
    const uint8_t expected[] = {255,255,1,9,3,42,1,204,0,200,0,0,51};
    assert(!memcmp(sent,expected,sizeof(sent)));
    uint16_t position = 0;
    assert(!stackchan_servo_position(STACKCHAN_YAW,&position) && position == 460);
    cursor = 0;
    reply[7]++;
    assert(stackchan_servo_position(STACKCHAN_YAW,&position) != 0);
    assert(!stackchan_servo_power(false));
    assert(stackchan_move(STACKCHAN_PITCH,0,620,100) != 0);
}
