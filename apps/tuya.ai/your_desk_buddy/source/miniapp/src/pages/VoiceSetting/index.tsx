import React, { FC, useState, useEffect } from 'react';
import {
  View,
  Image,
  Text,
  location,
  router,
  showLoading,
  hideLoading,
  showToast,
} from '@ray-js/ray';
import { useSelector } from 'react-redux';
import { imgPencilIcon, imgVoicePlayIcon } from '@/res';
import { TopBar, TouchableOpacity } from '@/components';
import Strings from '@/i18n';
import DialogConfirm from '@/components/DialogConfirm';
import { selectSingleAgent } from '@/redux/modules/singleAgentSlice';
import { selectSystemInfo } from '@/redux/modules/systemInfoSlice';
import {
  deleteCloneTimbre,
  renameCloneTimbre,
  loadPanelRoleInfo,
  updatePanelAgentCustomRole,
  loadTimbreDefaults,
} from '@/api/index_highway';
import type { BindRoleType } from '@/api/index_highway';
import { emitter, getTheme, iOSExtractErrorMessage } from '@/utils';
import DialogInput from '@/components/DialogInput';
import { selectAgentInfo, updateAgentInfo } from '@/redux/modules/agentInfoSlice';
import { updateCloneInfo } from '@/redux/modules/cloneInfoSlice';
import styles from './index.module.less';
import store from '../../redux';
import SliderValueItem from './SliderValueItem';

interface RouterSource {
  remainTimes: string;
  lang: string;
  voiceId: string;
  voiceName: string;
  cloneTimbreId?: string;
}

const VoiceSetting: FC = () => {
  const { dispatch } = store;
  const routerSource = location.query as RouterSource;
  const { remainTimes, lang, voiceId, voiceName, cloneTimbreId } = routerSource;
  const { platform } = useSelector(selectSystemInfo);

  const agentInfo = useSelector(selectAgentInfo);
  const { speed = 0, tone = 0 } = agentInfo;

  const [isShowDialog, setIsShowDialog] = useState(false);
  const [themeColor, setThemeColor] = useState(getTheme());
  const [nameText, setNameText] = useState(voiceName);
  const [speedValue, setSpeedValue] = useState(remainTimes !== 'undefined' ? 33 : speed);
  const [toneValue, setToneValue] = useState(remainTimes !== 'undefined' ? 33 : tone);
  const [isShowTextInput, setIsShowTextInput] = useState(false);
  const { roleId, bindRoleType = 0 }: { roleId?: string; bindRoleType?: BindRoleType } =
    useSelector(selectSingleAgent);
  const speedKey = 'speed';
  const toneKey = 'tone';

  const refreshAgentInfo = async () => {
    if (!roleId) return;
    const agentCloudInfo = await loadPanelRoleInfo(roleId, bindRoleType);
    dispatch(
      updateAgentInfo({
        ...agentCloudInfo,
        voiceId: agentCloudInfo.useTimbreId,
        voiceName: agentCloudInfo.useTimbreName,
        lang: agentCloudInfo.useLangCode,
        modelName: agentCloudInfo.useLlmName,
        ...(agentCloudInfo.useTimbreSupportLangList
          ? { supportLangs: agentCloudInfo.useTimbreSupportLangList }
          : {}),
      })
    );
  };

  const handleDeleteClone = () => {
    showLoading({
      title: '',
    });
    return deleteCloneTimbre({ cloneTimbreId })
      .then(async result => {
        if (result !== true) throw new Error('CLONE_DELETE_NOT_CONFIRMED');
        await refreshAgentInfo();
        hideLoading();
        showToast({
          title: Strings.getLang('dsc_delete_success'),
          icon: 'success',
        });
        emitter.emit('refreshVoiceData', '');
        setTimeout(() => {
          router.back();
        }, 300);
      })
      .catch(error => {
        hideLoading();
        if (platform === 'android' && error?.innerError?.errorCode === '138903140') {
          showToast({
            title: error?.innerError?.errorMsg,
            icon: 'error',
          });
        } else if (platform === 'ios' && error?.innerError?.errorMsg) {
          showToast({
            title: iOSExtractErrorMessage(error?.innerError?.errorMsg),
            icon: 'error',
          });
        } else {
          showToast({
            title: Strings.getLang('dsc_delete_fail'),
            icon: 'error',
          });
        }
      });
  };

  const onChangeToneOrSpeed = (sv: number, tv: number) => {
    showLoading({
      title: '',
    });
    updatePanelAgentCustomRole({ roleId, [speedKey]: `${sv}`, [toneKey]: `${tv}` })
      .then(async res => {
        sv >= 0 && setSpeedValue(sv);
        tv >= 0 && setToneValue(tv);
        hideLoading();
        showToast({
          title: Strings.getLang('dsc_edit_success'),
          icon: 'success',
        });
      })
      .catch(() => {
        hideLoading();
        showToast({
          title: Strings.getLang('dsc_edit_fail'),
          icon: 'error',
        });
      });
  };

  const onChangeToneOrSpeedReset = () => {
    showLoading({
      title: '',
    });
    loadTimbreDefaults(voiceId, lang, cloneTimbreId)
      .then(async defaults => {
        const confirmed = await updatePanelAgentCustomRole({
          roleId,
          speed: String(defaults.speed),
          tone: String(defaults.tone),
        });
        if (confirmed !== true) throw new Error('VOICE_DEFAULTS_NOT_CONFIRMED');
        const sv = defaults.speed;
        const tv = defaults.tone;
        sv >= 0 && setSpeedValue(sv);
        tv >= 0 && setToneValue(tv);
        hideLoading();
        showToast({
          title: Strings.getLang('dsc_edit_success'),
          icon: 'success',
        });
      })
      .catch(() => {
        hideLoading();
        showToast({
          title: Strings.getLang('dsc_edit_fail'),
          icon: 'error',
        });
      });
  };

  const deleteClone = () => {
    setIsShowDialog(true);
  };

  useEffect(() => {
    if (!roleId) return;
    loadPanelRoleInfo(roleId, bindRoleType)
      .then(res => {
        setSpeedValue(res.speed);
        setToneValue(res.tone);
      })
      .catch(err => {
        console.log('getAIAgentRoleDetail::err::', err);
      });
  }, [roleId, bindRoleType]);

  const editCloneName = (text: string) => {
    showLoading({
      title: '',
    });
    return renameCloneTimbre({ cloneTimbreId, voiceName: text })
      .then(async result => {
        if (result !== true) throw new Error('CLONE_RENAME_NOT_CONFIRMED');
        setNameText(text);
        await new Promise(resolve => setTimeout(resolve, 300));
        await refreshAgentInfo();
        hideLoading();
        showToast({
          title: Strings.getLang('dsc_edit_success'),
          icon: 'success',
        });
        emitter.emit('refreshVoiceData', '');
      })
      .catch(err => {
        hideLoading();
        showToast({
          title: Strings.getLang('dsc_edit_fail'),
          icon: 'error',
        });
      });
  };

  const editClone = () => {
    router.push(`/cloneVoice?cloneEntry=create&lang=${encodeURIComponent(lang)}`);
    dispatch(updateCloneInfo({ voiceId, lang }));
  };

  return (
    <View className={styles.view}>
      <TopBar title={Strings.getLang('dsc_edit')} backgroundColor="#daecf6" />

      <View className={styles.content}>
        <View className={styles.logoBox}>
          <Image src={imgVoicePlayIcon} className={styles.logo} />
        </View>
        <View className={styles.textBox}>
          <Text className={styles.aiName}>{nameText}</Text>
          {!!cloneTimbreId && (
            <View className={styles.pencilBtn}>
              <TouchableOpacity onClick={() => setIsShowTextInput(true)}>
                <Image src={imgPencilIcon} className={styles.pencilIcon} />
              </TouchableOpacity>
            </View>
          )}
        </View>
        <View className={styles.sliderBox}>
          <SliderValueItem
            instanceId="dsc_speech_rate"
            title={Strings.getLang('dsc_speech_rate')}
            defaultValue={speedValue}
            onValueChange={(value: number) => {
              onChangeToneOrSpeed(value, toneValue);
            }}
          />
        </View>

        <TouchableOpacity
          className={`${styles.btn} ${styles.btnResetSetting}`}
          style={{ backgroundColor: '#FFFFFF', opacity: 1 }}
          onClick={() => {
            onChangeToneOrSpeedReset();
          }}
        >
          <Text className={styles.btnText} style={{ color: themeColor }}>
            {Strings.getLang('dsc_reset_voice_setting')}
          </Text>
        </TouchableOpacity>
        {!!cloneTimbreId && (
          <TouchableOpacity
            className={styles.btn}
            style={{ backgroundColor: '#FFFFFF', opacity: 1 }}
            onClick={editClone}
          >
            <Text className={styles.btnText} style={{ color: themeColor }}>
              {Strings.getLang('gdRecordNewVoice')}
            </Text>
          </TouchableOpacity>
        )}
      </View>

      <DialogConfirm
        visible={isShowDialog}
        title={Strings.getLang('dsc_attention')}
        subTitle={Strings.getLang('dsc_delete_clone_tips')}
        onConfirm={handleDeleteClone}
        onClose={() => setIsShowDialog(false)}
      />
      <DialogInput
        title={Strings.getLang('dsc_name')}
        defaultValue={nameText}
        onChange={editCloneName}
        visible={isShowTextInput}
        onClose={() => setIsShowTextInput(false)}
        tipText={`${Strings.getLang('tip')} ${Strings.getLang('dsc_less_than_4')}`}
        maxLength={4}
      />
    </View>
  );
};

export default VoiceSetting;
