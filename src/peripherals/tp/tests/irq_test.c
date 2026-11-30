/**
 * @file irq_test.c
 * @brief Exercise production CST816X/TDL/LVGL port with mocked hardware.
 * @copyright Copyright (c) 2026 Tuya Inc. All Rights Reserved.
 */
#include "tdd_tp_cst816x.h"
#include "tkl_i2c.h"
#include "src/indev/lv_indev_private.h"
#include "../../../liblvgl/v9/port/lv_port_indev.c"
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x))                                                                                                      \
            return __LINE__;                                                                                           \
    } while (0)
static uint8_t         heap[16384] __attribute__((aligned(8)));
static unsigned        used, reads, wakes, in_isr, bad_isr, irq_enabled, irq_fail, live_sems, read_fail;
static uint8_t         report[13];
static TUYA_GPIO_IRQ_T irq_cfg;
static lv_indev_t      indevs[8];
static unsigned        indev_count;
static lv_indev_data_t sample;
void tuya_list_add(const P_LIST_HEAD node, const P_LIST_HEAD head)
{
    node->next = head->next;
    node->prev = head;
    head->next->prev = node;
    head->next = node;
}
void tuya_list_del(const P_LIST_HEAD node)
{
    node->prev->next = node->next;
    node->next->prev = node->prev;
}
void                   _fini(void) {}
void                  *tal_malloc(size_t n)
{
    n       = (n + 7) & ~7U;
    void *p = heap + used;
    used += n;
    return used <= sizeof(heap) ? p : NULL;
}
void tal_free(void *p)
{
    (void)p;
}
OPERATE_RET tal_log_print_secure(BOOL_T c, TAL_LOG_LEVEL_E l, const char *f, int line, const char *fmt, ...)
{
    return OPRT_OK;
}
void        tal_system_sleep(uint32_t ms) {}
OPERATE_RET tal_mutex_create_init(MUTEX_HANDLE *h)
{
    *h = (void *)1;
    return OPRT_OK;
}
OPERATE_RET tal_mutex_lock(MUTEX_HANDLE h)
{
    bad_isr += in_isr;
    return OPRT_OK;
}
OPERATE_RET tal_mutex_unlock(MUTEX_HANDLE h)
{
    return OPRT_OK;
}
OPERATE_RET tal_semaphore_create_init(SEM_HANDLE *h, uint32_t cnt, uint32_t max)
{
    *h              = tal_malloc(4);
    *(unsigned *)*h = cnt;
    live_sems++;
    return OPRT_OK;
}
OPERATE_RET tal_semaphore_post(SEM_HANDLE h)
{
    *(unsigned *)h = 1;
    return OPRT_OK;
}
OPERATE_RET tal_semaphore_wait(SEM_HANDLE h, uint32_t ms)
{
    if (!*(unsigned *)h)
        return OPRT_OS_ADAPTER_SEM_WAIT_TIMEOUT;
    *(unsigned *)h = 0;
    return OPRT_OK;
}
OPERATE_RET tal_semaphore_release(SEM_HANDLE h)
{
    live_sems--;
    return OPRT_OK;
}
void lv_vendor_wake(void)
{
    wakes++;
}
lv_indev_t *lv_indev_create(void)
{
    return &indevs[indev_count++];
}
void lv_indev_delete(lv_indev_t *d) {}
void lv_indev_set_type(lv_indev_t *d, lv_indev_type_t type)
{
    d->type = type;
}
void lv_indev_set_read_cb(lv_indev_t *d, lv_indev_read_cb_t cb)
{
    d->read_cb = cb;
}
void lv_indev_set_mode(lv_indev_t *d, lv_indev_mode_t mode)
{
    d->mode = mode;
}
lv_indev_t *lv_indev_get_next(lv_indev_t *d)
{
    return &indevs[0];
}
void lv_indev_read(lv_indev_t *d)
{
    bad_isr += in_isr;
    d->read_cb(d, &sample);
}
OPERATE_RET tkl_gpio_init(TUYA_GPIO_NUM_E p, const TUYA_GPIO_BASE_CFG_T *c)
{
    return OPRT_OK;
}
OPERATE_RET tkl_gpio_write(TUYA_GPIO_NUM_E p, TUYA_GPIO_LEVEL_E v)
{
    return OPRT_OK;
}
/* INT has returned high before the LVGL task executes. */
OPERATE_RET tkl_gpio_read(TUYA_GPIO_NUM_E p, TUYA_GPIO_LEVEL_E *v)
{
    *v = TUYA_GPIO_LEVEL_HIGH;
    return OPRT_OK;
}
OPERATE_RET tkl_gpio_irq_init(TUYA_GPIO_NUM_E p, const TUYA_GPIO_IRQ_T *c)
{
    irq_cfg = *c;
    return irq_fail ? OPRT_COM_ERROR : OPRT_OK;
}
OPERATE_RET tkl_gpio_irq_enable(TUYA_GPIO_NUM_E p)
{
    irq_enabled = 1;
    return OPRT_OK;
}
OPERATE_RET tkl_gpio_irq_disable(TUYA_GPIO_NUM_E p)
{
    irq_enabled = 0;
    return OPRT_OK;
}
OPERATE_RET tkl_i2c_init(TUYA_I2C_NUM_E p, const TUYA_IIC_BASE_CFG_T *c)
{
    return OPRT_OK;
}
OPERATE_RET tkl_i2c_deinit(TUYA_I2C_NUM_E p)
{
    return OPRT_OK;
}
void        tdd_tp_i2c_pinmux_config(TDD_TP_I2C_CFG_T *c) {}
OPERATE_RET tdd_tp_i2c_port_read(TUYA_I2C_NUM_E p, uint16_t a, uint16_t r, uint8_t rn, uint8_t *d, uint8_t n)
{
    bad_isr += in_isr;
    if (r == REG_STATUS) {
        reads++;
        if (read_fail)
            return OPRT_COM_ERROR;
        memcpy(d, report, n);
    } else
        *d = 0xB5;
    return OPRT_OK;
}
OPERATE_RET tdd_tp_i2c_port_write(TUYA_I2C_NUM_E p, uint16_t a, uint16_t r, uint8_t rn, uint8_t *d, uint8_t n)
{
    bad_isr += in_isr;
    return OPRT_OK;
}
static void fire(void)
{
    in_isr = 1;
    irq_cfg.cb(irq_cfg.arg);
    in_isr = 0;
}
int test_main(void)
{
    TDD_TP_CST816X_INFO_T cfg = {0};
    cfg.intr_pin              = 4;
    cfg.rst_pin               = TUYA_GPIO_NUM_MAX;
    cfg.tp_cfg.x_max          = 360;
    cfg.tp_cfg.y_max          = 360;
    CHECK(tdd_tp_i2c_cst816x_register("irq", &cfg) == OPRT_OK);
    lv_port_indev_init("irq");
    LV_INDEV_TP_NODE_T *node = __find_touchpad_node_by_hdl(tdl_tp_find_dev("irq"));
    CHECK(node && node->irq_mode && irq_enabled && live_sems == 1);
    CHECK(node->lv_indev->mode == LV_INDEV_MODE_EVENT && irq_cfg.mode == TUYA_GPIO_IRQ_FALL);
    lv_port_indev_process_pending();
    CHECK(reads == 1 && sample.state == LV_INDEV_STATE_RELEASED);
    for (unsigned i = 0; i < 20; i++) {
        lv_port_indev_process_pending();
        lv_indev_read(node->lv_indev);
    }
    CHECK(reads == 1); /* No idle I2C polling. */
    report[REG_FINGER_NUM] = 1;
    report[REG_XPOS_LOW]   = 120;
    report[REG_YPOS_LOW]   = 80;
    unsigned before        = reads;
    fire();
    CHECK(wakes >= 2 && reads == before && !bad_isr);
    lv_port_indev_process_pending();
    CHECK(reads == before + 1 && sample.state == LV_INDEV_STATE_PRESSED && sample.point.x == 120 &&
          sample.point.y == 80);
    for (unsigned i = 0; i < 20; i++)
        lv_indev_read(node->lv_indev);
    CHECK(reads == before + 1 && sample.state == LV_INDEV_STATE_PRESSED); /* Hold/long press. */
    report[REG_XPOS_LOW] = 150;
    fire();
    lv_port_indev_process_pending();
    CHECK(sample.state == LV_INDEV_STATE_PRESSED && sample.point.x == 150); /* Drag. */
    read_fail = 1;
    fire();
    lv_port_indev_process_pending();
    CHECK(sample.state == LV_INDEV_STATE_PRESSED && sample.point.x == 150); /* No false release on error. */
    read_fail              = 0;
    report[REG_FINGER_NUM] = 0;
    /* Recover the failed report even if no further GPIO edge arrives. */
    lv_port_indev_process_pending();
    CHECK(sample.state == LV_INDEV_STATE_RELEASED && sample.point.x == 150);
    before = reads;
    lv_port_indev_process_pending();
    CHECK(reads == before && !bad_isr);
    tuya_list_del(&node->node);
    __release_touchpad_node(node);
    CHECK(!irq_enabled && !live_sems);
    cfg.intr_pin = TUYA_GPIO_NUM_MAX;
    CHECK(tdd_tp_i2c_cst816x_register("poll", &cfg) == OPRT_OK);
    lv_port_indev_init("poll");
    node = __find_touchpad_node_by_hdl(tdl_tp_find_dev("poll"));
    CHECK(node && !node->irq_mode && !live_sems);
    report[REG_FINGER_NUM] = 1;
    lv_indev_read(node->lv_indev);
    CHECK(sample.state == LV_INDEV_STATE_PRESSED);
    tuya_list_del(&node->node);
    __release_touchpad_node(node);
    cfg.intr_pin = 4;
    irq_fail     = 1;
    CHECK(tdd_tp_i2c_cst816x_register("fail", &cfg) == OPRT_OK);
    lv_port_indev_init("fail");
    CHECK(!__find_touchpad_node_by_hdl(tdl_tp_find_dev("fail")) && !irq_enabled && !live_sems);
    return 0;
}
