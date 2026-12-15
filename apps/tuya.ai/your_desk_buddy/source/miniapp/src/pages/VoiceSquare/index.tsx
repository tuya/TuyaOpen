import React, {
  FC,
  useCallback,
  useEffect,
  useMemo,
  useState,
  useRef,
  useLayoutEffect,
} from 'react';
import {
  View,
  Text,
  router,
  registerMQTTProtocolListener,
  onMqttMessageReceived,
  offMqttMessageReceived,
  createInnerAudioContext,
  usePageEvent,
  ScrollView,
  hideLoading,
  showLoading,
  showToast,
  location,
  navigateBack,
  Image,
  onWindowResize,
  offWindowResize,
  getBoundingClientRect,
  getElementById,
  getDevInfo,
} from '@ray-js/ray';
import { useSelector } from 'react-redux';
import _ from 'lodash';
import { Skeleton } from '@ray-js/smart-ui';
import { NoData, TagBar, TopBar, TouchableOpacity } from '@/components';
import Strings from '@/i18n';
import { CloudVoiceItem, GetListParams } from '@/typings/api';
import {
  loadPanelRoleInfo,
  getTimbreMarketList,
  getCloneTimbreList,
  updatePanelAgentCustomRole,
  getOrCreateCloneTimbreSampleUrl,
} from '@/api/index_highway';
import type { BindRoleType } from '@/api/index_highway';
import { getPanelErrorMessage } from '@/api/panelError';
import { selectAgentInfo, updateAgentInfo } from '@/redux/modules/agentInfoSlice';
import { updateCloneInfo } from '@/redux/modules/cloneInfoSlice';
import { selectSystemInfo } from '@/redux/modules/systemInfoSlice';
import { selectSingleAgent } from '@/redux/modules/singleAgentSlice';
import { selectUiState, updateUiState } from '@/redux/modules/uiStateSlice';
import { selectRoleInfo, updateRoleInfo } from '@/redux/modules/roleInfoSlice';
import usePanelConfigs from '@/hooks/usePanelConfig';

import { initVoiceList, selectVoiceList, updateVoiceList } from '@/redux/modules/voiceListSlice';
import { emitter, getTheme, iOSExtractErrorMessage, getHighPower } from '@/utils';
import SearchBar from '@/components/SearchBar';
import { imgFree } from '@/res';
import styles from './index.module.less';
import store from '../../redux';
import VoiceItem from './VoiceItem';

const voicePageSize = 200;

// The template's role editor only selects recommended voices. Mount legacy
// clone capability loading exclusively for the separate non-role entry.
const CloneCapability: FC<{ onChange: (supported: boolean) => void }> = ({ onChange }) => {
  const supported = !!usePanelConfigs();
  useEffect(() => onChange(supported), [onChange, supported]);
  return null;
};

const VoiceSquare: FC = () => {
  const routerParams = location.query as any;
  const selectedLang = routerParams.lang || 'zh';
  const { squareEntry, selectedVoiceId } = routerParams;
  const isRoleEntry = squareEntry === 'role';

  const [isCloneSupport, setIsCloneSupport] = useState(true);
  const { cloneDone } = useSelector(selectUiState);
  const [themeColor, setThemeColor] = useState(getTheme());
  const currentAudioContext = useRef(null);
  const isTagAutoSelected = useRef<boolean>(false);
  const [resList, setResList] = useState([]);
  const [selectVoiceIdState, setSelectVoiceId] = useState(selectedVoiceId);
  const [draftVoiceId, setDraftVoiceId] = useState(selectedVoiceId || '');
  const {
    agentId = 0,
    roleId,
    bindRoleType = 0,
  }: { agentId?: number; roleId?: string; bindRoleType?: BindRoleType } = useSelector(
    selectSingleAgent
  );
  const { screenHeight } = useSelector(selectSystemInfo);
  const [windowHeight, setWindowHeight] = useState(screenHeight);
  const [scrollTop, setScrollTop] = useState(0);
  const [voiceLoading, setVoiceLoading] = useState(false);
  const [cloneLoading, setCloneLoading] = useState(false);
  const [voiceError, setVoiceError] = useState<{ error: unknown; params: GetListParams } | null>(
    null
  );
  const [cloneError, setCloneError] = useState<{ error: unknown } | null>(null);
  const voicePage = useRef({
    current: 0,
    hasMore: false,
    keyWord: '',
    loading: false,
    requestId: 0,
  });
  const cloneRequestId = useRef(0);
  const [tagName, setTagName] = useState('');
  const [cloneHighAbility, setCloneHighAbility] = useState(false);

  useLayoutEffect(() => {
    const handleWindowResize = res => {
      setWindowHeight(res.size.windowHeight);
    };

    onWindowResize && onWindowResize(handleWindowResize);

    return () => {
      offWindowResize && offWindowResize(handleWindowResize);
    };
  }, []);

  useEffect(() => {
    if (!isRoleEntry && cloneDone) {
      setTag('mine');
    }
  }, [cloneDone, isRoleEntry]);

  const tags = useMemo(() => {
    const permissions = [{ text: Strings.getLang('dsc_tags_recommend'), key: 'recommend' }];
    if (!isRoleEntry && isCloneSupport && cloneHighAbility) {
      permissions.unshift({ text: Strings.getLang('dsc_tags_mine_new'), key: 'mine' });
    }
    return permissions;
  }, [isRoleEntry, isCloneSupport, cloneHighAbility]);
  const { dispatch } = store;
  const { list } = useSelector(selectVoiceList);
  const agentInfo = useSelector(selectAgentInfo);
  const roleInfo = useSelector(selectRoleInfo);
  const checkedVoiceId =
    squareEntry === 'role' ? draftVoiceId : roleInfo?.voiceId || selectedVoiceId;
  const { platform } = useSelector(selectSystemInfo);
  const [tag, setTag] = useState('recommend');
  const [searchText, setSearchText] = useState('');
  const loading = tag === 'mine' ? cloneLoading : voiceLoading;
  const loadError = tag === 'mine' ? cloneError : voiceError;

  const { language } = useSelector(selectSystemInfo);

  const tagsList = useMemo(() => {
    const temTags = [...tags];
    return temTags;
  }, [tags]);

  const sourceList = useMemo(() => {
    return tag === 'mine' ? resList : list;
  }, [tag, resList, list]);

  const getVoiceListFunc = async (params: GetListParams) => {
    const requestId = ++voicePage.current.requestId;
    voicePage.current.loading = true;
    setVoiceLoading(true);
    setVoiceError(null);
    if (params.current === 1) {
      voicePage.current.current = 0;
      voicePage.current.hasMore = false;
      voicePage.current.keyWord = params.searchText || '';
      dispatch(initVoiceList([]));
    }
    try {
      const voices = await getTimbreMarketList({
        pageNo: params.current,
        pageSize: params.pageSize,
        tag: '',
        keyWord: params.searchText || '',
        lang: selectedLang,
      });
      if (requestId !== voicePage.current.requestId) return;
      if (!Array.isArray(voices.list)) {
        throw new Error(Strings.getLang('gdVoiceResponseInvalid'));
      }
      dispatch(params.current === 1 ? initVoiceList(voices.list) : updateVoiceList(voices.list));
      voicePage.current.current = voices.page;
      voicePage.current.hasMore = voices.page < voices.totalPage;
    } catch (error) {
      if (requestId === voicePage.current.requestId) setVoiceError({ error, params });
    } finally {
      if (requestId === voicePage.current.requestId) {
        voicePage.current.loading = false;
        setVoiceLoading(false);
      }
    }
  };

  const initClone = async () => {
    if (isRoleEntry) return;
    const requestId = ++cloneRequestId.current;
    setCloneLoading(true);
    setCloneError(null);
    try {
      const voices = await getCloneTimbreList();
      if (requestId === cloneRequestId.current) setResList(voices);
    } catch (error) {
      if (requestId === cloneRequestId.current) setCloneError({ error });
    } finally {
      if (requestId === cloneRequestId.current) setCloneLoading(false);
    }
  };

  useEffect(() => {
    if (isRoleEntry) return undefined;
    emitter.on('refreshVoiceData', () => initClone());
    return () => {
      emitter.off('refreshVoiceData');
    };
  }, [isRoleEntry]);

  const handleMqttDataChange = (res: ty.device.MqttResponse) => {
    try {
      const { protocol, messageData } = res;
      if (protocol === 501 && messageData.type === 'agentConfig') {
        hideLoading();

        const { operation } = messageData.data as any;
        if (operation === 'complete') {
          showToast({
            title: Strings.getLang('dsc_choose_success'),
            icon: 'success',
          });
        } else {
          showToast({
            title: Strings.getLang('dsc_choose_fail'),
            icon: 'error',
          });
        }
      }
    } catch (err) {
      console.warn(err);
    }
  };

  useEffect(() => {
    registerMQTTProtocolListener({
      protocol: 501,
      success: () => {
        onMqttMessageReceived(handleMqttDataChange);
      },
      fail: err => console.warn(err),
    });
    return () => {
      offMqttMessageReceived(handleMqttDataChange);
    };
  }, []);

  // Keep the SDK's raw response contract; paging belongs to this view.
  const initData = (searchText: string) => {
    getVoiceListFunc({ current: 1, pageSize: voicePageSize, searchText });
  };

  usePageEvent('onShow', () => {
    initClone();
  });
  usePageEvent('onHide', () => {
    isTagAutoSelected.current = false;
  });

  useEffect(() => {
    if (tag === 'mine') {
      initClone();
    } else {
      initData('');
    }
    setSearchText('');
    return () => {
      voicePage.current.requestId += 1;
      voicePage.current.loading = false;
      cloneRequestId.current += 1;
    };
  }, [tag, selectedLang]);

  const handleScrollToLower = () => {
    const page = voicePage.current;
    if (tag === 'mine' || page.loading || !page.hasMore || voiceError) return;
    getVoiceListFunc({
      current: page.current + 1,
      pageSize: voicePageSize,
      searchText: page.keyWord,
    });
  };

  const retryVoiceList = () => {
    if (tag === 'mine') {
      initClone();
    } else if (voiceError) {
      getVoiceListFunc(voiceError.params);
    }
  };

  const handleCloneVoice = useCallback(() => {
    if (isRoleEntry) return;
    dispatch(updateUiState({ cloneDone: false }));
    router.push(`/cloneVoice?cloneEntry=create&lang=${encodeURIComponent(selectedLang)}`);
    dispatch(updateCloneInfo({ lang: selectedLang }));
  }, [isRoleEntry, selectedLang]);

  const onPressEditVoice = (
    remainTimesValue: number,
    voiceId,
    voiceName,
    cloneTimbreId?: string
  ) => {
    if (squareEntry === 'role') return;
    router.push(
      `/voiceSetting?voiceId=${voiceId}&voiceName=${encodeURIComponent(
        voiceName
      )}&lang=${encodeURIComponent(selectedLang)}&cloneTimbreId=${encodeURIComponent(
        cloneTimbreId || ''
      )}&remainTimes=${tag === 'mine' ? 0 : remainTimesValue}`
    );
  };

  const playVoiceAudio = (voiceId: string) => {
    // Stop any currently playing audio
    if (currentAudioContext.current) {
      currentAudioContext.current.stop({
        success: () => {
          console.log('Previous audio stopped successfully');
        },
        fail: err => console.warn('Failed to stop previous audio', err),
      });
      currentAudioContext.current.pause({
        success: () => {
          console.log('Previous audio stopped successfully');
        },
        fail: err => console.warn('Failed to stop previous audio', err),
      });
      currentAudioContext.current.destroyPlayer();
      currentAudioContext.current = null;
    }

    // Create new audio context
    const audioContext = createInnerAudioContext({
      success: () => {
        console.log('createInnerAudioContext success');
      },
      fail: err => console.warn('createInnerAudioContext fail', err),
    });

    // Store the new audio context
    currentAudioContext.current = audioContext;

    currentAudioContext.current.play({
      src: voiceId,
      autoplay: true,
      startTime: 0,
      loop: false,
      volume: 1,
      playbackRate: 1,
      success: () => {
        console.log('Audio playing successfully');
      },
      fail: () => {
        showToast({
          title: Strings.getLang('dsc_play_fail'),
          icon: 'error',
        });
      },
    });

    currentAudioContext.current.onTimeUpdate(res => {
      if (res.time === 1 && currentAudioContext.current) {
        currentAudioContext.current.destroyPlayer();
        currentAudioContext.current = null;
      }
    });
  };

  // Clean up audio context when component unmounts
  useEffect(() => {
    if (currentAudioContext.current) {
      currentAudioContext.current.stop({});
      currentAudioContext.current.destroyPlayer();
      currentAudioContext.current = null;
    }
    return () => {
      if (currentAudioContext.current) {
        currentAudioContext.current.stop({});
        currentAudioContext.current.destroyPlayer();
        currentAudioContext.current = null;
      }
    };
  }, []);

  const handleItemChecked = async (idKey: string, item: any) => {
    try {
      if (tag === 'mine') {
        if (item.state !== 1 || !item.voiceId || !item.cloneTimbreId) {
          showToast({
            title: Strings.getLang(item.state === 2 ? 'gdCloneFailed' : 'gdCloneTraining'),
            icon: 'none',
          });
          return;
        }
        showLoading({ title: Strings.getLang('clone_voice_generating') });
        const cloneMp3 = await getOrCreateCloneTimbreSampleUrl({
          cloneTimbreId: item.cloneTimbreId,
          sampleLang: selectedLang,
        }).catch(err => {
          hideLoading();
        });
        setTimeout(() => {
          hideLoading();
        }, 500);
        if (cloneMp3) {
          playVoiceAudio(cloneMp3);
        }
      } else {
        playVoiceAudio(item?.demoUrl);
      }
      if (squareEntry === 'role') {
        // The editor consumes and clears Redux immediately; keep this page's selection locally.
        setDraftVoiceId(idKey);
        dispatch(
          updateRoleInfo({
            voiceId: idKey,
            voiceName: item?.voiceName,
            supportLangs: item?.supportLangs,
          })
        );

        return;
      }
      if (tag !== 'mine') {
        showLoading({
          title: '',
        });
      }
      const params = { useTimbreId: idKey, roleId };
      await updatePanelAgentCustomRole(params)
        .then(async res => {
          if (res) {
            dispatch(updateRoleInfo({ voiceId: idKey, voiceName: item?.voiceName }));

            await new Promise(resolve => setTimeout(resolve, 500));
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
          }
          hideLoading();
        })
        .catch(error => {
          if (platform === 'android' && error?.innerError?.errorCode === '13890100') {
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
              title: Strings.getLang('dsc_choose_fail'),
              icon: 'error',
            });
          }
          hideLoading();
        });
    } catch (err) {
      console.log('handleItemChecked:::err', err);
      hideLoading();
    }
  };

  const onPressSearch = (text: string) => {
    initData(text);
  };
  const [topId, setTopId] = useState('');

  // 标签选中的逻辑
  // 1.我的：如果有会默认选中
  // 2.角色tag：如果有会默认选中
  // 3.推荐

  // Clone membership comes from the cloud record, never from an ID prefix.
  useEffect(() => {
    if (
      !isRoleEntry &&
      resList.some(item => item.voiceId === (roleInfo?.voiceId || selectedVoiceId))
    ) {
      setTag('mine');
    }
  }, [isRoleEntry, resList, roleInfo?.voiceId, selectedVoiceId]);

  // fix: 如果getAIAgentRoleDetail中返回useTimbreTags":["Male","Youth","Chinese"]，取命中的那个
  useEffect(() => {
    if (!isRoleEntry && agentInfo?.useTimbreTags?.length > 0 && !isTagAutoSelected?.current) {
      const tagNames = tags?.map(item => item?.key);
      const useTimbreTagsLower = agentInfo?.useTimbreTags?.map(item => item?.toLowerCase());
      const index = useTimbreTagsLower?.findIndex(item => tagNames?.includes(item));
      if (index !== -1) {
        setTag(useTimbreTagsLower?.[index]);
        isTagAutoSelected.current = true;
      }
    }
  }, [isRoleEntry, agentInfo?.useTimbreTags]);

  const getSize = useCallback(async () => {
    try {
      const element = await getElementById('isCheckedVoice');
      if (element) {
        const rect = await getBoundingClientRect(element);
        // console.log('Rect:::', rect);
        if (rect) {
          setScrollTop(rect?.top - windowHeight / 2);
        }
      }
    } catch (error) {
      console.error('Error getting size:', error);
    }
  }, [windowHeight]);

  // 挂载后就置为true，避免选择后跳到其他tag
  useEffect(() => {
    isTagAutoSelected.current = true;
    return () => {
      isTagAutoSelected.current = false;
    };
  }, []);

  useEffect(() => {
    if (tag) {
      setScrollTop(0);
      setTimeout(() => {
        getSize();
      }, 300);
    }
  }, [tag]);

  const loadErrorView = loadError ? (
    <View style={{ width: '100%', padding: '32rpx', boxSizing: 'border-box', textAlign: 'center' }}>
      <Text style={{ display: 'block', color: '#666' }}>
        {Strings.getLang('gdVoicesLoadFailed')}
      </Text>
      <Text style={{ display: 'block', color: '#666', wordBreak: 'break-all' }}>
        {getPanelErrorMessage(loadError.error, Strings.getLang('gdVoicesLoadFailed'))}
      </Text>
      <TouchableOpacity onClick={retryVoiceList} style={{ padding: '24rpx' }}>
        <Text style={{ color: themeColor }}>{Strings.getLang('gdRetry')}</Text>
      </TouchableOpacity>
    </View>
  ) : null;

  return (
    <View className={styles.view}>
      {!isRoleEntry && <CloneCapability onChange={setCloneHighAbility} />}
      <TopBar
        title={Strings.getLang('dsc_voice')}
        backgroundColor="#daecf6"
        onBack={() => {
          if (squareEntry === 'role') {
            navigateBack({ delta: 1 });
          } else {
            navigateBack({});
          }
        }}
      />
      <View style={{ display: 'inline-block' }}>
        <SearchBar
          disable={tag === 'mine'}
          outerSearchText={searchText}
          onPressSearch={() => onPressSearch(searchText)}
          editSearchText={setSearchText}
          containerStyle={{ marginTop: '16rpx', opacity: tag === 'mine' ? 0.4 : 1 }}
          defaultText={Strings.getLang('dsc_input_search_content')}
        />
      </View>

      <TagBar
        tags={tagsList}
        value={tag}
        onChange={(name, text) => {
          setTag(name);
          setTagName(text);
        }}
        className={styles.tagBar}
        activeStyle={{ backgroundColor: themeColor }}
        activeUnderlineColor={themeColor}
      />

      {sourceList?.length > 0 ? (
        <ScrollView
          className={styles.recycleView}
          scrollY
          onScrollToLower={handleScrollToLower}
          onScroll={() => setTopId('')}
          scrollIntoView={topId}
          scrollTop={scrollTop}
          scrollWithAnimation
        >
          <View
            style={{ width: '1rpx', height: '1rpx', backgroundColor: 'transparent' }}
            id="topView"
          />

          {sourceList.map(
            (
              item: CloudVoiceItem & { cloneTimbreId?: string; state?: number; gmtCreate?: number }
            ) => {
              const { voiceId, descTags, voiceName, createTime, remainTimes } = item;
              const rowKey = item.cloneTimbreId || voiceId;
              const visibleTags =
                tag === 'mine' && item.state !== 1
                  ? [Strings.getLang(item.state === 2 ? 'gdCloneFailed' : 'gdCloneTraining')]
                  : descTags;
              return (
                <View
                  key={rowKey}
                  id={voiceId && checkedVoiceId === voiceId ? 'isCheckedVoice' : ''}
                >
                  <VoiceItem
                    key={rowKey}
                    isChecked={!!voiceId && checkedVoiceId === voiceId}
                    voiceName={voiceName}
                    descTags={visibleTags}
                    createTime={item.gmtCreate || createTime}
                    voiceId={voiceId || rowKey}
                    handleEdit={() =>
                      onPressEditVoice(remainTimes, voiceId, voiceName, item.cloneTimbreId)
                    }
                    handleChecked={() => handleItemChecked(voiceId, item)}
                    isCanEdit={
                      squareEntry !== 'role' &&
                      (tag === 'mine' || (!!roleId && checkedVoiceId === voiceId))
                    }
                  />
                </View>
              );
            }
          )}
          {!loading && loadErrorView}
        </ScrollView>
      ) : loading ? (
        <View style={{ width: '100%', position: 'absolute', top: '400rpx' }}>
          <Skeleton title row={3} rowWidth={['100%', '100%', '80%']} />
        </View>
      ) : loadError ? (
        loadErrorView
      ) : (
        <NoData
          tip={Strings.getLang('dsc_no_voice_data')}
          style={{ marginTop: '80rpx', flex: 1, display: loading ? 'none' : 'flex' }}
        />
      )}

      {!isRoleEntry && isCloneSupport && tag === 'mine' && (
        <View className={styles.btnContainer}>
          <TouchableOpacity
            className={styles.btn}
            style={{
              backgroundColor: themeColor,
              marginBottom: '60rpx',
            }}
            onClick={handleCloneVoice}
          >
            <Text className={styles.btnText} style={{ color: '#FFFFFF' }}>
              {Strings.getLang('dsc_clone_voice')}
            </Text>
          </TouchableOpacity>
        </View>
      )}
    </View>
  );
};

export default VoiceSquare;
