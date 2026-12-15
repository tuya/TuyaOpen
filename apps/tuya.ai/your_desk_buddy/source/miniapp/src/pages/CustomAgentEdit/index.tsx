import React, { FC, useCallback, useEffect, useRef, useState } from 'react';
import {
  View,
  Text,
  Image,
  router,
  showToast,
  showLoading,
  hideLoading,
  location,
  navigateBack,
  Label,
} from '@ray-js/ray';
import { useSelector, useDispatch } from 'react-redux';
import { Icon } from '@ray-js/svg';
import { Button, Field } from '@ray-js/smart-ui';
import clsx from 'clsx';
import { TopBar, TouchableOpacity, DialogPicker, AvatarBar } from '@/components';
import PickerItem from '@/components/PickerItem';
import Strings from '@/i18n';
import { getPanelErrorMessage } from '@/api/panelError';
import { icons, imgAvatarDefault } from '@/res';
import { selectSystemInfo } from '@/redux/modules/systemInfoSlice';
import { emitter, getTheme, removeSpecialChars } from '@/utils';
import { selectRoleInfo, updateRoleInfo } from '@/redux/modules/roleInfoSlice';
import {
  getPanelAgentConfigLanguageList,
  getPanelAgentConfigLlmList,
  addPanelAgentCustomRole,
  createPanelAgentRoleFromTemplate,
  updatePanelAgentCustomRole,
  getPanelAgentCustomRoleDetail,
  getPanelAgentRoleTemplateList,
  getPanelAgentRoleTemplateDetail,
} from '@/api/index_highway';
import styles from './index.module.less';

const MAX_NAME_LENGTH = 30;
const MAX_INTRO_LENGTH = 1000;
const MAX_MEMORY_LENGTH = 2000;

type LoadStatus = 'idle' | 'loading' | 'ready' | 'error';
type PickerOption = { key: string; dataString: string; hasDefault?: boolean };
type TemplateOption = { roleId: string; roleName: string; roleIcon: string };
type RoleData = Record<string, unknown>;
type RoleForm = {
  name: string;
  introduction: string;
  memoryInfo: string;
  roleImgUrl: string;
  voiceId: string;
  voiceName: string;
  languageCode: string;
  languageName: string;
  modelId: string;
  modelName: string;
};

const emptyRoleInfo = {
  roleImgUrl: '',
  voiceId: '',
  voiceName: '',
  useLang: '',
  useLangId: '',
  roleTemplateId: '',
  supportLangs: '',
};

const textValue = (value: unknown): string => (typeof value === 'string' ? value : '');
const identifier = (value: unknown): string => {
  const result = typeof value === 'number' ? String(value) : textValue(value).trim();
  return result === 'undefined' || result === 'null' ? '' : result;
};

const readList = (value: unknown): RoleData[] => {
  if (!Array.isArray(value)) throw new Error('Invalid role configuration list');
  return value.filter(item => item && typeof item === 'object');
};

const modelOptions = (value: unknown): PickerOption[] => {
  const items = readList(value)
    .map(item => ({ key: identifier(item.llmId), dataString: textValue(item.llmName) }))
    .filter(item => item.key && item.dataString);
  return items;
};

const languageOptions = (value: unknown): PickerOption[] => {
  const items = readList(value)
    .map(item => ({
      key: identifier(item.langCode),
      dataString: textValue(item.langName),
      hasDefault: item.hasDefault === true,
    }))
    .filter(item => item.key && item.dataString);
  return items;
};

const templateOptions = (value: unknown): TemplateOption[] =>
  readList(value)
    .map(item => ({
      roleId: identifier(item.roleId),
      roleName: textValue(item.roleName),
      roleIcon: textValue(item.roleIcon) || textValue(item.roleImgUrl) || imgAvatarDefault,
    }))
    .filter(item => item.roleId);

// Each list can fail/retry independently; opening a picker reuses an in-flight request.
const useRoleOptions = <T,>(
  loader: () => Promise<unknown>,
  normalize: (value: unknown) => T[],
  enabled = true
) => {
  const [items, setItems] = useState<T[]>([]);
  const [status, setStatus] = useState<LoadStatus>('idle');
  const [error, setError] = useState<unknown>(null);
  const mounted = useRef(false);
  const pending = useRef<Promise<T[] | null> | null>(null);
  const reload = useCallback((): Promise<T[] | null> => {
    if (pending.current) return pending.current;
    setStatus('loading');
    setError(null);
    pending.current = Promise.resolve()
      .then(loader)
      .then(normalize)
      .then(result => {
        if (!mounted.current) return null;
        setItems(result);
        setStatus('ready');
        return result;
      })
      .catch(reason => {
        if (mounted.current) {
          setError(reason);
          setStatus('error');
        }
        return null;
      })
      .finally(() => {
        pending.current = null;
      });
    return pending.current;
  }, [loader, normalize]);

  useEffect(() => {
    mounted.current = true;
    if (enabled) reload();
    return () => {
      mounted.current = false;
    };
  }, [enabled, reload]);

  return { items, status, error, reload };
};

const CustomAgentEdit: FC = () => {
  const dispatch = useDispatch();
  // location.query is shared with the avatar/voice pages. Capture this edit session once.
  const [route] = useState(() => {
    const query = location.query as { roleId?: string; templateId?: string; source?: string };
    const roleId = query.source === 'createRole' ? '' : identifier(query.roleId);
    return {
      roleId,
      templateId: roleId ? '' : identifier(query.templateId),
      source: query.source || '',
    };
  });
  const { language } = useSelector(selectSystemInfo);
  const roleInfo = useSelector(selectRoleInfo);
  const [sessionReady, setSessionReady] = useState(false);
  const [themeColor] = useState(getTheme);
  const [form, setForm] = useState<RoleForm>(() => {
    const languageCode = '';
    return {
      name: '',
      introduction: '',
      memoryInfo: '',
      roleImgUrl: '',
      voiceId: '',
      voiceName: '',
      languageCode,
      languageName: '',
      modelId: '',
      modelName: '',
    };
  });
  const [templateRoleId, setTemplateRoleId] = useState(route.templateId);
  const canEditMemory = !!(route.roleId || templateRoleId);
  const [detailStatus, setDetailStatus] = useState<LoadStatus>('idle');
  const [detailError, setDetailError] = useState<unknown>(null);
  const [isShowLanguageDialog, setIsShowLanguageDialog] = useState(false);
  const [isShowModelDialog, setIsShowModelDialog] = useState(false);
  const [isSaving, setIsSaving] = useState(false);
  const mounted = useRef(false);
  const saving = useRef(false);
  const detailReady = useRef(!route.roleId && !route.templateId);
  const detailRequest = useRef(0);
  const loadedDetail = useRef<RoleData>({});
  const touched = useRef<Partial<Record<keyof RoleForm, boolean>>>({});
  const models = useRoleOptions(getPanelAgentConfigLlmList, modelOptions);
  const languages = useRoleOptions(getPanelAgentConfigLanguageList, languageOptions);
  const templates = useRoleOptions(
    getPanelAgentRoleTemplateList,
    templateOptions,
    !route.roleId && !route.templateId && route.source !== 'createRole'
  );

  // Use an actual cloud option/code, including the documented hasDefault flag.
  useEffect(() => {
    if (route.roleId || route.templateId || touched.current.languageCode || !languages.items.length)
      return;
    setForm(current => {
      if (languages.items.some(option => option.key === current.languageCode)) return current;
      const preferred = languages.items.find(option => option.hasDefault) || languages.items[0];
      return { ...current, languageCode: preferred.key, languageName: preferred.dataString };
    });
  }, [languages.items, route]);

  const changeForm = useCallback((patch: Partial<RoleForm>) => {
    (Object.keys(patch) as Array<keyof RoleForm>).forEach(key => {
      touched.current[key] = true;
    });
    setForm(current => ({ ...current, ...patch }));
  }, []);

  const loadDetail = useCallback(
    async (templateId: string) => {
      const request = ++detailRequest.current;
      detailReady.current = false;
      setDetailStatus('loading');
      setDetailError(null);
      try {
        const response: unknown = route.roleId
          ? await getPanelAgentCustomRoleDetail(route.roleId)
          : await getPanelAgentRoleTemplateDetail(templateId);
        if (!mounted.current || request !== detailRequest.current) return;
        if (!response || typeof response !== 'object' || Array.isArray(response)) {
          throw new Error('Invalid role detail');
        }
        const data = response as RoleData;
        if (!identifier(data.roleId) && !identifier(data.templateId)) {
          throw new Error('Missing role identity');
        }
        loadedDetail.current = data;
        const voiceId = identifier(data.useTimbreId) || identifier(data.useVoiceId);
        const patch: RoleForm = {
          name: textValue(data.roleName),
          introduction: textValue(data.roleIntroduce),
          memoryInfo: textValue(data.memoryInfo),
          roleImgUrl: textValue(data.roleImgUrl) || textValue(data.roleIcon),
          voiceId,
          voiceName: textValue(data.useTimbreName) || textValue(data.useVoiceName) || voiceId,
          languageCode: identifier(data.useLangCode),
          languageName: textValue(data.useLangName) || identifier(data.useLangCode),
          modelId: identifier(data.useLlmId),
          modelName: textValue(data.useLlmName) || identifier(data.useLlmId),
        };
        setForm(current => {
          const next = { ...current };
          (Object.keys(patch) as Array<keyof RoleForm>).forEach(key => {
            // Missing defaults and late responses must not erase local input/selections.
            if (patch[key] && !touched.current[key]) next[key] = patch[key];
          });
          return next;
        });
        detailReady.current = true;
        setDetailStatus('ready');
      } catch (error) {
        if (mounted.current && request === detailRequest.current) {
          setDetailError(error);
          setDetailStatus('error');
        }
      }
    },
    [route]
  );

  useEffect(() => {
    mounted.current = true;
    dispatch(updateRoleInfo(emptyRoleInfo));
    setSessionReady(true);
    if (route.roleId || route.templateId) loadDetail(route.templateId);
    return () => {
      mounted.current = false;
      detailRequest.current += 1;
      dispatch(updateRoleInfo(emptyRoleInfo));
    };
  }, [dispatch, loadDetail, route]);

  useEffect(() => {
    if (!sessionReady) return;
    const patch: Partial<RoleForm> = {};
    if (roleInfo?.roleImgUrl) patch.roleImgUrl = roleInfo.roleImgUrl;
    if (roleInfo?.voiceId) {
      patch.voiceId = roleInfo.voiceId;
      patch.voiceName = roleInfo.voiceName || roleInfo.voiceId;
    }
    if (roleInfo?.useLangId) {
      patch.languageCode = roleInfo.useLangId;
      patch.languageName = roleInfo.useLang || roleInfo.useLangId;
    }
    if (Object.keys(patch).length) {
      changeForm(patch);
      dispatch(updateRoleInfo(emptyRoleInfo));
    }
  }, [changeForm, dispatch, roleInfo, sessionReady]);

  const nameErrorMessage =
    form.name !== removeSpecialChars(form.name) ? Strings.getLang('clone_name_tip_new') : '';

  const handleTextChange =
    (key: 'name' | 'introduction' | 'memoryInfo', limit: number) => (event: { detail: string }) => {
      if (saving.current) return;
      const value = textValue(event.detail);
      if (value.length > limit) {
        showToast({ title: Strings.getLang('max_length_reached'), icon: 'none' });
        return;
      }
      changeForm({ [key]: value });
    };

  const handleSelectImage = () => {
    if (saving.current) return;
    router.push(`/avatarSelect?templateRoleId=${encodeURIComponent(templateRoleId)}`);
  };

  const handleSelectTemplate = (templateId: string, isChecked: boolean) => {
    if (saving.current) return;
    if (isChecked) {
      handleSelectImage();
      return;
    }
    setTemplateRoleId(templateId);
    loadDetail(templateId);
  };

  const openModelPicker = async () => {
    if (saving.current) return;
    const options =
      models.status === 'ready' && models.items.length ? models.items : await models.reload();
    if (!mounted.current || !options) return;
    if (options.length) setIsShowModelDialog(true);
    else showToast({ title: Strings.getLang('gdNoModels'), icon: 'none' });
  };

  const openLanguagePicker = async () => {
    if (saving.current) return;
    const options =
      languages.status === 'ready' && languages.items.length
        ? languages.items
        : await languages.reload();
    if (!mounted.current || !options) return;
    if (options.length) setIsShowLanguageDialog(true);
    else showToast({ title: Strings.getLang('gdNoLanguages'), icon: 'none' });
  };

  const handleSave = async () => {
    if (saving.current || !sessionReady || !detailReady.current) return;
    const missingField =
      !form.name.trim() || nameErrorMessage
        ? 'role_name'
        : !form.introduction.trim()
        ? 'introduction'
        : !form.voiceId
        ? 'role_voice'
        : !form.languageCode
        ? 'dsc_language_type'
        : !form.modelId
        ? 'model'
        : '';
    if (missingField) {
      showToast({
        title: `${Strings.getLang('please_complete')}${Strings.getLang(missingField)}`,
        icon: 'error',
      });
      return;
    }
    if (!form.roleImgUrl) {
      showToast({ title: Strings.getLang('select_avatar'), icon: 'none' });
      return;
    }

    const detail = loadedDetail.current;
    const params = {
      roleName: form.name.trim(),
      roleIntroduce: form.introduction.trim(),
      roleImgUrl: form.roleImgUrl,
      useLangCode: form.languageCode,
      useTimbreId: form.voiceId,
      useLlmId: form.modelId,
      ...(canEditMemory &&
      (form.memoryInfo || touched.current.memoryInfo || typeof detail.memoryInfo === 'string')
        ? { memoryInfo: form.memoryInfo }
        : {}),
      ...(typeof detail.roleDesc === 'string' ? { roleDesc: detail.roleDesc } : {}),
      ...(detail.roleVariables && typeof detail.roleVariables === 'object'
        ? { roleVariables: detail.roleVariables }
        : {}),
      ...(detail.speed != null ? { speed: String(detail.speed) } : {}),
      ...(detail.tone != null ? { tone: String(detail.tone) } : {}),
    };

    // Lock synchronously: a second tap can arrive before React commits isSaving.
    saving.current = true;
    setIsSaving(true);
    let saved = false;
    try {
      showLoading({ title: '' });
      let result: unknown;
      if (route.roleId) {
        result = await updatePanelAgentCustomRole({ ...params, roleId: route.roleId });
      } else if (templateRoleId) {
        result = await createPanelAgentRoleFromTemplate({
          ...params,
          roleId: identifier(detail.roleId) || templateRoleId,
        });
      } else {
        result = await addPanelAgentCustomRole(params);
      }
      if (result === false || result == null || result === '') throw new Error('Role save failed');
      saved = true;
      emitter.emit('refreshDialogData', '');
      if (mounted.current) {
        showToast({ title: Strings.getLang('save_success'), icon: 'success' });
        navigateBack({ delta: 1 });
      }
    } catch (error) {
      if (mounted.current) {
        showToast({
          title: getPanelErrorMessage(error, Strings.getLang('save_failed')),
          icon: 'error',
        });
      }
    } finally {
      hideLoading();
      // Keep a successful save locked until navigation completes.
      if (!saved) {
        saving.current = false;
        if (mounted.current) setIsSaving(false);
      }
    }
  };

  const renderRequireTitle = (title: string) => (
    <View style={{ display: 'flex' }}>
      <Text style={{ color: 'red', fontSize: '32rpx', marginTop: '6rpx' }}>*</Text>
      <Label style={{ fontWeight: '500', fontSize: '32rpx', marginLeft: '10rpx' }}>{title}</Label>
    </View>
  );

  const selectedTemplate = templates.items.find(item => item.roleId === templateRoleId);
  const languageName =
    languages.items.find(item => item.key === form.languageCode)?.dataString ||
    form.languageName ||
    form.languageCode;
  const modelName =
    models.items.find(item => item.key === form.modelId)?.dataString ||
    form.modelName ||
    Strings.getLang('please_select_model');

  return (
    <View className={styles.view}>
      <TopBar title={Strings.getLang('custom_agent_edit')} backgroundColor="#daecf6" />
      <View className={styles.content}>
        {templates.items.length > 0 && (
          <AvatarBar
            tags={templates.items}
            value={selectedTemplate?.roleId || templateRoleId}
            roleInfo={{
              roleImgUrl: form.roleImgUrl,
              roleTemplateId: form.roleImgUrl ? selectedTemplate?.roleId || templateRoleId : '',
            }}
            className={styles.avatarBarBox}
            onClick={handleSelectTemplate}
          />
        )}
        {(!templates.items.length || !selectedTemplate) && (
          <TouchableOpacity className={styles.avatarBox} onClick={handleSelectImage}>
            <Image src={form.roleImgUrl || imgAvatarDefault} className={styles.avatar} />
            <View className={styles.avatarPlus} style={{ backgroundColor: themeColor }}>
              <Icon d={icons.plus} color="#FFFFFF" />
            </View>
          </TouchableOpacity>
        )}

        {templates.status === 'error' && (
          <TouchableOpacity className={styles.loadStatus} onClick={() => templates.reload()}>
            <Text>
              {getPanelErrorMessage(templates.error, Strings.getLang('gdRoleTemplatesLoadFailed'))}
            </Text>
          </TouchableOpacity>
        )}
        {(templates.status === 'loading' || detailStatus === 'loading') && (
          <View className={styles.loadStatus}>
            <Text>{Strings.getLang('gdRoleEditLoading')}</Text>
          </View>
        )}
        {detailStatus === 'error' && (
          <TouchableOpacity
            className={styles.loadStatus}
            onClick={() => loadDetail(templateRoleId)}
          >
            <Text>
              {getPanelErrorMessage(detailError, Strings.getLang('gdRoleDetailLoadFailed'))}
            </Text>
          </TouchableOpacity>
        )}

        <View className={styles.formItemCommon}>
          <Field
            value={form.name}
            labelClass={styles.inputLabel}
            label={Strings.getLang('role_name')}
            placeholder={Strings.getLang('please_input_name')}
            onInput={handleTextChange('name', MAX_NAME_LENGTH)}
            maxlength={MAX_NAME_LENGTH}
            customStyle={{ width: '100%', borderRadius: '32rpx', padding: '32rpx 32rpx' }}
            inputClass={styles.input}
            errorMessage={nameErrorMessage}
            disabled={isSaving}
            showWordLimit
            required
          />
        </View>

        <View className={clsx(styles.formItemCommon, styles.textArea)}>
          <Field
            value={form.introduction}
            labelClass={styles.inputLabel}
            label={Strings.getLang('introduction')}
            type="textarea"
            placeholder={Strings.getLang('please_input_introduction')}
            maxlength={MAX_INTRO_LENGTH}
            onInput={handleTextChange('introduction', MAX_INTRO_LENGTH)}
            disabled={isSaving}
            customStyle={{ width: '100%', borderRadius: '32rpx', padding: '32rpx 32rpx' }}
            required
          />
        </View>

        <View className={styles.formItemPicker}>
          <PickerItem
            width="100%"
            height="108rpx"
            title={renderRequireTitle(Strings.getLang('role_voice'))}
            subTitle={form.voiceName || Strings.getLang('navigate_to_edit')}
            isDiySubTitle={false}
            outerContainerStyle={{ borderRadius: '32rpx 32rpx 0rpx 0rpx' }}
            onClick={() => {
              if (saving.current) return;
              if (!languages.items.some(option => option.key === form.languageCode)) {
                openLanguagePicker();
                return;
              }
              touched.current.languageCode = true;
              touched.current.languageName = true;
              router.push(
                `/voiceSquare?lang=${encodeURIComponent(
                  form.languageCode
                )}&squareEntry=role&selectedVoiceId=${encodeURIComponent(form.voiceId)}`
              );
            }}
          />
        </View>
        <View className={styles.formItemPicker}>
          <PickerItem
            width="620rpx"
            height="108rpx"
            title={renderRequireTitle(Strings.getLang('dsc_language_type'))}
            subTitle={
              languages.status === 'error'
                ? getPanelErrorMessage(
                    languages.error,
                    Strings.getLang('gdRoleLanguagesLoadFailed')
                  )
                : languages.status === 'loading'
                ? Strings.getLang('gdRoleEditLoading')
                : languages.status === 'ready' && !languages.items.length
                ? Strings.getLang('gdNoLanguages')
                : languageName
            }
            isDiySubTitle={false}
            innerContainerStyle={{ padding: '0' }}
            outerContainerStyle={{ borderRadius: '0rpx', padding: 0 }}
            onClick={openLanguagePicker}
          />
        </View>

        <View className={styles.formItemPicker}>
          <PickerItem
            width="100%"
            height="108rpx"
            title={renderRequireTitle(Strings.getLang('model'))}
            subTitle={
              models.status === 'error'
                ? getPanelErrorMessage(models.error, Strings.getLang('gdRoleModelsLoadFailed'))
                : models.status === 'loading'
                ? Strings.getLang('gdRoleEditLoading')
                : models.status === 'ready' && !models.items.length
                ? Strings.getLang('gdNoModels')
                : modelName
            }
            isDiySubTitle={false}
            outerContainerStyle={{ borderRadius: '0rpx 0rpx 32rpx 32rpx', marginBottom: '24rpx' }}
            onClick={openModelPicker}
          />
        </View>

        {canEditMemory && (
          <View className={clsx(styles.formItemCommon, styles.textArea)}>
            <Field
              value={form.memoryInfo}
              labelClass={styles.inputLabel}
              label={Strings.getLang('memory')}
              type="textarea"
              placeholder={Strings.getLang('please_input_memory')}
              maxlength={MAX_MEMORY_LENGTH}
              onInput={handleTextChange('memoryInfo', MAX_MEMORY_LENGTH)}
              disabled={isSaving}
            />
          </View>
        )}
      </View>

      <Button
        color={themeColor}
        customClass={styles.bottomBtn}
        loading={isSaving}
        disabled={
          isSaving ||
          !sessionReady ||
          (!!(route.roleId || templateRoleId) && detailStatus !== 'ready')
        }
        onClick={handleSave}
      >
        {Strings.getLang('save')}
      </Button>

      {isShowModelDialog && (
        <DialogPicker
          visible
          onClose={() => setIsShowModelDialog(false)}
          title={Strings.getLang('model')}
          rangeList={models.items}
          onConfirm={(modelKey: string) => {
            const option = models.items.find(item => item.key === modelKey);
            if (option) changeForm({ modelId: option.key, modelName: option.dataString });
            setIsShowModelDialog(false);
          }}
          defaultValue={form.modelId}
          isDataStringName
          isKeyValue
        />
      )}

      {isShowLanguageDialog && (
        <DialogPicker
          visible
          onClose={() => setIsShowLanguageDialog(false)}
          title={Strings.getLang('dsc_language_select')}
          rangeList={languages.items}
          onConfirm={(langKey: string) => {
            const option = languages.items.find(item => item.key === langKey);
            if (option) {
              changeForm({
                languageCode: option.key,
                languageName: option.dataString,
                ...(form.languageCode !== option.key ? { voiceId: '', voiceName: '' } : {}),
              });
            }
            setIsShowLanguageDialog(false);
          }}
          defaultValue={form.languageCode}
          isDataStringName
          isKeyValue
        />
      )}
    </View>
  );
};

export default CustomAgentEdit;
