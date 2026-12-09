/**
 * @file ai_mcp.h
 * @brief MCP lifecycle and photo capture callback interfaces.
 *
 * The Model Context Protocol (MCP) module provides tool discovery and execution.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 *
 */

#ifndef __AI_MCP_H__
#define __AI_MCP_H__

#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/***********************************************************
************************macro define************************
***********************************************************/

/***********************************************************
***********************typedef define***********************
***********************************************************/

/***********************************************************
********************function declaration********************
***********************************************************/
/**
 * @brief Schedule MCP initialization on the first MQTT connection.
 *
 * @return OPRT_OK on subscription success, or the event subscription error.
 */
OPERATE_RET ai_mcp_init(void);

/**
 * @brief Destroy the MCP server.
 *
 * @return OPRT_OK after destroying the server.
 */
OPERATE_RET ai_mcp_deinit(void);

#if defined(ENABLE_COMP_AI_VIDEO) && (ENABLE_COMP_AI_VIDEO == 1)
typedef OPERATE_RET (*AI_MCP_PHOTO_BEGIN_CB)(void);
typedef void (*AI_MCP_PHOTO_END_CB)(void);

/**
 * @brief Register callbacks for MCP photo capture.
 *
 * MCP invokes the end callback after every successful begin, including when capture fails.
 * If either callback is NULL, MCP uses its default capture flow.
 *
 * @param begin The callback that prepares capture and returns OPRT_OK when ready.
 * @param end The callback that releases resources after the capture attempt.
 * @warning Register the callbacks before calling ai_mcp_init().
 */
void ai_mcp_set_photo_hooks(AI_MCP_PHOTO_BEGIN_CB begin, AI_MCP_PHOTO_END_CB end);
#endif

#ifdef __cplusplus
}
#endif

#endif /* __AI_MCP_H__ */
