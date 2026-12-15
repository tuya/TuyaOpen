import React, { FC, useCallback, useEffect, useRef, useState } from 'react';
import { View, Text, Image, location, showToast, navigateBack } from '@ray-js/ray';
import { Button, Loading } from '@ray-js/smart-ui';
import { TopBar, TouchableOpacity, NoData } from '@/components';
import Strings from '@/i18n';
import { getPanelAgentConfigAvatarList } from '@/api/index_highway';
import { getPanelErrorMessage } from '@/api/panelError';
import { updateRoleInfo } from '@/redux/modules/roleInfoSlice';
import store from '../../redux';
import styles from './index.module.less';

interface RouterSource {
  templateRoleId?: string;
}
const AvatarSelect: FC = () => {
  const { dispatch } = store;
  const routerSource = location.query as RouterSource;
  const [avatarList, setAvatarList] = useState<Array<{ avatarId: string; url: string }>>([]);
  const [loading, setLoading] = useState(true);
  const [failed, setFailed] = useState(false);
  const [loadError, setLoadError] = useState<unknown>(null);
  const mounted = useRef(false);
  const pending = useRef(false);
  const { templateRoleId } = routerSource;

  const loadAvatars = useCallback(async () => {
    if (pending.current) return;
    pending.current = true;
    setLoading(true);
    setFailed(false);
    setLoadError(null);
    try {
      const result = await getPanelAgentConfigAvatarList();
      if (mounted.current) setAvatarList(result);
    } catch (error) {
      if (mounted.current) {
        setLoadError(error);
        setFailed(true);
      }
    } finally {
      pending.current = false;
      if (mounted.current) setLoading(false);
    }
  }, []);

  useEffect(() => {
    mounted.current = true;
    loadAvatars();
    return () => {
      mounted.current = false;
    };
  }, [loadAvatars]);

  const handleSelectAvatar = async (avatarUrl: string) => {
    try {
      dispatch(updateRoleInfo({ roleImgUrl: avatarUrl, roleTemplateId: templateRoleId }));
      navigateBack({});
    } catch (error) {
      showToast({
        title: Strings.getLang('save_failed'),
        icon: 'error',
      });
    }
  };

  return (
    <View className={styles.view}>
      <TopBar title={Strings.getLang('select_avatar')} backgroundColor="#daecf6" />

      <View className={styles.content}>
        {loading ? (
          <View className={styles.noDataBox}>
            <Loading type="spinner" size="20px" />
            <Text>{Strings.getLang('gdRoleEditLoading')}</Text>
          </View>
        ) : failed ? (
          <View className={styles.noDataBox}>
            <Text>{getPanelErrorMessage(loadError, Strings.getLang('gdAvatarsLoadFailed'))}</Text>
            <Button size="small" plain round onClick={loadAvatars}>
              {Strings.getLang('gdRetry')}
            </Button>
          </View>
        ) : avatarList.length > 0 ? (
          <View className={styles.gridContainer}>
            {avatarList?.map((avatar, index) => (
              <TouchableOpacity
                key={avatar.avatarId || index}
                className={styles.avatarItem}
                onClick={() => handleSelectAvatar(avatar.url)}
              >
                <Image src={avatar.url} className={styles.avatarImage} />
              </TouchableOpacity>
            ))}
          </View>
        ) : (
          <View className={styles.noDataBox}>
            <NoData
              tip={Strings.getLang('gdNoAvatars')}
              style={{ marginTop: '40rpx', marginBottom: '350rpx' }}
            />
          </View>
        )}
      </View>
    </View>
  );
};

export default AvatarSelect;
