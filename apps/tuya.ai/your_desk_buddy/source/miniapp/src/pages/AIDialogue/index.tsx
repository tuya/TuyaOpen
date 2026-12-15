import React, { FC, useEffect, useMemo, useRef, useState } from 'react';
import {
  Image,
  ScrollView,
  Text,
  View,
  device,
  router,
  showToast,
  usePageEvent,
} from '@ray-js/ray';
import { BottomSheet, Button, Loading, NavBar, Slider } from '@ray-js/smart-ui';
import { useDevice, useProps } from '@ray-js/panel-sdk';
import { useDispatch } from 'react-redux';
import clsx from 'clsx';
import Strings from '@/i18n';
import { bindPanelAgentWithRole, deletePanelAgentCustomRole, PanelRole } from '@/api/index_highway';
import { getPanelErrorMessage } from '@/api/panelError';
import { DialogConfirm } from '@/components';
import { updateRoleList } from '@/redux/modules/roleListSlice';
import { resetSingleAgent, updateSingleAgent } from '@/redux/modules/singleAgentSlice';
import { resetAgentInfo } from '@/redux/modules/agentInfoSlice';
import { devices } from '@/devices';
import useVolumeControl from '@/hooks/useVolumeControl';
import usePanelRoles from '@/hooks/usePanelRoles';
import useHomeMascotSize from '@/hooks/useHomeMascotSize';
import { volumeSetCode } from '@/constant/dpCodes';
import { emitter } from '@/utils';
import { imgAvatarDefault } from '@/res';
import { gigaDeviceLogo, tuyaOpenLogo } from '@/res/brand';
import { catCurious, catIdle, catIdlePoster, catSleepy } from '@/res/cat';
import styles from './index.module.less';

type HomeRole = PanelRole;

const catExpressions = [
  { src: catIdle, label: 'gdCatBright' },
  { src: catCurious, label: 'gdCatCurious' },
  { src: catSleepy, label: 'gdCatSleepy' },
] as const;

const AIDialogue: FC = () => {
  const dispatch = useDispatch();
  const devInfo = useDevice(instance => instance.devInfo);
  const { volume, hasVolume, canAdjustVolume, sendingVolume, sliderVersion, setVolume } =
    useVolumeControl();
  const battery = useProps(props => props.battery_percentage);
  const chargeStatus = useProps(props => props.charge_status);
  const [showRoles, setShowRoles] = useState(false);
  const {
    bound,
    recommended,
    custom,
    refresh: loadRoles,
  } = usePanelRoles(devInfo?.devId || '', showRoles);
  const currentRole = bound.data;
  const [roleTab, setRoleTab] = useState<'recommended' | 'custom'>('recommended');
  const activeRoles = roleTab === 'recommended' ? recommended : custom;
  const singleRole = currentRole?.bindRoleType === 2;
  const [catIndex, setCatIndex] = useState(0);
  const [catImageFailed, setCatImageFailed] = useState(false);
  const [bindingId, setBindingId] = useState('');
  const [roleToDelete, setRoleToDelete] = useState<HomeRole | null>(null);
  const [deleting, setDeleting] = useState(false);
  const mutationPending = useRef(false);
  const activeDevice = useRef(devInfo?.devId);
  const hasShown = useRef(false);
  activeDevice.current = devInfo?.devId;

  const volumeSchema = useMemo(() => devices.common.getDpSchema()[volumeSetCode]?.property, []);
  const isOnline = devInfo?.isOnline;
  const hasBattery = typeof battery === 'number' && Number.isFinite(battery);
  const currentExpression = catExpressions[catIndex];
  const mascotSize = useHomeMascotSize(
    [
      bound.loading,
      bound.failed,
      currentRole?.roleId,
      currentRole?.useTimbreName,
      currentRole?.useLangName,
      singleRole,
    ].join('|')
  );

  usePageEvent('onShow', () => {
    if (hasShown.current) bound.refresh();
    hasShown.current = true;
  });

  useEffect(() => {
    dispatch(updateRoleList(custom.data));
  }, [custom.data, dispatch]);

  useEffect(() => {
    const refresh = () => loadRoles();
    emitter.on('refreshDialogData', refresh);
    return () => {
      emitter.off('refreshDialogData', refresh);
    };
  }, [loadRoles]);

  const openRoles = () => {
    setRoleTab('recommended');
    setShowRoles(true);
  };

  const isInUse = (role: HomeRole) =>
    currentRole
      ? role.roleId === currentRole.roleId && role.bindRoleType === currentRole.bindRoleType
      : !!role.inBind;

  const changeCat = () => {
    setCatIndex(index => (index + 1) % catExpressions.length);
    setCatImageFailed(false);
  };

  const editRole = (role?: HomeRole) => {
    if (!devInfo?.devId) {
      showToast({ title: Strings.getLang('gdDeviceNotReady'), icon: 'none' });
      return;
    }
    if (role?.bindRoleType === 2) return;
    if ((!role || role.bindRoleType === 1) && custom.data.length >= 30) {
      showToast({ title: Strings.getLang('gdCustomRoleLimit'), icon: 'none' });
      return;
    }
    dispatch(resetAgentInfo());
    dispatch(resetSingleAgent());
    setShowRoles(false);
    const query = !role
      ? 'source=createRole'
      : role.bindRoleType === 1
      ? `templateId=${encodeURIComponent(role.roleId)}`
      : `roleId=${encodeURIComponent(role.roleId)}`;
    router.push(`/customAgentEdit?${query}`);
  };

  const openHistory = (role?: HomeRole) => {
    if (!role) {
      openRoles();
      return;
    }
    dispatch(updateSingleAgent({ ...role, tagKey: 'dialog' }));
    setShowRoles(false);
    router.push('/dialogHistory');
  };

  const bindRole = async (role: HomeRole) => {
    if (isInUse(role) || mutationPending.current || role.bindRoleType === 2) return;
    const deviceId = devInfo?.devId;
    mutationPending.current = true;
    setBindingId(role.roleId);
    try {
      const confirmed = await bindPanelAgentWithRole(role.roleId, role.bindRoleType);
      if (confirmed !== true) throw new Error(Strings.getLang('dsc_binding_fail'));
      if (deviceId !== activeDevice.current) return;
      bound.replace({ ...role, inBind: true });
      setShowRoles(false);
      showToast({
        title: Strings.getLang('dsc_binding_success'),
        icon: 'success',
      });
      loadRoles();
    } catch (error) {
      if (deviceId === activeDevice.current) {
        showToast({
          title: getPanelErrorMessage(error, Strings.getLang('dsc_binding_fail')),
          icon: 'none',
        });
      }
    } finally {
      mutationPending.current = false;
      setBindingId('');
    }
  };

  const deleteRole = async () => {
    if (!roleToDelete || mutationPending.current || roleToDelete.bindRoleType !== 0) return;
    if (isInUse(roleToDelete)) {
      showToast({ title: Strings.getLang('dsc_delete_bind'), icon: 'none' });
      setRoleToDelete(null);
      return;
    }
    const deviceId = devInfo?.devId;
    mutationPending.current = true;
    setDeleting(true);
    try {
      const confirmed = await deletePanelAgentCustomRole(roleToDelete.roleId);
      if (confirmed !== true) throw new Error(Strings.getLang('dsc_delete_fail'));
      if (deviceId !== activeDevice.current) return;
      custom.replace(custom.data.filter(role => role.roleId !== roleToDelete.roleId));
      setRoleToDelete(null);
      showToast({
        title: Strings.getLang('dsc_delete_success'),
        icon: 'success',
      });
      custom.refresh();
    } catch (error) {
      if (deviceId === activeDevice.current) {
        showToast({
          title: getPanelErrorMessage(error, Strings.getLang('dsc_delete_fail')),
          icon: 'none',
        });
      }
    } finally {
      mutationPending.current = false;
      setDeleting(false);
    }
  };

  const openDetails = () => {
    if (!devInfo?.devId) {
      showToast({ title: Strings.getLang('gdDeviceNotReady'), icon: 'none' });
      return;
    }
    const fail = () =>
      showToast({
        title: Strings.getLang('gdDeviceDetailsUnavailable'),
        icon: 'none',
      });
    try {
      device.openDeviceDetailPage({ deviceId: devInfo.devId, fail });
    } catch (error) {
      fail();
    }
  };

  const statusKey =
    isOnline === true ? 'gdOnline' : isOnline === false ? 'gdOffline' : 'gdConnecting';
  const volumeHintKey = sendingVolume
    ? 'gdVolumeSending'
    : isOnline === false
    ? 'gdVolumeOffline'
    : hasVolume && isOnline === true
    ? 'gdVolumeHint'
    : 'gdVolumeWaiting';

  return (
    <View className={styles.page}>
      <View className={styles.navigation}>
        <NavBar
          leftText={devInfo?.name || Strings.getLang('gdDeviceName')}
          leftTextType="home"
          border={false}
        />
      </View>
      <ScrollView className={styles.scroll} scrollY>
        <View id="homeDashboard" className={styles.content}>
          <View className={styles.statusRow}>
            <View className={styles.statusItem}>
              <View className={clsx(styles.statusDot, isOnline === true && styles.statusOnline)} />
              <Text>{Strings.getLang(statusKey)}</Text>
            </View>
            <View className={styles.statusItem}>
              {hasBattery && <Text>{`${Strings.getLang('gdBattery')} ${battery}%`}</Text>}
              {chargeStatus === 'charging' && <Text>{Strings.getLang('gdCharging')}</Text>}
              {chargeStatus === 'charge_done' && <Text>{Strings.getLang('gdChargeDone')}</Text>}
              <Button
                size="small"
                plain
                round
                customClass={styles.textButton}
                onClick={openDetails}
              >
                {Strings.getLang('gdDeviceDetails')}
              </Button>
            </View>
          </View>

          <View className={styles.body}>
            <View className={styles.companion}>
              <View id="homeMascotStage" className={styles.mascotStage}>
                <View className={styles.catScreen} style={mascotSize} onClick={changeCat}>
                  <Image
                    src={catImageFailed ? catIdlePoster : currentExpression.src}
                    mode="aspectFit"
                    className={styles.catImage}
                    onError={() => setCatImageFailed(true)}
                  />
                </View>
              </View>
              <View className={styles.heroCopy}>
                <Text className={styles.heroTitle}>{Strings.getLang('gdDeviceName')}</Text>
              </View>
              <View className={styles.expressionControl}>
                <View className={styles.expressionDots}>
                  {catExpressions.map((expression, index) => (
                    <View
                      key={expression.label}
                      className={clsx(
                        styles.expressionDot,
                        index === catIndex && styles.expressionActive
                      )}
                    />
                  ))}
                  <Text className={styles.expressionLabel}>
                    {Strings.getLang(currentExpression.label)}
                  </Text>
                </View>
                <View className={styles.expressionDivider} />
                <Button size="small" plain round customClass={styles.catButton} onClick={changeCat}>
                  {Strings.getLang('gdTapCat')}
                </Button>
              </View>
            </View>

            <View className={styles.controls}>
              <View id="homeRoleCard" className={clsx(styles.card, styles.roleCard)}>
                <View className={styles.cardHeading}>
                  <Text className={styles.sectionTitle}>{Strings.getLang('gdCurrentRole')}</Text>
                  <View className={styles.headingActions}>
                    <Button
                      size="small"
                      plain
                      round
                      customClass={styles.textButton}
                      disabled={singleRole}
                      onClick={openRoles}
                    >
                      {Strings.getLang('gdSwitchRole')}
                    </Button>
                    {bound.failed && (
                      <Button
                        size="small"
                        plain
                        round
                        customClass={styles.textButton}
                        onClick={bound.refresh}
                      >
                        {Strings.getLang('gdRetry')}
                      </Button>
                    )}
                  </View>
                </View>
                {bound.loading && !currentRole ? (
                  <View className={styles.loadingRow}>
                    <Loading type="spinner" size="20px" />
                    <Text>{Strings.getLang('gdRolesLoading')}</Text>
                  </View>
                ) : bound.failed && !currentRole ? (
                  <View className={styles.emptyRole}>
                    <Text className={styles.roleName}>{Strings.getLang('gdRolesFailed')}</Text>
                    <Text className={styles.secondary}>
                      {getPanelErrorMessage(bound.error, Strings.getLang('gdRolesRetryHint'))}
                    </Text>
                  </View>
                ) : currentRole ? (
                  <View className={styles.roleSummary}>
                    <Image
                      src={currentRole.roleImgUrl || imgAvatarDefault}
                      mode="aspectFit"
                      className={styles.roleAvatar}
                    />
                    <View className={styles.roleText}>
                      <Text className={styles.roleName}>{currentRole.roleName}</Text>
                      <Text className={styles.secondary}>
                        {currentRole.useTimbreName || Strings.getLang('gdVoiceNotSet')}
                        {currentRole.useLangName ? ` · ${currentRole.useLangName}` : ''}
                      </Text>
                    </View>
                  </View>
                ) : (
                  <View className={styles.emptyRole}>
                    <Text className={styles.roleName}>{Strings.getLang('gdNoBoundRole')}</Text>
                    <Text className={styles.secondary}>{Strings.getLang('gdChooseRoleHint')}</Text>
                  </View>
                )}
                <View className={styles.roleActions}>
                  {!singleRole && (
                    <Button
                      type="primary"
                      round
                      customClass={styles.primaryAction}
                      onClick={() => (currentRole ? editRole(currentRole) : openRoles())}
                    >
                      {Strings.getLang(
                        currentRole?.bindRoleType === 1
                          ? 'gdCustomizeRole'
                          : currentRole
                          ? 'gdRoleAndVoice'
                          : 'gdChooseRole'
                      )}
                    </Button>
                  )}
                  <Button
                    round
                    plain
                    customClass={styles.secondaryAction}
                    disabled={!currentRole}
                    onClick={() => openHistory(currentRole)}
                  >
                    {Strings.getLang('gdHistory')}
                  </Button>
                </View>
                {singleRole && (
                  <Text className={styles.notice}>{Strings.getLang('gdSingleRole')}</Text>
                )}
                {bound.failed && currentRole && (
                  <Text className={clsx(styles.secondary, styles.refreshError)}>
                    {getPanelErrorMessage(bound.error, Strings.getLang('gdRolesRefreshFailed'))}
                  </Text>
                )}
              </View>

              <View id="homeVolumeCard" className={clsx(styles.card, styles.volumeCard)}>
                <View className={styles.cardHeading}>
                  <Text className={styles.sectionTitle}>{Strings.getLang('dsc_volume')}</Text>
                  <Text className={styles.volumeValue}>{hasVolume ? `${volume}%` : '—'}</Text>
                </View>
                <View className={styles.sliderArea}>
                  <Text className={styles.volumeEndpoint}>0</Text>
                  <View className={styles.sliderTrack}>
                    <Slider
                      key={sliderVersion}
                      className={styles.volumeSlider}
                      min={volumeSchema?.min ?? 0}
                      max={volumeSchema?.max ?? 100}
                      step={volumeSchema?.step ?? 1}
                      value={hasVolume ? volume : 0}
                      disabled={!canAdjustVolume || sendingVolume}
                      maxTrackColor="var(--gd-border, #dce6ef)"
                      minTrackColor="var(--gd-primary, #0068b7)"
                      maxTrackHeight="6px"
                      minTrackHeight="6px"
                      thumbHeight="26px"
                      thumbWidth="26px"
                      onAfterChange={setVolume}
                    />
                  </View>
                  <Text className={styles.volumeEndpoint}>100</Text>
                </View>
                <Text className={clsx(styles.secondary, styles.volumeHint)}>
                  {Strings.getLang(volumeHintKey)}
                </Text>
              </View>
            </View>
          </View>
          <View className={styles.bottomArea}>
            <View
              id="homeGuideEntry"
              className={styles.guideEntry}
              onClick={() => router.push('/gettingStarted')}
            >
              <View className={styles.guideText}>
                <Text className={styles.sectionTitle}>{Strings.getLang('gdGettingStarted')}</Text>
                <Text className={styles.secondary}>{Strings.getLang('gdGettingStartedHint')}</Text>
              </View>
              <Text className={styles.chevron}>›</Text>
            </View>
            <View id="homeBrands" className={styles.brandRow}>
              <Image src={gigaDeviceLogo} mode="aspectFit" className={styles.gigaLogo} />
              <Text className={styles.brandDivider}>×</Text>
              <Image src={tuyaOpenLogo} mode="aspectFit" className={styles.tuyaLogo} />
            </View>
          </View>
        </View>
      </ScrollView>

      <BottomSheet
        show={showRoles}
        title={Strings.getLang('gdChooseRole')}
        onClose={() => setShowRoles(false)}
        onClickOverlay={() => setShowRoles(false)}
        customClass={styles.roleSheet}
      >
        <View className={styles.roleTabs}>
          <Button
            round
            size="small"
            type={roleTab === 'recommended' ? 'primary' : 'default'}
            customClass={styles.roleTab}
            onClick={() => setRoleTab('recommended')}
          >
            {Strings.getLang('gdRecommendedRoles')}
          </Button>
          <Button
            round
            size="small"
            type={roleTab === 'custom' ? 'primary' : 'default'}
            customClass={styles.roleTab}
            onClick={() => setRoleTab('custom')}
          >
            {Strings.getLang('gdMyRoles')}
          </Button>
        </View>
        <ScrollView className={styles.roleScroll} scrollY>
          <Text className={styles.secondary}>
            {Strings.getLang(roleTab === 'recommended' ? 'gdRecommendedHint' : 'gdCustomHint')}
          </Text>
          {activeRoles.loading && (
            <View className={styles.loadingRow}>
              <Loading type="spinner" size="20px" />
              <Text>{Strings.getLang('gdRolesLoading')}</Text>
            </View>
          )}
          {activeRoles.failed && (
            <View className={styles.emptyRole}>
              <Text className={styles.secondary}>
                {getPanelErrorMessage(
                  activeRoles.error,
                  Strings.getLang(
                    roleTab === 'recommended' ? 'gdRecommendedFailed' : 'gdCustomFailed'
                  )
                )}
              </Text>
              <Button size="small" plain round onClick={activeRoles.refresh}>
                {Strings.getLang('gdRetry')}
              </Button>
            </View>
          )}
          {!activeRoles.loading && !activeRoles.failed && activeRoles.data.length === 0 && (
            <View className={styles.emptyRole}>
              <Text className={styles.secondary}>
                {Strings.getLang(roleTab === 'recommended' ? 'gdNoRecommended' : 'gdNoCustom')}
              </Text>
            </View>
          )}
          {activeRoles.data.map(role => (
            <View className={styles.pickerRole} key={role.roleId}>
              <View className={styles.roleSummary}>
                <Image
                  src={role.roleImgUrl || imgAvatarDefault}
                  mode="aspectFit"
                  className={styles.roleAvatar}
                />
                <View className={styles.roleText}>
                  <Text className={styles.roleName}>{role.roleName}</Text>
                  <Text className={styles.secondary}>
                    {role.useTimbreName || Strings.getLang('gdVoiceNotSet')}
                  </Text>
                </View>
              </View>
              <View className={styles.pickerActions}>
                <Button
                  size="small"
                  round
                  type={isInUse(role) ? 'default' : 'primary'}
                  disabled={isInUse(role) || !!bindingId || deleting}
                  loading={bindingId === role.roleId}
                  onClick={() => bindRole(role)}
                >
                  {Strings.getLang(isInUse(role) ? 'gdInUse' : 'gdUseRole')}
                </Button>
                <Button size="small" plain round onClick={() => editRole(role)}>
                  {Strings.getLang(role.bindRoleType === 1 ? 'gdCustomizeRole' : 'gdRoleAndVoice')}
                </Button>
                {role.bindRoleType === 0 && !isInUse(role) && (
                  <Button
                    size="small"
                    plain
                    round
                    disabled={!!bindingId || deleting}
                    onClick={() => setRoleToDelete(role)}
                  >
                    {Strings.getLang('gdDeleteRole')}
                  </Button>
                )}
              </View>
            </View>
          ))}
        </ScrollView>
        <View className={styles.addPanelAgentCustomRole}>
          <Button
            block
            round
            plain
            disabled={!devInfo?.devId || !!bindingId || deleting}
            onClick={() => editRole()}
          >
            {Strings.getLang('create_character')}
          </Button>
        </View>
      </BottomSheet>
      <DialogConfirm
        visible={!!roleToDelete}
        title={Strings.getLang('dsc_delete_role')}
        subTitle={Strings.getLang('dsc_delete_role_tips')}
        onConfirm={deleteRole}
        onClose={() => !deleting && setRoleToDelete(null)}
      />
    </View>
  );
};

export default AIDialogue;
