import { getDevInfo, initDevInfo } from '@ray-js/ray';
import {
  addPanelAgentCustomRole as requestAddPanelAgentCustomRole,
  bindPanelAgentWithRole as requestBindPanelAgentWithRole,
  createPanelAgentRoleFromTemplate as requestCreatePanelAgentRoleFromTemplate,
  deletePanelAgentCustomRole as requestDeletePanelAgentCustomRole,
  getPanelAgentBoundRole as requestGetPanelAgentBoundRole,
  getPanelAgentConfigAvatarList as requestGetPanelAgentConfigAvatarList,
  getPanelAgentConfigLanguageList as requestGetPanelAgentConfigLanguageList,
  getPanelAgentConfigLlmList as requestGetPanelAgentConfigLlmList,
  getPanelAgentCustomRoleDetail as requestGetPanelAgentCustomRoleDetail,
  getPanelAgentCustomRolePage as requestGetPanelAgentCustomRolePage,
  getPanelAgentRoleTemplateDetail as requestGetPanelAgentRoleTemplateDetail,
  getPanelAgentRoleTemplateList as requestGetPanelAgentRoleTemplateList,
  getTimbreMarketList as requestGetTimbreMarketList,
  initializePanelAgentRoleBinding as requestInitializePanelAgentRoleBinding,
  updatePanelAgentCustomRole as requestUpdatePanelAgentCustomRole,
} from '@tuya-miniapp/cloud-api';

export type BindRoleType = 0 | 1 | 2;

// View model populated by usePanelRoles; SDK responses remain unchanged here.
export interface PanelRole {
  roleId: string;
  roleName: string;
  roleImgUrl: string;
  useTimbreName: string;
  useLangName: string;
  useTimbreId: string;
  templateId?: string;
  bindRoleType: BindRoleType;
  inBind: boolean;
  roleDesc?: string;
  roleIntroduce?: string;
  lastTextAnswer?: string;
}

// Only local device/identifier checks use this error; cloud failures pass through unchanged.
export class PanelRoleApiError extends Error {
  readonly operation: string;

  readonly code: string;

  readonly cause: unknown;

  constructor(operation: string, code: string, message: string, cause?: unknown) {
    super(operation + ': ' + message);
    this.name = 'PanelRoleApiError';
    this.operation = operation;
    this.code = code;
    this.cause = cause;
  }
}

let deviceReady: Promise<string> | undefined;

export const getPanelDeviceId = async (): Promise<string> => {
  const cachedId = getDevInfo()?.devId;
  if (cachedId) return cachedId;

  // Ray initializes from the real panel launch options and owns the device cache.
  // Share only the pending initialization so failures can be retried.
  if (!deviceReady) {
    deviceReady = initDevInfo()
      .then(info => {
        const devId = getDevInfo()?.devId || info?.devId;
        if (!devId) {
          throw new PanelRoleApiError('getPanelDeviceId', 'DEVICE_ID_MISSING', 'DEVICE_ID_MISSING');
        }
        return devId;
      })
      .finally(() => {
        deviceReady = undefined;
      });
  }
  return deviceReady;
};

const withDevice = async <T>(request: (devId: string) => Promise<T>) =>
  request(await getPanelDeviceId());

const roleIdValue = (roleId: string | number): string => {
  if (typeof roleId === 'string') return roleId;
  if (!Number.isSafeInteger(roleId)) {
    throw new PanelRoleApiError('roleId', 'ROLE_ID_INVALID', 'ROLE_ID_INVALID');
  }
  return String(roleId);
};

export const getPanelAgentConfigLanguageList = () =>
  withDevice(devId => requestGetPanelAgentConfigLanguageList({ devId }));

export const getPanelAgentConfigLlmList = () =>
  withDevice(devId => requestGetPanelAgentConfigLlmList({ devId }));

export const getPanelAgentConfigAvatarList = () =>
  withDevice(devId => requestGetPanelAgentConfigAvatarList({ devId }));

type CustomRolePageParams = Omit<Parameters<typeof requestGetPanelAgentCustomRolePage>[0], 'devId'>;

export const getPanelAgentCustomRolePage = (params: Partial<CustomRolePageParams> = {}) =>
  withDevice(devId =>
    requestGetPanelAgentCustomRolePage({ pageNo: 1, pageSize: 100, ...params, devId })
  );

type RecommendedRoleParams = Omit<
  Parameters<typeof requestGetPanelAgentRoleTemplateList>[0],
  'devId'
>;

export const getPanelAgentRoleTemplateList = (params: RecommendedRoleParams = {}) =>
  withDevice(devId => requestGetPanelAgentRoleTemplateList({ ...params, devId }));

export const initializePanelAgentRoleBinding = () =>
  withDevice(devId => requestInitializePanelAgentRoleBinding({ devId }));

export const getPanelAgentBoundRole = () =>
  withDevice(devId => requestGetPanelAgentBoundRole({ devId }));

export const getPanelAgentCustomRoleDetail = (roleId: string | number) =>
  withDevice(devId => requestGetPanelAgentCustomRoleDetail({ devId, roleId: roleIdValue(roleId) }));

export const getPanelAgentRoleTemplateDetail = (roleId: string | number) =>
  withDevice(devId =>
    requestGetPanelAgentRoleTemplateDetail({ devId, roleId: roleIdValue(roleId) })
  );

export const loadPanelRoleInfo = (roleId: string | number, bindRoleType: BindRoleType = 0) =>
  withDevice(devId => {
    // Fixed single-role projects have no custom/template detail endpoint.
    if (bindRoleType === 2) return requestGetPanelAgentBoundRole({ devId });
    const params = { devId, roleId: roleIdValue(roleId) };
    return bindRoleType === 1
      ? requestGetPanelAgentRoleTemplateDetail(params)
      : requestGetPanelAgentCustomRoleDetail(params);
  });

export const bindPanelAgentWithRole = (roleId: string | number, bindRoleType: BindRoleType = 0) =>
  withDevice(devId =>
    requestBindPanelAgentWithRole({ devId, roleId: roleIdValue(roleId), bindRoleType })
  );

export const deletePanelAgentCustomRole = (roleId: string | number) =>
  withDevice(devId => requestDeletePanelAgentCustomRole({ devId, roleId: roleIdValue(roleId) }));

type AddRoleParams = Omit<Parameters<typeof requestAddPanelAgentCustomRole>[0], 'devId'>;
type EditRoleParams = Omit<Parameters<typeof requestUpdatePanelAgentCustomRole>[0], 'devId'>;
export type CreateRoleParams = Omit<AddRoleParams, 'useLlmId'> & {
  useLlmId?: string | number;
  memoryInfo?: string;
};
export type UpdateRoleParams = Omit<EditRoleParams, 'useLlmId'> & { useLlmId?: string | number };
export type CreateRoleFromTemplateParams = Omit<
  Parameters<typeof requestCreatePanelAgentRoleFromTemplate>[0],
  'devId' | 'useLlmId'
> & { useLlmId?: string | number };

const roleFields = <T extends { useLlmId?: string | number }>(params: T) => ({
  ...params,
  useLlmId: params.useLlmId === undefined ? undefined : String(params.useLlmId),
});

export const addPanelAgentCustomRole = ({ memoryInfo: _memoryInfo, ...params }: CreateRoleParams) =>
  // The SDK add contract has no memoryInfo; edit/template creation support it.
  withDevice(devId => requestAddPanelAgentCustomRole({ ...roleFields(params), devId }));

export const updatePanelAgentCustomRole = (params: UpdateRoleParams) =>
  withDevice(devId =>
    requestUpdatePanelAgentCustomRole({
      ...roleFields(params),
      roleId: roleIdValue(params.roleId),
      devId,
    })
  );

export const createPanelAgentRoleFromTemplate = (params: CreateRoleFromTemplateParams) =>
  withDevice(devId =>
    requestCreatePanelAgentRoleFromTemplate({
      ...roleFields(params),
      // Pass the source roleId, never the separate templateId metadata.
      roleId: roleIdValue(params.roleId),
      devId,
    })
  );

type TimbreListParams = Omit<Parameters<typeof requestGetTimbreMarketList>[0], 'devId'>;

export const getTimbreMarketList = (params: TimbreListParams) =>
  withDevice(devId => requestGetTimbreMarketList({ ...params, devId }));
