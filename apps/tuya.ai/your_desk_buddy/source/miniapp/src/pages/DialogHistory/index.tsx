import React, { FC, useCallback, useEffect, useState, useRef } from 'react';
import {
  router,
  View,
  Image,
  Text,
  ScrollView,
  CheckboxGroup,
  Checkbox,
  showToast,
  showModal,
  showLoading,
  hideLoading,
  navigateBack,
} from '@ray-js/ray';
import { Button } from '@ray-js/smart-ui';
import { useDispatch, useSelector } from 'react-redux';
import _ from 'lodash';
import dayjs from 'dayjs';
import { AICard, NoData, TopBar, TouchableOpacity } from '@/components';
import Strings from '@/i18n';
import { selectSingleAgent } from '@/redux/modules/singleAgentSlice';
import { imgAICardArrowIcon, imgTopAiIcon } from '@/res';
import {
  emitter,
  getWrapperHeight,
  generateAdjacentGradients,
  getTheme,
  iOSExtractErrorMessage,
} from '@/utils';
import {
  clearAgentHistoryMessage,
  getDialogHistoryList,
  loadPanelRoleInfo,
  clearingHistoryRecord,
  PanelHistoryApiError,
} from '@/api/index_highway';
import type { BindRoleType, PanelHistoryItem } from '@/api/index_highway';
import { updateAgentInfo } from '@/redux/modules/agentInfoSlice';
import { selectSystemInfo } from '@/redux/modules/systemInfoSlice';

import DialogSingleContent from './DialogSingleContent';
import styles from './index.module.less';

type HistoryLoadMode = 'reset' | 'latest' | 'older';

const DialogHistory: FC = () => {
  const dispatch = useDispatch();
  const selectedAgent = useSelector(selectSingleAgent);
  const {
    roleName: name = '',
    introduce = '',
    wakeWord = '',
    roleImgUrl: logoUrl,
    isMain,
    roleId = '',
    bindRoleType = 0,
  } = selectedAgent as typeof selectedAgent & { bindRoleType?: BindRoleType };
  const tagKey = 'conversation';
  const [historyList, setHistoryList] = useState<PanelHistoryItem[]>([]);
  const [emptyIdState, setEmptyIdState] = useState('');
  const [isMultiSelectMode, setIsMultiSelectMode] = useState(false);
  const [selectedItems, setSelectedItems] = useState<string[]>([]);
  const [, setTopicDividers] = useState<number[]>([]);
  const historyRef = useRef<PanelHistoryItem[]>([]);
  const nextEndRef = useRef<number | null>(null);
  const hasMoreRef = useRef(true);
  const pageNoRef = useRef(0);
  const requestRef = useRef(0);
  const loadingRef = useRef(false);
  const isInit = useRef(true);
  const [refresherTriggeredState, setRefresherTriggeredState] = useState(false);
  const { platform } = useSelector(selectSystemInfo);
  const [themeColor] = useState(getTheme());
  const [generateThemeColor] = useState(generateAdjacentGradients(themeColor));
  const isCanEdit = Boolean(roleId) && bindRoleType !== 2;

  const showRequestError = useCallback(
    (error: unknown) => {
      const detail = (error && typeof error === 'object' ? error : {}) as {
        message?: string;
        errorMsg?: string;
        innerError?: { errorMsg?: string };
      };
      const message =
        detail.innerError?.errorMsg ||
        detail.errorMsg ||
        detail.message ||
        (typeof error === 'string' ? error : '请求失败，请重试');
      showToast({
        title:
          platform === 'ios' && detail.innerError?.errorMsg
            ? iOSExtractErrorMessage(detail.innerError.errorMsg) || message
            : message,
        icon: 'error',
      });
    },
    [platform]
  );

  const loadHistory = useCallback(
    async (mode: HistoryLoadMode) => {
      if (mode !== 'reset' && loadingRef.current) return;
      if (mode === 'older' && (!hasMoreRef.current || nextEndRef.current === null)) return;
      const request = ++requestRef.current;
      loadingRef.current = true;
      if (mode === 'reset') {
        historyRef.current = [];
        setHistoryList([]);
        nextEndRef.current = null;
        hasMoreRef.current = true;
        pageNoRef.current = 0;
      }
      try {
        const result = await getDialogHistoryList({
          roleId,
          bindRoleType,
          pageNo: mode === 'older' ? pageNoRef.current + 1 : 1,
          pageSize: 10,
          gmtStart: dayjs().subtract(3, 'months').valueOf(),
          gmtEnd: mode === 'older' ? nextEndRef.current! : Date.now(),
        });
        if (request !== requestRef.current) return;
        const previous = historyRef.current;
        const merged = _.uniqBy([...result.list, ...previous], 'requestId').sort(
          (a, b) => a.gmtCreate - b.gmtCreate
        );
        historyRef.current = merged;
        setHistoryList(merged);
        if (mode !== 'latest' || previous.length === 0) {
          nextEndRef.current = result.nextEnd;
          hasMoreRef.current = result.hasMore;
          pageNoRef.current = result.pageNo;
        } else if (merged.length) {
          // Refreshing recent messages must not move the oldest loaded cursor forward.
          nextEndRef.current = Math.min(
            nextEndRef.current ?? merged[0].gmtCreate,
            merged[0].gmtCreate
          );
        }
      } catch (error) {
        if (request !== requestRef.current) return;
        if (error instanceof PanelHistoryApiError && error.code === 'HISTORY_CURSOR_STALLED') {
          hasMoreRef.current = false;
        }
        showRequestError(error);
      } finally {
        if (request === requestRef.current) {
          loadingRef.current = false;
          setRefresherTriggeredState(false);
        }
      }
    },
    [roleId, bindRoleType, showRequestError]
  );

  useEffect(() => {
    let active = true;
    loadPanelRoleInfo(roleId, bindRoleType)
      .then(agentInfo => {
        if (active) {
          dispatch(
            updateAgentInfo({
              ...agentInfo,
              voiceId: agentInfo.useTimbreId,
              voiceName: agentInfo.useTimbreName,
              lang: agentInfo.useLangCode,
            })
          );
        }
      })
      .catch(error => {
        if (active) showRequestError(error);
      });
    return () => {
      active = false;
    };
  }, [roleId, bindRoleType, dispatch, showRequestError]);

  const initData = useCallback(() => {
    loadHistory('reset');
  }, [loadHistory]);

  useEffect(() => {
    setIsMultiSelectMode(false);
    setSelectedItems([]);
    setTopicDividers([]);
    isInit.current = true;
    const initialScrollTimer = setTimeout(() => {
      isInit.current = false;
    }, 1000);
    initData();
    const handleRefresh = (data: { isContextCleared?: boolean; timestamp?: number }) => {
      if (data?.isContextCleared && data?.timestamp) {
        setTopicDividers(prev => [...prev, data.timestamp]);
      }
      initData();
    };
    emitter.on('refreshHistoryData', handleRefresh);
    return () => {
      // Ignore a previous role's response and an obsolete response after a refresh.
      requestRef.current += 1;
      loadingRef.current = false;
      clearTimeout(initialScrollTimer);
      emitter.off('refreshHistoryData', handleRefresh);
    };
  }, [initData]);

  const handleScrollToUpper = useCallback(() => {
    loadHistory('older');
  }, [loadHistory]);

  const handleScrollToLower = useCallback(() => {
    if (!isInit.current) loadHistory('latest');
  }, [loadHistory]);

  const goToAgentEditPage = () => {
    if (isCanEdit) {
      const parameter = bindRoleType === 1 ? 'templateId' : 'roleId';
      router.push(`/customAgentEdit?${parameter}=${encodeURIComponent(String(roleId))}`);
    } else {
      showToast({
        title: Strings.getLang('dsc_not_add_tips'),
        icon: 'none',
      });
    }
  };

  const handleLongPress = useCallback(e => {
    setIsMultiSelectMode(true);
  }, []);

  const handleCheckboxChange = useCallback((requestId: string, checked: boolean) => {
    setSelectedItems(prev => {
      if (checked) {
        return [...prev, requestId];
      }
      return prev.filter(id => id !== requestId);
    });
  }, []);

  const handleDeleteMessage = async () => {
    const request = ++requestRef.current;
    loadingRef.current = true;
    setRefresherTriggeredState(false);
    try {
      showLoading({ title: '' });
      await clearAgentHistoryMessage({
        roleId,
        bindRoleType,
        requestIds: selectedItems.join(','),
      });
      if (request !== requestRef.current) return;
      const newList = historyRef.current.filter(item => !selectedItems.includes(item.requestId));
      historyRef.current = newList;
      setHistoryList(newList);
      showToast({
        title: Strings.getLang('dsc_delete_chat_history_tip_new'),
        icon: 'success',
      });
    } catch (error) {
      if (request === requestRef.current) showRequestError(error);
    } finally {
      hideLoading();
      if (request === requestRef.current) loadingRef.current = false;
    }
  };

  const handleClearingHistoryRecord = () => {
    showModal({
      title: '',
      content: Strings.getLang('dsc_delete_chat_history'),
      confirmText: Strings.getLang('delete'),
      cancelText: Strings.getLang('dsc_cancel'),
      confirmColor: themeColor,
      cancelColor: '#999999',
      success: async ({ confirm }) => {
        if (!confirm) return;
        const request = ++requestRef.current;
        loadingRef.current = true;
        setRefresherTriggeredState(false);
        showLoading({ title: '' });
        try {
          await clearingHistoryRecord(roleId, bindRoleType);
          if (request !== requestRef.current) return;
          historyRef.current = [];
          setHistoryList([]);
          showToast({
            title: Strings.getLang('dsc_delete_chat_history_tip'),
            icon: 'success',
          });
          navigateBack({});
          setTimeout(() => {
            emitter.emit('refreshHistoryData', '');
          }, 2000);
        } catch (error) {
          if (request === requestRef.current) showRequestError(error);
        } finally {
          hideLoading();
          if (request === requestRef.current) loadingRef.current = false;
        }
      },
    });
  };

  useEffect(() => {
    if (platform === 'ios') {
      setTimeout(() => {
        setEmptyIdState('bottomView');
      }, 500);
    } else {
      setTimeout(() => {
        setEmptyIdState('bottomView');
      }, 100);
    }
  }, [platform]);

  return (
    <View className={styles.view}>
      <TopBar title={name} backgroundColor="#daecf6" />
      <View
        style={{
          display: 'inline-block',
          marginBottom: '10rpx',
          opacity: isCanEdit ? 1 : 0.5,
        }}
      >
        {isMain === 1 ? (
          <TouchableOpacity className={styles.topItem} onClick={goToAgentEditPage}>
            <Image src={logoUrl === '' ? imgTopAiIcon : logoUrl} className={styles.logo} />
            <View className={styles.textBox}>
              <Text className={styles.itemName}>{name}</Text>
              <Text className={styles.itemIntroduce}>{introduce}</Text>
            </View>
            <Image src={imgAICardArrowIcon} className={styles.rightArrow} />
          </TouchableOpacity>
        ) : (
          // @ts-ignore
          <AICard
            name={name}
            introduce={introduce}
            circleColor={themeColor}
            bodyBgColor={`linear-gradient(282deg, ${generateThemeColor.left} -8%, ${generateThemeColor.right} 116%)`}
            isShowRightArrow
            isShowRightEditor={false}
            onClickCard={goToAgentEditPage}
            logoUrl={logoUrl}
            creator={wakeWord}
          />
        )}
      </View>

      <ScrollView
        scrollIntoView={emptyIdState}
        scrollY
        style={{
          height: `calc(${getWrapperHeight()}px - 116rpx)`,
          display: historyList?.length === 0 ? 'none' : 'block',
        }}
        upperThreshold={200}
        onScrollToUpper={handleScrollToUpper}
        onScrollToLower={handleScrollToLower}
        lowerThreshold={300}
        scrollWithAnimation
        refresherEnabled
        refresherTriggered={refresherTriggeredState}
        refresherBackground="transparent"
        onRefresherrefresh={e => {
          setRefresherTriggeredState(true);
          initData();
        }}
      >
        {historyList.map((message: PanelHistoryItem) => {
          return (
            <View
              key={message.requestId}
              className={styles.historyItem}
              onLongPress={handleLongPress}
            >
              {isMultiSelectMode && (
                <CheckboxGroup
                  onChange={e => {
                    handleCheckboxChange(message.requestId, e.detail.value.length > 0);
                  }}
                >
                  <Checkbox value={message.requestId} className={styles.checkbox} />
                </CheckboxGroup>
              )}
              <DialogSingleContent
                requestId={message.requestId}
                questionList={message.question}
                answerList={message.answer}
                createTime={message.createTime}
              />
            </View>
          );
        })}
        <View
          id="bottomView"
          style={{ width: '1rpx', height: '1rpx', backgroundColor: 'transparent' }}
        />
      </ScrollView>

      {historyList.length === 0 && (
        <NoData
          tip={Strings.getLang(
            tagKey === 'conversation'
              ? 'dsc_no_dialog_history_data_new'
              : 'dsc_not_add_history_tips_new'
          )}
          style={{ marginTop: '80rpx' }}
        />
      )}

      {isMultiSelectMode && (
        <View className={styles.bottomDeleteContainer}>
          <Button
            customClass={styles.bottomDelete}
            customStyle={{
              opacity: selectedItems.length ? 1 : 0.2,
            }}
            onClick={() => {
              if (selectedItems.length !== 0) {
                showModal({
                  title: '',
                  content: Strings.getLang('dsc_delete_chat_history'),
                  confirmText: Strings.getLang('delete'),
                  cancelText: Strings.getLang('dsc_cancel'),
                  confirmColor: themeColor,
                  cancelColor: '#999999',
                  success: ({ confirm }) => {
                    if (confirm) {
                      handleDeleteMessage();
                      setIsMultiSelectMode(false);
                      setSelectedItems([]);
                    }
                  },
                });
              }
            }}
            type="danger"
          >
            {Strings.getLang('delete')}
          </Button>

          <Button
            customClass={styles.bottomCancel}
            onClick={() => {
              setIsMultiSelectMode(false);
              setSelectedItems([]);
            }}
          >
            {Strings.getLang('cancel')}
          </Button>
        </View>
      )}

      {!isMultiSelectMode && historyList?.length > 0 && (
        <Button customClass={styles.bottomBtn} onClick={handleClearingHistoryRecord} type="danger">
          {Strings.getLang('dsc_delete_chat_history')}
        </Button>
      )}
    </View>
  );
};

export default DialogHistory;
