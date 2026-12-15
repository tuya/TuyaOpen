import { getPanelDeviceId } from './panelRoles';
import { deletePanelAgentChatHistory, fetchPanelAgentChatHistory } from '@tuya-miniapp/cloud-api';
import dayjs from 'dayjs';
import type { BindRoleType } from './panelRoles';

type CloudHistoryItem = Awaited<ReturnType<typeof fetchPanelAgentChatHistory>>[number];
type PanelHistoryFragment = Omit<CloudHistoryItem['question'][number], 'id'> & { id?: string };

// The view does not use document IDs or fragment IDs to render a conversation.
export type PanelHistoryItem = Omit<CloudHistoryItem, 'docId' | 'question' | 'answer'> & {
  docId?: string;
  question: PanelHistoryFragment[];
  answer: PanelHistoryFragment[];
};

export interface GetPanelHistoryParams {
  roleId: string | number;
  bindRoleType?: BindRoleType;
  /** Local page count only. A page after the first requires gmtEnd. */
  pageNo?: number;
  pageSize?: number;
  startTime?: string | number;
  endTime?: string | number;
  gmtStart?: number;
  gmtEnd?: number;
}

export interface PanelHistoryPage {
  list: PanelHistoryItem[];
  pageNo: number;
  pageSize: number;
  /** Continuation hint for legacy callers; the service does not return a page total. */
  totalPage: number;
  hasMore: boolean;
  nextEnd: number | null;
}

export interface ClearPanelHistoryMessagesParams {
  roleId: string | number;
  bindRoleType?: BindRoleType;
  /** Comma-separated requestId values, not docId values. */
  requestIds: string;
}

export class PanelHistoryApiError extends Error {
  readonly operation: string;

  readonly code: string;

  readonly cause: unknown;

  constructor(operation: string, code: string, message: string, cause?: unknown) {
    super(operation + ': ' + message);
    this.name = 'PanelHistoryApiError';
    this.operation = operation;
    this.code = code;
    this.cause = cause;
  }
}

const fail = (operation: string, code: string, message: string): never => {
  throw new PanelHistoryApiError(operation, code, message);
};

const withDevice = async <T>(operation: string, request: (devId: string) => Promise<T>) => {
  try {
    const devId = await getPanelDeviceId();
    if (typeof devId !== 'string' || !devId.trim()) {
      fail(operation, 'DEVICE_ID_MISSING', '设备信息尚未就绪，请从真实设备面板重新进入');
    }
    return await request(devId);
  } catch (error) {
    if (error instanceof PanelHistoryApiError) throw error;
    const detail = error && typeof error === 'object' ? (error as Record<string, unknown>) : {};
    const message = detail.errorMsg || detail.message || detail.errMsg || error;
    throw new PanelHistoryApiError(
      operation,
      String(detail.errorCode || detail.code || 'PANEL_API_FAILED'),
      typeof message === 'string' ? message : '历史服务请求失败，请重试',
      error
    );
  }
};

const roleParams = (roleId: string | number, bindRoleType: BindRoleType, operation: string) => {
  let id: string;
  if (typeof roleId === 'number' && Number.isSafeInteger(roleId)) id = String(roleId);
  else if (typeof roleId === 'string' && roleId.trim()) id = roleId;
  else return fail(operation, 'ROLE_ID_INVALID', '角色 ID 为空或无效');
  if (bindRoleType !== 0 && bindRoleType !== 1 && bindRoleType !== 2) {
    fail(operation, 'BIND_ROLE_TYPE_INVALID', '角色绑定类型必须是 0、1 或 2');
  }
  return { roleId: id, bindRoleType };
};

const timestamp = (value: number, operation: string): number => {
  if (Number.isSafeInteger(value) && value >= 0) return value;
  return fail(operation, 'TIME_INVALID', '历史时间范围或游标无效');
};

const legacyTime = (value: string | number | undefined, operation: string) => {
  if (value === undefined) return undefined;
  return timestamp(typeof value === 'number' ? value : dayjs(value).valueOf(), operation);
};

const positiveInteger = (value: number, operation: string): number => {
  if (Number.isSafeInteger(value) && value > 0) return value;
  return fail(operation, 'PAGINATION_INVALID', '分页参数必须是正整数');
};

const historyResult = (value: unknown, operation: string): PanelHistoryItem[] => {
  const invalidResponse = (): never =>
    fail(operation, 'RESPONSE_INVALID', '历史服务未返回有效的消息列表');
  // The SDK returns an array; older panel adapters may wrap it in a list field.
  const list = Array.isArray(value)
    ? value
    : value && typeof value === 'object' && Array.isArray((value as { list?: unknown }).list)
    ? (value as { list: unknown[] }).list
    : invalidResponse();
  const identifier = (input: unknown): string | undefined => {
    if (typeof input === 'string' && input.trim()) return input;
    if (typeof input === 'number' && Number.isSafeInteger(input) && input >= 0) {
      return String(input);
    }
    return undefined;
  };
  const fragments = (input: unknown): PanelHistoryFragment[] => {
    if (input === undefined || input === null) return [];
    if (typeof input === 'string') return [{ type: 'text', context: input }];
    if (!Array.isArray(input)) return invalidResponse();
    return input.reduce<PanelHistoryFragment[]>((result, fragment) => {
      // Empty/unsupported fragments must not hide other readable messages.
      if (!fragment || typeof fragment !== 'object' || typeof fragment.context !== 'string') {
        return result;
      }
      result.push({
        ...fragment,
        id: identifier(fragment.id),
        type: typeof fragment.type === 'string' ? fragment.type : 'text',
        context: fragment.context,
      });
      return result;
    }, []);
  };

  return list.map((input: unknown) => {
    if (!input || typeof input !== 'object') return invalidResponse();
    const item = input as Record<string, unknown>;
    const requestId = identifier(item.requestId);
    const gmtCreate =
      typeof item.gmtCreate === 'string' && /^\d+$/.test(item.gmtCreate.trim())
        ? Number(item.gmtCreate)
        : item.gmtCreate;
    // Keep real request IDs for deduplication/deletion and real timestamps for cursors.
    // Do not substitute a document ID or invent a current timestamp for a bad record.
    if (
      !requestId ||
      typeof gmtCreate !== 'number' ||
      !Number.isSafeInteger(gmtCreate) ||
      gmtCreate < 0
    ) {
      return invalidResponse();
    }
    return {
      ...item,
      requestId,
      docId: identifier(item.docId),
      gmtCreate,
      createTime:
        typeof item.createTime === 'string' && item.createTime.trim()
          ? item.createTime
          : dayjs(gmtCreate).format('YYYY-MM-DD HH:mm:ss'),
      question: fragments(item.question),
      answer: fragments(item.answer),
    };
  });
};

export const getDialogHistoryList = (params: GetPanelHistoryParams): Promise<PanelHistoryPage> =>
  withDevice('getDialogHistoryList', async devId => {
    const operation = 'getDialogHistoryList';
    const role = roleParams(params.roleId, params.bindRoleType ?? 0, operation);
    const pageNo = positiveInteger(params.pageNo ?? 1, operation);
    const pageSize = positiveInteger(params.pageSize ?? 10, operation);
    if (pageNo > 1 && params.gmtEnd === undefined) {
      fail(operation, 'CURSOR_REQUIRED', '加载更早历史必须传入上次返回的 nextEnd 游标');
    }
    const gmtStart =
      params.gmtStart === undefined
        ? legacyTime(params.startTime, operation)
        : timestamp(params.gmtStart, operation);
    const requestedEnd =
      params.gmtEnd === undefined
        ? legacyTime(params.endTime, operation)
        : timestamp(params.gmtEnd, operation);
    // Official contract: gmtStart and gmtEnd cannot both be absent.
    const gmtEnd = requestedEnd ?? (gmtStart === undefined ? Date.now() : undefined);
    if (gmtStart !== undefined && gmtEnd !== undefined && gmtStart > gmtEnd) {
      fail(operation, 'TIME_INVALID', '历史开始时间不能晚于结束时间');
    }
    const list = historyResult(
      await fetchPanelAgentChatHistory({
        devId,
        ...role,
        gmtStart,
        gmtEnd,
        fetchSize: pageSize,
        timeAsc: false,
      }),
      operation
    );
    const nextEnd = list.length ? Math.min(...list.map(item => item.gmtCreate)) : null;
    // Use the raw page length: an inclusive cursor can repeat the boundary requestId.
    const hasMore = list.length >= pageSize;
    if (hasMore && gmtEnd !== undefined && nextEnd !== null && nextEnd >= gmtEnd) {
      // Do not subtract one millisecond: that could silently skip records sharing a timestamp.
      fail(
        operation,
        'HISTORY_CURSOR_STALLED',
        '历史服务未返回更早的时间游标，已停止继续加载，请刷新后重试'
      );
    }
    return { list, pageNo, pageSize, totalPage: pageNo + (hasMore ? 1 : 0), hasMore, nextEnd };
  });

const mutationResult = (value: boolean, operation: string): boolean => {
  if (value !== true) fail(operation, 'OPERATION_REJECTED', '历史服务未确认删除成功');
  return value;
};

export const clearAgentHistoryMessage = (params: ClearPanelHistoryMessagesParams) =>
  withDevice('clearAgentHistoryMessage', async devId => {
    const operation = 'clearAgentHistoryMessage';
    const role = roleParams(params.roleId, params.bindRoleType ?? 0, operation);
    if (
      typeof params.requestIds !== 'string' ||
      params.requestIds.split(',').some(id => !id.trim())
    ) {
      fail(operation, 'REQUEST_IDS_INVALID', '请选择要删除的消息 requestId');
    }
    return mutationResult(
      await deletePanelAgentChatHistory({
        devId,
        ...role,
        requestIds: params.requestIds,
        clearAllHistory: false,
      }),
      operation
    );
  });

export const clearingHistoryRecord = (roleId: string | number, bindRoleType: BindRoleType = 0) =>
  withDevice('clearingHistoryRecord', async devId =>
    mutationResult(
      await deletePanelAgentChatHistory({
        devId,
        ...roleParams(roleId, bindRoleType, 'clearingHistoryRecord'),
        clearAllHistory: true,
      }),
      'clearingHistoryRecord'
    )
  );
