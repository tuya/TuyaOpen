import {
  getCloneTimbreAuthStatus,
  authCloneTimbre,
  getCloneTimbreConfig,
  validateCloneTimbreText,
  createCloneTimbre,
  getCloneTimbreList,
  deleteCloneTimbre,
  renameCloneTimbre,
  getOrCreateCloneTimbreSampleUrl,
} from '@tuya-miniapp/cloud-api';
import { getTimbreMarketList } from './panelRoles';

// The documented cloning APIs are account-scoped. Do not inject a device ID.
export {
  getCloneTimbreAuthStatus,
  authCloneTimbre,
  getCloneTimbreConfig,
  validateCloneTimbreText,
  createCloneTimbre,
  getCloneTimbreList,
  deleteCloneTimbre,
  renameCloneTimbre,
  getOrCreateCloneTimbreSampleUrl,
};

export type PanelCloneTimbre = Awaited<ReturnType<typeof getCloneTimbreList>>[number];

// A local composition of documented queries. Defaults come from the cloud voice
// record; no undocumented restore/reset endpoint or guessed numeric value is used.
export const loadTimbreDefaults = async (
  voiceId: string,
  lang: string,
  cloneTimbreId?: string
): Promise<{ speed: number; tone: number }> => {
  if (cloneTimbreId) {
    const item = (await getCloneTimbreList()).find(
      voice =>
        voice.cloneTimbreId === cloneTimbreId && voice.voiceId === voiceId && voice.state === 1
    );
    if (item) return { speed: item.speed, tone: item.tone };
  } else {
    const pageSize = 100;
    let pageNo = 1;
    let totalPage = 1;
    do {
      // Query pages in order and stop once the selected voice is found.
      // eslint-disable-next-line no-await-in-loop
      const result = await getTimbreMarketList({ pageNo, pageSize, keyWord: '', tag: '', lang });
      const item = result.list.find(voice => voice.voiceId === voiceId);
      if (item) return { speed: item.speed, tone: item.tone };
      if (!result.list.length) break;
      const { totalPage: nextTotalPage } = result;
      totalPage = nextTotalPage;
      pageNo += 1;
    } while (pageNo <= totalPage);
  }
  throw new Error('TIMBRE_DEFAULTS_UNAVAILABLE');
};
