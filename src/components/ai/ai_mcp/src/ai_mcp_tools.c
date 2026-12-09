/**
 * @file ai_mcp_tools.c
 * @brief Register and implement MCP tools for the device.
 * @version 0.1
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 *
 */

#include "tal_api.h"

#include "tuya_ai_agent.h"

#include "ai_manage_mode.h"

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
#include "ai_audio_player.h"
#endif

#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
#include "ai_video_input.h"
#endif

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
#include "ai_picture.h"
#endif

#if defined(ENABLE_COMP_AI_DISPLAY) && (ENABLE_COMP_AI_DISPLAY == 1)
#include "ai_ui_manage.h"
#endif

#include "ai_mcp_server.h"

#include "ai_mcp.h"
/***********************************************************
************************macro define************************
***********************************************************/

/***********************************************************
***********************typedef define***********************
***********************************************************/

/***********************************************************
***********************variable define**********************
***********************************************************/

/***********************************************************
***********************function define**********************
***********************************************************/
static OPERATE_RET __get_device_info(const MCP_PROPERTY_LIST_T *properties, MCP_RETURN_VALUE_T *ret_val,
                                     void *user_data)
{
    cJSON *json = NULL;

    json = cJSON_CreateObject();
    if (!json) {
        PR_ERR("Create JSON object failed");
        return OPRT_MALLOC_FAILED;
    }

    // Implement device info retrieval logic here
    // Add device information
    cJSON_AddStringToObject(json, "model", PROJECT_NAME);
    cJSON_AddStringToObject(json, "serialNumber", "123456789");
    cJSON_AddStringToObject(json, "firmwareVersion", PROJECT_VERSION);

    // Set return value
    ai_mcp_return_value_set_json(ret_val, json);

    return OPRT_OK;
}
#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
static AI_MCP_PHOTO_BEGIN_CB sg_photo_begin;
static AI_MCP_PHOTO_END_CB   sg_photo_end;

void ai_mcp_set_photo_hooks(AI_MCP_PHOTO_BEGIN_CB begin, AI_MCP_PHOTO_END_CB end)
{
    sg_photo_begin = begin;
    sg_photo_end   = end;
}

/**
 * @brief Capture a JPEG and return it as the MCP tool result.
 *
 * @param properties The tool properties, unused by this handler.
 * @param ret_val The tool result that receives the JPEG.
 * @param user_data The tool context, unused by this handler.
 * @return OPRT_OK on success, or the status of the failed capture or result operation.
 */
static OPERATE_RET __take_photo(const MCP_PROPERTY_LIST_T *properties, MCP_RETURN_VALUE_T *ret_val, void *user_data)
{
    uint8_t   *image_data = NULL;
    uint32_t   image_size = 0;
    const bool use_hooks  = sg_photo_begin && sg_photo_end;

    OPERATE_RET rt = use_hooks ? sg_photo_begin() : ai_video_start();
    if (OPRT_OK != rt) {
        return rt;
    }

    if (!use_hooks) {
        tal_system_sleep(3000);
    }

    rt = ai_video_get_jpeg_frame(&image_data, &image_size);
    if (OPRT_OK != rt) {
        PR_ERR("get jpeg frame err, rt:%d", rt);
        goto cleanup;
    }

#if defined(ENABLE_COMP_AI_PICTURE) && (ENABLE_COMP_AI_PICTURE == 1)
    char name[AI_PICTURE_NAME_MAX_LEN + 1] = {0};
    ai_picture_save_to_album(image_data, image_size, NULL, name);

#if defined(ENABLE_COMP_AI_DISPLAY) && (ENABLE_COMP_AI_DISPLAY == 1)
    ai_ui_disp_msg(AI_UI_DISP_USER_IMAGE_LINK, (uint8_t *)name, strlen(name) + 1);
#endif

#endif

    rt = ai_mcp_return_value_set_image(ret_val, MCP_IMAGE_MIME_TYPE_JPEG, image_data, image_size);
    if (OPRT_OK != rt) {
        PR_ERR("set return image err, rt:%d", rt);
    }

cleanup:
    if (image_data) {
        ai_video_jpeg_image_free(&image_data);
    }
    if (use_hooks) {
        sg_photo_end();
    } else {
        const OPERATE_RET stop_rt = ai_video_stop();
        if (OPRT_OK != stop_rt) {
            PR_WARN("stop video err, rt:%d", stop_rt);
        }
    }

    return rt;
}
#endif

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
static OPERATE_RET __set_volume(const MCP_PROPERTY_LIST_T *properties, MCP_RETURN_VALUE_T *ret_val, void *user_data)
{
    uint32_t volume = 50; // default volume

    PR_DEBUG("__set_volume enter");

    // Parse properties to get volume
    for (int i = 0; i < properties->count; i++) {
        MCP_PROPERTY_T *prop = properties->properties[i];
        if (strcmp(prop->name, "volume") == 0 && prop->type == MCP_PROPERTY_TYPE_INTEGER) {
            volume = prop->default_val.int_val;
            break;
        }
    }

    // FIXME: Implement actual volume setting logic here
    ai_audio_player_set_vol(volume);
    PR_DEBUG("set volume to %d", volume);

    // Set return value
    ai_mcp_return_value_set_bool(ret_val, TRUE);

    PR_DEBUG("__set_volume exit");

    return OPRT_OK;
}
#endif
static OPERATE_RET __set_mode(const MCP_PROPERTY_LIST_T *properties, MCP_RETURN_VALUE_T *ret_val, void *user_data)
{
    AI_CHAT_MODE_E mode = 0;

    ai_mode_get_curr_mode(&mode);

    // Parse properties to get volume
    for (int i = 0; i < properties->count; i++) {
        MCP_PROPERTY_T *prop = properties->properties[i];
        if (strcmp(prop->name, "mode") == 0 && prop->type == MCP_PROPERTY_TYPE_INTEGER) {
            mode = prop->default_val.int_val;
            break;
        }
    }

    // Implement actual volume setting logic here
    OPERATE_RET rt = ai_mode_switch(mode);

    PR_DEBUG("set mode to %d rt:%d", mode, rt);

    // Set return value
    ai_mcp_return_value_set_bool(ret_val, (rt == OPRT_OK) ? TRUE : FALSE);

    return OPRT_OK;
}

static OPERATE_RET __ai_mcp_tools_register(void)
{
    OPERATE_RET rt = OPRT_OK;

    // device info get tool
    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD("device_info_get",
                                       "Get device information such as model, serial number, and firmware version.",
                                       __get_device_info, NULL),
                       err);

#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
    // device camera take photo tool
    TUYA_CALL_ERR_GOTO(
        AI_MCP_TOOL_ADD("device_camera_take_photo",
                        "Captures one or more photos using the device camera. \n"
                        "Do NOT call this function when the user mentions printing, print, or printer.\n"
                        "Only use when picture or scene change is detected, for visitor detection, or when the user "
                        "asks for a photo.\n"
                        "Parameters:\n"
                        "- count (int): Number of photos to capture (1-10).\n"
                        "Returns: Captured image(s) in Base64 format.",
                        __take_photo, NULL, MCP_PROP_STR("question", "The question prompting the photo capture."),
                        MCP_PROP_INT_DEF_RANGE("count", "Number of photos to capture (1-10).", 1, 1, 10)),
        err);
#endif

#if defined(ENABLE_COMP_AI_AUDIO) && (ENABLE_COMP_AI_AUDIO == 1)
    // set volume tool
    TUYA_CALL_ERR_GOTO(AI_MCP_TOOL_ADD("device_audio_volume_set",
                                       "Sets the device's volume level.\n"
                                       "Parameters:\n"
                                       "- volume (int): The volume level to set (0-100).\n"
                                       "Response:\n"
                                       "- Returns true if the volume was set successfully.",
                                       __set_volume, NULL,
                                       MCP_PROP_INT_RANGE("volume", "The volume level to set (0-100).", 0, 100)),
                       err);
#endif

    TUYA_CALL_ERR_GOTO(
        AI_MCP_TOOL_ADD("device_audio_mode_set",
                        "Sets the device's chat mode.\n"
                        "Parameters:\n"
                        "- mode (integer): The chat mode (0=hold, 1=key_press, 2=wakeup, 3=free).\n"
                        "Response:\n"
                        "- Returns true if the mode was set successfully.",
                        __set_mode, NULL,
                        MCP_PROP_INT_RANGE("mode", "The chat mode (0=hold, 1=key_press, 2=wakeup, 3=free)", 0, 3)),
        err);

    return OPRT_OK;

err:
    // destroy MCP server on failure
    ai_mcp_server_destroy();

    return rt;
}

static OPERATE_RET __ai_mcp_init(void *data)
{
    OPERATE_RET rt = OPRT_OK;

    // FIXME: Set actual MCP server name and mcp version
    TUYA_CALL_ERR_RETURN(ai_mcp_server_init("Tuya MCP Server", "1.0"));

    TUYA_CALL_ERR_RETURN(__ai_mcp_tools_register());

    PR_DEBUG("MCP Server initialized successfully");

    return rt;
}

OPERATE_RET ai_mcp_init(void)
{
    return tal_event_subscribe(EVENT_MQTT_CONNECTED, "ai_mcp_init", __ai_mcp_init, SUBSCRIBE_TYPE_ONETIME);
}

OPERATE_RET ai_mcp_deinit(void)
{
    ai_mcp_server_destroy();

    PR_DEBUG("MCP Server deinitialized successfully");

    return OPRT_OK;
}
