type ErrorDetails = { code?: string; message?: string };

const errorObject = (value: unknown): Record<string, unknown> | undefined => {
  if (typeof value === 'string') {
    try {
      return errorObject(JSON.parse(value));
    } catch {
      return { message: value };
    }
  }
  if (value && typeof value === 'object' && !Array.isArray(value)) {
    return value as Record<string, unknown>;
  }
  return undefined;
};

const nonemptyText = (value: unknown): string | undefined =>
  typeof value === 'string' && value.trim() ? value.trim() : undefined;

// Highway may nest the useful service failure under innerError. Keep the SDK
// error intact; only select a short code/message for the existing failure UI.
export const getPanelErrorDetails = (error: unknown): ErrorDetails => {
  const visited = new Set<unknown>();
  const read = (value: unknown, depth: number): ErrorDetails => {
    if (depth > 4 || visited.has(value)) return {};
    visited.add(value);
    const detail = errorObject(value);
    if (!detail) return {};
    const nested = read(detail.innerError ?? detail.cause, depth + 1);
    const codeValue = detail.errorCode ?? detail.code ?? detail.errCode;
    return {
      code:
        nested.code ??
        (typeof codeValue === 'number' ? String(codeValue) : nonemptyText(codeValue)),
      message:
        nested.message ??
        nonemptyText(detail.errorMsg) ??
        nonemptyText(detail.message) ??
        nonemptyText(detail.errMsg),
    };
  };
  return read(error, 0);
};

export const getPanelErrorMessage = (error: unknown, fallback: string): string => {
  const { code, message } = getPanelErrorDetails(error);
  const clean = (message || fallback)
    .replace(/\bsk-[A-Za-z0-9._-]+/g, '[redacted]')
    .replace(/\bBearer\s+[A-Za-z0-9._-]+/gi, 'Bearer [redacted]')
    .replace(/[\r\n]+/g, ' ')
    .slice(0, 160);
  return code && !clean.includes(code) ? `[${code.slice(0, 64)}] ${clean}` : clean;
};
