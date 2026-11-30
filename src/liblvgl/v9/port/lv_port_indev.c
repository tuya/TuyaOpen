/**
 * @file lv_port_indev_templ.c
 *
 */

/*********************
 *      INCLUDES
 *********************/
#include "tal_api.h"
#include "lv_port_indev.h"
#include "tuya_list.h"
#include "lv_vendor.h"

#ifdef ENABLE_LVGL_TP
#include "tdl_tp_manage.h"
#endif

#ifdef ENABLE_LVGL_ENCODER
#include "tdl_encoder_manage.h"
#endif

/*********************
 *      DEFINES
 *********************/

/**********************
 *      TYPEDEFS
 **********************/
#ifdef ENABLE_LVGL_TP
typedef struct {
    struct tuya_list_head   node;
    lv_indev_t             *lv_indev;
    TDL_TP_HANDLE_T         tp_hdl;
    int32_t                 last_x;
    int32_t                 last_y;
    SEM_HANDLE              irq_sem;
    bool                    irq_mode;
    bool                    irq_read;
    bool                    read_retry;
    lv_indev_state_t        last_state;
}LV_INDEV_TP_NODE_T;
#endif
/**********************
 *  STATIC PROTOTYPES
 **********************/
#ifdef ENABLE_LVGL_TP
static LV_INDEV_TP_NODE_T *__find_touchpad_node_by_hdl(TDL_TP_HANDLE_T tp_hdl);
static LV_INDEV_TP_NODE_T *__find_touchpad_node_by_lv_indev(lv_indev_t * lv_indev);
static lv_indev_t *__find_tp_lv_indev_by_name(char *device);
static LV_INDEV_TP_NODE_T *__create_touchpad_node(TDL_TP_HANDLE_T tp_hdl);
static void __release_touchpad_node(LV_INDEV_TP_NODE_T *node);
static void touchpad_read(lv_indev_t *indev, lv_indev_data_t *data);
#endif

#ifdef ENABLE_LVGL_ENCODER
static void encoder_init(void);
static void encoder_read(lv_indev_t *indev, lv_indev_data_t *data);
#endif
/**********************
 *  STATIC VARIABLES
 **********************/
#ifdef ENABLE_LVGL_ENCODER
static lv_indev_t *indev_encoder;
static TDL_ENCODER_HANDLE sg_encoder_handle;
#endif

#ifdef ENABLE_LVGL_TP
static struct tuya_list_head sg_lv_indev_tp_list = LIST_HEAD_INIT(sg_lv_indev_tp_list);
#endif

/**********************
 *      MACROS
 **********************/

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

void lv_port_indev_init(char *device)
{
    /**
     * Here you will find example implementation of input devices supported by LittelvGL:
     *  - Touchpad
     *  - Mouse (with cursor support)
     *  - Keypad (supports GUI usage only with key)
     *  - Encoder (supports GUI usage only with: left, right, push)
     *  - Button (external buttons to press points on the screen)
     *
     *  The `..._read()` function are only examples.
     *  You should shape them according to your hardware
     */

    /*------------------
     * Touchpad
     * -----------------*/
#ifdef ENABLE_LVGL_TP
    /*Initialize your touchpad if you have*/
    TDL_TP_HANDLE_T tp_hdl = tdl_tp_find_dev(device);
    if(NULL == tp_hdl) {
        PR_ERR("touchpad dev %s not found", device); 
    }

    LV_INDEV_TP_NODE_T *tp_node = __create_touchpad_node(tp_hdl);
    if(NULL == tp_node) {
        PR_ERR("create touchpad node failed"); 
        return;
    }

    tuya_list_add(&tp_node->node, &sg_lv_indev_tp_list);
#endif

    /*------------------
     * Encoder
     * -----------------*/
#ifdef ENABLE_LVGL_ENCODER
    /*Initialize your encoder if you have*/
    encoder_init();

    /*Register a encoder input device*/
    indev_encoder = lv_indev_create();
    lv_indev_set_type(indev_encoder, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_read_cb(indev_encoder, encoder_read);
#endif
}

lv_indev_t *lv_port_get_lv_indev_by_name(char *device)
{
    lv_indev_t *in_dev = NULL;

#ifdef ENABLE_LVGL_TP
    in_dev = __find_tp_lv_indev_by_name(device);
    if(in_dev != NULL) {
        return in_dev;
    }
#endif

    return in_dev;
}

/**********************
 *   STATIC FUNCTIONS
 **********************/

/*------------------
 * Touchpad
 * -----------------*/
#ifdef ENABLE_LVGL_TP
static void touchpad_irq_notify(void *arg)
{
    LV_INDEV_TP_NODE_T *node = arg;
    /* Both posts are ISR-safe on interrupt-capable platforms. No I2C or LVGL here. */
    tal_semaphore_post(node->irq_sem);
    lv_vendor_wake();
}

static LV_INDEV_TP_NODE_T *__find_touchpad_node_by_hdl(TDL_TP_HANDLE_T tp_hdl)
{
    LV_INDEV_TP_NODE_T *tp_node = NULL;
    struct tuya_list_head *pos = NULL;

    if(NULL == tp_hdl) {
        return NULL;
    }

    tuya_list_for_each(pos, &sg_lv_indev_tp_list) {
        tp_node = tuya_list_entry(pos, LV_INDEV_TP_NODE_T, node);
        if (tp_node->tp_hdl == tp_hdl) {
            return tp_node;
        }
    }

    return NULL;
}
static LV_INDEV_TP_NODE_T *__find_touchpad_node_by_lv_indev(lv_indev_t * lv_indev)
{
    LV_INDEV_TP_NODE_T *tp_node = NULL;
    struct tuya_list_head *pos = NULL;

    if(NULL == lv_indev) {
        lv_indev = lv_indev_get_next(NULL);
    }

    tuya_list_for_each(pos, &sg_lv_indev_tp_list) {
        tp_node = tuya_list_entry(pos, LV_INDEV_TP_NODE_T, node);
        if (tp_node->lv_indev == lv_indev) {
            return tp_node;
        }
    }

    return NULL;
}

static lv_indev_t *__find_tp_lv_indev_by_name(char *device)
{
    TDL_TP_HANDLE_T tp_hdl = NULL;
    LV_INDEV_TP_NODE_T *tp_node = NULL;

    tp_hdl = tdl_tp_find_dev(device);
    if(NULL == tp_hdl) {
        PR_ERR("touchpad dev %s not found", device);
        return NULL;
    }
    
    tp_node = __find_touchpad_node_by_hdl(tp_hdl);
    if(NULL == tp_node) {
        PR_ERR("lv touchpad node not found");   
        return NULL;
    }

    return tp_node->lv_indev;
}

/*Initialize your touchpad*/
static LV_INDEV_TP_NODE_T *__create_touchpad_node(TDL_TP_HANDLE_T tp_hdl)
{
    OPERATE_RET rt = OPRT_OK;
    LV_INDEV_TP_NODE_T *tp_node = NULL;

    NEW_LIST_NODE(LV_INDEV_TP_NODE_T, tp_node);
    if (NULL == tp_node) {
        return NULL;
    }
    memset(tp_node, 0, sizeof(LV_INDEV_TP_NODE_T));

    tp_node->tp_hdl = tp_hdl;
    TUYA_CALL_ERR_GOTO(tdl_tp_dev_open(tp_hdl), __CREATE_ERR);

    /*Register a touchpad input device*/
    tp_node->lv_indev = lv_indev_create();
    if (tp_node->lv_indev == NULL) {
        goto __CREATE_ERR;
    }
    lv_indev_set_type(tp_node->lv_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(tp_node->lv_indev, touchpad_read);

    TUYA_CALL_ERR_GOTO(tal_semaphore_create_init(&tp_node->irq_sem, 0, 1), __CREATE_ERR);
    rt = tdl_tp_dev_set_irq_notify(tp_hdl, touchpad_irq_notify, tp_node);
    if (rt == OPRT_OK) {
        tp_node->irq_mode = true;
        lv_indev_set_mode(tp_node->lv_indev, LV_INDEV_MODE_EVENT);
        /* Also fetch a finger that was already down when the IRQ was enabled. */
        touchpad_irq_notify(tp_node);
        PR_NOTICE("LVGL touch input: GPIO interrupt mode");
    } else if (rt == OPRT_NOT_SUPPORTED) {
        tal_semaphore_release(tp_node->irq_sem);
        tp_node->irq_sem = NULL;
        PR_NOTICE("LVGL touch input: polling (driver has no IRQ support)");
    } else {
        PR_ERR("touchpad IRQ setup failed: %d", rt);
        goto __CREATE_ERR;
    }

    return tp_node;

__CREATE_ERR:
    __release_touchpad_node(tp_node);

    return NULL;
}

static void __release_touchpad_node(LV_INDEV_TP_NODE_T *node)
{
    if(NULL == node) {
        return;
    }

    if(node->lv_indev) { 
        lv_indev_delete(node->lv_indev);
        node->lv_indev = NULL;
    }

    if(node->tp_hdl) {
        tdl_tp_dev_close(node->tp_hdl);
        node->tp_hdl = NULL;
    }

    if (node->irq_sem != NULL) {
        tal_semaphore_release(node->irq_sem);
    }

    if(node) {
        tal_free(node);
        node = NULL;
    }
}

/*Will be called by the library to read the touchpad*/
static void touchpad_read(lv_indev_t *indev_drv, lv_indev_data_t *data)
{
    LV_INDEV_TP_NODE_T *tp_node = NULL;
    uint8_t point_num = 0;
    TDL_TP_POS_T point;

    tp_node = __find_touchpad_node_by_lv_indev(indev_drv);
    if(NULL == tp_node) {
        PR_ERR("touchpad node not found"); 
        return;
    }

    /* LVGL may run this callback for long-press timing. Reuse the cached report
     * unless hardware has notified us; an idle INT level is not a release. */
    if (!tp_node->irq_mode || tp_node->irq_read || tal_semaphore_wait(tp_node->irq_sem, 0) == OPRT_OK) {
        tp_node->irq_read   = false;
        tp_node->read_retry = tdl_tp_dev_read(tp_node->tp_hdl, 1, &point, &point_num) != OPRT_OK;
        if (!tp_node->read_retry) {
            tp_node->last_state = point_num ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
            if (point_num) {
                tp_node->last_x = point.x;
                tp_node->last_y = point.y;
            }
        }
    }
    data->state = tp_node->last_state;
    /*Save the pressed coordinates and the state*/

    /*Set the last pressed coordinates*/
    data->point.x = tp_node->last_x;
    data->point.y = tp_node->last_y;
}
#endif

/* Called by the LVGL task while holding the display mutex. */
void lv_port_indev_process_pending(void)
{
#ifdef ENABLE_LVGL_TP
    struct tuya_list_head *pos;
    tuya_list_for_each(pos, &sg_lv_indev_tp_list)
    {
        LV_INDEV_TP_NODE_T *node     = tuya_list_entry(pos, LV_INDEV_TP_NODE_T, node);
        bool                notified = node->irq_mode && tal_semaphore_wait(node->irq_sem, 0) == OPRT_OK;
        /* Retry a failed report on the next task cycle, including a lost release. */
        if (node->irq_mode && (notified || node->read_retry)) {
            node->irq_read = true;
            lv_indev_read(node->lv_indev);
        }
    }
#endif
}

/*------------------
 * Encoder
 * -----------------*/
#ifdef ENABLE_LVGL_ENCODER
static void encoder_init(void)
{
    TDL_ENCODER_CFG_T cfg = {
        .click_ms = 300U,
        .long_press_ms = 1500U,
        .long_hold_ms = 100U,
    };
    OPERATE_RET rt;

    sg_encoder_handle = tdl_encoder_find_dev(ENCODER_NAME);
    if (sg_encoder_handle == NULL) {
        PR_ERR("encoder dev %s not found", ENCODER_NAME);
        return;
    }

    rt = tdl_encoder_open(&sg_encoder_handle, &cfg);
    if (rt != OPRT_OK) {
        PR_ERR("open encoder %s failed: %d", ENCODER_NAME, rt);
        sg_encoder_handle = NULL;
    }
}

static void encoder_read(lv_indev_t *indev_drv, lv_indev_data_t *data)
{
    int32_t delta = 0;
    uint8_t pressed = 0;

    (void)indev_drv;
    if (sg_encoder_handle != NULL) {
        (void)tdl_encoder_read_delta(sg_encoder_handle, &delta);
        (void)tdl_encoder_read_button(sg_encoder_handle, &pressed);
    }

    if (delta > INT16_MAX) {
        delta = INT16_MAX;
    } else if (delta < INT16_MIN) {
        delta = INT16_MIN;
    }

    data->enc_diff = (int16_t)delta;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
#endif
