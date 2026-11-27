export type PriceFormat = { precision: number; minMove: number };
type Entry = PriceFormat & { authoritative: boolean };
const formats = new Map<string, Entry>();
const listeners = new Set<(symbol: string) => void>();
function baseline(symbol: string): number {
  // Mainland listed funds/ETFs use a 0.001 price step, including values such
  // as 1.230 whose third decimal cannot be inferred from a JSON number alone.
  return /^(SH5|SZ1[568]|SH900|SH1|SZ1[0123479])/.test(symbol) ? 3 : 2;
}
function numeric(value: unknown): number | undefined {
  if (typeof value !== 'number' && typeof value !== 'string' || typeof value === 'string' && !value.trim()) return undefined;
  const number = Number(value); return Number.isFinite(number) ? number : undefined;
}
function decimals(value: number, minimum = 0): number {
  const tolerance = Math.max(1, Math.abs(value)) * 1e-12;
  for (let digits = minimum; digits <= 8; digits++) if (Math.abs(value - Number(value.toFixed(digits))) <= tolerance) return digits;
  return 8;
}
export function getPriceFormat(symbol: string): PriceFormat {
  const format = formats.get(symbol);
  const precision = format?.precision ?? baseline(symbol);
  return { precision, minMove: format?.minMove ?? 10 ** -precision };
}
export function observePrices(symbol: string, values: Iterable<unknown>, metadata?: { price_tick?: number; price_precision?: number }): PriceFormat {
  const prior = formats.get(symbol);
  const previous = getPriceFormat(symbol);
  let precision = previous.precision, authoritative = prior?.authoritative || false, minMove = previous.minMove;
  if (metadata?.price_tick != null && Number.isFinite(metadata.price_tick) && metadata.price_tick >= 1e-8 && metadata.price_tick <= 1e6) {
    minMove = metadata.price_tick; precision = decimals(minMove); authoritative = true;
  } else if (metadata?.price_precision != null && Number.isInteger(metadata.price_precision) && metadata.price_precision >= 0 && metadata.price_precision <= 8) {
    precision = metadata.price_precision; minMove = 10 ** -precision; authoritative = true;
  } else if (!authoritative) {
    for (const value of values) { const number = numeric(value); if (number != null && number > 0) precision = Math.max(precision, decimals(number, precision)); }
    minMove = 10 ** -precision;
  }
  formats.set(symbol, { precision, minMove, authoritative });
  if (precision !== previous.precision || minMove !== previous.minMove) for (const notify of listeners) notify(symbol);
  return { precision, minMove };
}
export function observeQuotePrices(quote: {
  symbol: string; price?: unknown; open_price?: number; high_price?: number; low_price?: number; close_price?: number;
  upper_limit?: number; lower_limit?: number; bids?: [number | null, number | null][]; asks?: [number | null, number | null][];
  price_tick?: number; price_precision?: number;
}) {
  return observePrices(quote.symbol, [quote.price, quote.open_price, quote.high_price, quote.low_price, quote.close_price, quote.upper_limit, quote.lower_limit,
    ...(quote.bids || []).map(level => level[0]), ...(quote.asks || []).map(level => level[0])], quote);
}
export function formatPrice(value: unknown, symbol: string, indicator = false): string {
  const number = numeric(value); if (number == null) return '—';
  const precision = getPriceFormat(symbol).precision;
  return number.toFixed(indicator ? Math.min(8, precision + 1) : decimals(number, precision));
}
export function subscribePriceFormat(notify: (symbol: string) => void): () => void {
  listeners.add(notify); return () => listeners.delete(notify);
}
