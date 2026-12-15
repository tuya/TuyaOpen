import { useCallback, useEffect, useRef, useState } from 'react';
import {
  BindRoleType,
  getPanelAgentCustomRolePage,
  initializePanelAgentRoleBinding,
  getPanelAgentRoleTemplateList,
  PanelRole,
} from '@/api/index_highway';

const emptyRoles: PanelRole[] = [];

const loadBoundRole = async (): Promise<PanelRole | null> => {
  const role = await initializePanelAgentRoleBinding();
  return role
    ? { ...role, bindRoleType: role.bindRoleType as BindRoleType, inBind: role.inBind === true }
    : null;
};

const loadRecommendedRoles = async (): Promise<PanelRole[]> =>
  (await getPanelAgentRoleTemplateList()).filter(Boolean).map(role => ({
    ...role,
    bindRoleType: 1,
    inBind: role.bindStatus === true,
  }));

const loadCustomRoles = async (): Promise<PanelRole[]> =>
  (await getPanelAgentCustomRolePage()).list.filter(Boolean).map(role => ({
    ...role,
    bindRoleType: 0,
    inBind: role.inBind === true,
  }));

// Each resource retains its original error and has independent request generations.
function useRoleResource<T>(devId: string, load: () => Promise<T>, initial: T, enabled: boolean) {
  const [data, setData] = useState(initial);
  const [loading, setLoading] = useState(enabled);
  const [failed, setFailed] = useState(false);
  const [error, setError] = useState<unknown>(null);
  const [initializedFor, setInitializedFor] = useState<string | null>(null);
  const version = useRef(0);

  const refresh = useCallback(async () => {
    if (!enabled) return;
    const request = ++version.current;
    setLoading(true);
    setFailed(false);
    setError(null);
    try {
      const next = await load();
      if (request === version.current) setData(next);
    } catch (reason) {
      if (request === version.current) {
        setFailed(true);
        setError(reason);
      }
    } finally {
      if (request === version.current) {
        setLoading(false);
        setInitializedFor(devId);
      }
    }
  }, [devId, enabled, load]);

  useEffect(() => {
    version.current += 1;
    setData(initial);
    setFailed(false);
    setError(null);
    setInitializedFor(null);
  }, [devId, initial]);

  useEffect(() => {
    if (enabled) refresh();
    else setLoading(false);
    return () => {
      version.current += 1;
    };
  }, [enabled, refresh]);

  const replace = useCallback(
    (next: T) => {
      version.current += 1;
      setData(next);
      setFailed(false);
      setError(null);
      setLoading(false);
      setInitializedFor(devId);
    },
    [devId]
  );

  return { data, loading, failed, error, initialized: initializedFor === devId, refresh, replace };
}

export default function usePanelRoles(devId: string, showRoles = false) {
  const bound = useRoleResource<PanelRole | null>(devId, loadBoundRole, null, true);
  // Initialize the current role first; fixed single-role projects have no selector lists.
  const loadLists = showRoles && bound.initialized && bound.data?.bindRoleType !== 2;
  const recommended = useRoleResource(devId, loadRecommendedRoles, emptyRoles, loadLists);
  const custom = useRoleResource(devId, loadCustomRoles, emptyRoles, loadLists);
  const refresh = useCallback(
    () => Promise.all([bound.refresh(), recommended.refresh(), custom.refresh()]),
    [bound.refresh, recommended.refresh, custom.refresh]
  );
  return { bound, recommended, custom, refresh };
}
