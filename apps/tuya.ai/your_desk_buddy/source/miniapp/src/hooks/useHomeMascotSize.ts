import { useEffect, useRef, useState } from 'react';
import {
  createSelectorQuery,
  getSystemInfoSync,
  offWindowResize,
  onWindowResize,
  usePageEvent,
} from '@ray-js/ray';

type MascotSize = { width: string; height: string };

const FALLBACK_SIZE: MascotSize = { width: '142px', height: '120px' };
const MEASURE_DELAYS = [0, 80, 240];

function getMaximumWidth(): number {
  try {
    // references/ray/api/base.md: getSystemInfoSync.windowWidth.
    // references/ray/framework/css.md: the viewport width is 750rpx.
    const { windowWidth } = getSystemInfoSync();
    if (Number.isFinite(windowWidth) && windowWidth > 0) return (windowWidth * 420) / 750;
  } catch (error) {
    // CSS max-width/max-height also constrain the conservative fallback.
  }
  return 142;
}

/** Fit the 284:240 mascot inside the centered, non-shrinking flex stage. */
function useHomeMascotSize(layoutKey: string): MascotSize {
  const [size, setSize] = useState<MascotSize>(FALLBACK_SIZE);
  const refresh = useRef<(() => void) | null>(null);

  // references/ray/framework/page.md; @ray-js/types/lib/lifecycle.d.ts.
  usePageEvent('onReady', () => refresh.current?.());
  usePageEvent('onShow', () => refresh.current?.());

  useEffect(() => {
    let disposed = false;
    let generation = 0;
    let queryId = 0;
    let listening = false;
    let timers: ReturnType<typeof setTimeout>[] = [];

    const measure = () => {
      generation += 1;
      const currentGeneration = generation;
      timers.forEach(clearTimeout);

      // Three finite layout probes, including after a successful first result.
      timers = MEASURE_DELAYS.map(delay =>
        setTimeout(() => {
          if (disposed || generation !== currentGeneration) return;
          const currentQuery = ++queryId;
          try {
            // typings/tuya_miniapp__api-types/types/global.d.ts documents
            // createSelectorQuery/select/boundingClientRect/exec in native px.
            createSelectorQuery()
              .select('#homeMascotStage')
              .boundingClientRect(result => {
                if (disposed || generation !== currentGeneration || queryId !== currentQuery)
                  return;
                const stage = Array.isArray(result) ? result[0] : result;
                if (
                  !stage ||
                  !Number.isFinite(stage.width) ||
                  !Number.isFinite(stage.height) ||
                  stage.width <= 0 ||
                  stage.height <= 0
                ) {
                  return;
                }
                const scale = Math.min(
                  stage.width / 284,
                  stage.height / 240,
                  getMaximumWidth() / 284
                );
                const next = { width: `${284 * scale}px`, height: `${240 * scale}px` };
                setSize(previous =>
                  previous.width === next.width && previous.height === next.height ? previous : next
                );
              })
              .exec(() => undefined);
          } catch (error) {
            // Remaining scheduled probes may succeed; never retry recursively.
          }
        }, delay)
      );
    };

    refresh.current = measure;
    try {
      // Same native API type documentation: onWindowResize/offWindowResize.
      if (typeof onWindowResize === 'function' && typeof offWindowResize === 'function') {
        onWindowResize(measure);
        listening = true;
      }
    } catch (error) {
      // Page lifecycle and layoutKey still provide finite measurement triggers.
    }
    measure();

    return () => {
      disposed = true;
      generation += 1;
      timers.forEach(clearTimeout);
      if (refresh.current === measure) refresh.current = null;
      if (listening) {
        try {
          offWindowResize(measure);
        } catch (error) {
          // The disposed guard also protects callbacks queued by the native side.
        }
      }
    };
  }, [layoutKey]);

  return size;
}

export default useHomeMascotSize;
