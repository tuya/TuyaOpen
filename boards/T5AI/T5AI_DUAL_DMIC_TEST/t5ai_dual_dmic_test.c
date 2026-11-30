/**
 * @file t5ai_dual_dmic_test.c
 * @brief T5AI dual digital microphone test board.
 * @version 0.1
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#include "tuya_cloud_types.h"

#include "tal_api.h"

#include "tdd_audio.h"

#include "board_com_api.h"

#define BOARD_SPEAKER_EN_PIN TUYA_GPIO_NUM_26

OPERATE_RET __board_register_audio(void)
{
    OPERATE_RET rt = OPRT_OK;

#if defined(AUDIO_CODEC_NAME)
    TDD_AUDIO_T5AI_T cfg = {0};
    memset(&cfg, 0, sizeof(TDD_AUDIO_T5AI_T));

    cfg.aec_enable       = 1;
    cfg.ai_chn           = TKL_AI_0;
    cfg.sample_rate      = TKL_AUDIO_SAMPLE_16K;
    cfg.data_bits        = TKL_AUDIO_DATABITS_16;
    cfg.channel          = TKL_AUDIO_CHANNEL_MONO;
    cfg.spk_sample_rate  = TKL_AUDIO_SAMPLE_16K;
    cfg.spk_pin          = BOARD_SPEAKER_EN_PIN;
    cfg.spk_pin_polarity = TUYA_GPIO_LEVEL_LOW;

    TUYA_CALL_ERR_RETURN(tdd_audio_register(AUDIO_CODEC_NAME, cfg));
#endif

    return rt;
}

OPERATE_RET board_register_hardware(void)
{
    OPERATE_RET rt = OPRT_OK;

    TUYA_CALL_ERR_LOG(__board_register_audio());

    return OPRT_OK;
}
