import { useCallback, useEffect, useRef, useState } from 'react';
import { offDpDataChange, onDpDataChange, showToast } from '@ray-js/ray';
import { useActions, useDevice, useProps } from '@ray-js/panel-sdk';
import Strings from '@/i18n';
import { volumeSetCode } from '@/constant/dpCodes';
import { devices } from '@/devices';

interface PendingVolume {
  value: number;
  timer: ReturnType<typeof setTimeout> | null;
}

/** Keep DP values in the SDK; local state only describes an outstanding command. */
export default function useVolumeControl() {
  const actions = useActions();
  const devInfo = useDevice(instance => instance.devInfo);
  const volume = useProps(props => props[volumeSetCode]);
  const hasVolume = typeof volume === 'number' && Number.isFinite(volume);
  const canAdjustVolume = devInfo?.isOnline === true && hasVolume;
  const pending = useRef<PendingVolume | null>(null);
  const [sendingVolume, setSendingVolume] = useState(false);
  const [sliderVersion, setSliderVersion] = useState(0);

  const clearPending = useCallback(() => {
    if (!pending.current) return;
    if (pending.current?.timer) clearTimeout(pending.current.timer);
    pending.current = null;
    setSendingVolume(false);
    setSliderVersion(version => version + 1);
  }, []);

  useEffect(() => {
    const volumeId = String(devices.common.getDpSchema()[volumeSetCode]?.id);
    const handleReport: Parameters<typeof onDpDataChange>[0] = event => {
      if (event.deviceId !== devInfo?.devId || !pending.current) return;
      try {
        const dps = typeof event.dps === 'string' ? JSON.parse(event.dps) : event.dps;
        const reported = dps?.[volumeId] ?? dps?.[volumeSetCode];
        if (typeof reported === 'number' && reported === pending.current.value) {
          clearPending();
        }
      } catch (error) {
        // A malformed unrelated report must not confirm this command.
      }
    };
    onDpDataChange(handleReport);
    return () => {
      offDpDataChange(handleReport);
      if (pending.current?.timer) clearTimeout(pending.current.timer);
      pending.current = null;
    };
  }, [devInfo?.devId, clearPending]);

  useEffect(() => {
    if (devInfo?.isOnline === false) clearPending();
  }, [devInfo?.isOnline, clearPending]);

  const setVolume = useCallback(
    (value: number) => {
      if (!canAdjustVolume || pending.current || value === volume) return;
      const command: PendingVolume = { value, timer: null };
      const fail = () => {
        if (pending.current !== command) return;
        clearPending();
        showToast({ title: Strings.getLang('gdVolumeFailed'), icon: 'none' });
      };
      pending.current = command;
      setSendingVolume(true);
      command.timer = setTimeout(fail, 10000);
      try {
        // dp-kit does not forward its Promise. Confirm using native DP reports.
        // Disable optimistic DP updates so the displayed value remains reported data.
        actions[volumeSetCode].set(value, { immediate: false, fail });
      } catch (error) {
        fail();
      }
    },
    [actions, canAdjustVolume, clearPending, volume]
  );

  return { volume, hasVolume, canAdjustVolume, sendingVolume, sliderVersion, setVolume };
}
