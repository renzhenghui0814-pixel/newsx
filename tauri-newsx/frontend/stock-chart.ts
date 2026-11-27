/** @license TradingView Lightweight Charts™
 * Copyright (с) 2025 TradingView, Inc. https://www.tradingview.com/
 */
import { invoke } from '@tauri-apps/api/core';
import { formatPrice, getPriceFormat, observePrices, subscribePriceFormat } from './price-format';
import {
  createChart, CandlestickSeries, HistogramSeries, LineSeries, AreaSeries, ColorType, CrosshairMode, LineStyle, TickMarkType,
  type Time, type UTCTimestamp, type LogicalRange, type LineData, type WhitespaceData, type HistogramData, type AreaData,
} from 'lightweight-charts';

type Period = 'time' | 'day' | 'week' | 'month';
type Point = { time: string; open: number; high: number; low: number; close: number; volume: number; amount: number | null; average: number | null };
type Data = { symbol: string; name: string; period: Period; date: string; previous_close: number | null; points: Point[]; source: string; adjustment: string };
const cache = new Map<string, Data>();
const selectedPeriods = new Map<string, Period>();
const inFlight = new Map<string, Promise<Data>>();
const minuteRequests = new Map<string, number>();
const minuteFailures = new Map<string, unknown>();
const recentSymbols = new Map<string, true>();
let memoryEpoch = 0;
function touchSymbol(symbol: string) {
  recentSymbols.delete(symbol); recentSymbols.set(symbol, true);
  while (recentSymbols.size > 5) {
    const oldest = recentSymbols.keys().next().value!;
    recentSymbols.delete(oldest); selectedPeriods.delete(oldest);
    for (const map of [cache, minuteRequests, minuteFailures]) {
      for (const key of map.keys()) if (key.split(':')[1] === oldest) map.delete(key);
    }
  }
}
export function releaseStockChartMemory() {
  memoryEpoch++; cache.clear(); selectedPeriods.clear(); minuteRequests.clear(); minuteFailures.clear(); recentSymbols.clear();
  inFlight.clear();
}
function dataKey(source: string, symbol: string, period: Period) { return source + ':' + symbol + ':' + period; }
function requestData(symbol: string, period: Period, source: string, force = false): Promise<Data> {
  const tradingDate = chinaDate(), key = dataKey(source, symbol, period);
  const pending = inFlight.get(key);
  if (pending) return pending;
  if (period === 'time') {
    if (!force && Date.now() - (minuteRequests.get(key) || 0) < 60_000) return Promise.reject(minuteFailures.get(key) || new Error('等待下一分钟分时更新'));
    minuteRequests.set(key, Date.now());
  }
  const epoch = memoryEpoch;
  const task = invoke<Data>('stock_chart', { symbol, period, force, tradingDate }).then(result => {
    if (period === 'time' && result.date !== chinaDate()) throw new Error('当日分时尚未发布，拒绝展示过期数据');
    if (epoch !== memoryEpoch || !recentSymbols.has(symbol)) return result;
    const prior = cache.get(key);
    if (period === 'time' && prior?.date === result.date && prior.source === result.source) {
      // A partial snapshot must not erase minutes already received. Incoming
      // rows replace matching minutes so current bars and corrections stay live.
      const points = new Map(prior.points.map(point => [point.time, point]));
      for (const point of result.points) points.set(point.time, point);
      result = { ...result, points: [...points.values()].sort((left, right) => left.time.localeCompare(right.time)) };
    }
    // The backend owns raw histories; retain only the last rendered K period
    // per security in the frontend, alongside its small intraday data.
    if (period !== 'time') {
      for (const old of cache.keys()) if (old !== key && old.split(':')[1] === symbol && !old.endsWith(':time')) cache.delete(old);
    }
    cache.set(key, result);
    minuteFailures.delete(key);
    return result;
  }).catch(reason => {
    if (period === 'time' && epoch === memoryEpoch && recentSymbols.has(symbol)) minuteFailures.set(key, reason);
    throw reason;
  }).finally(() => { if (inFlight.get(key) === task) inFlight.delete(key); });
  inFlight.set(key, task);
  return task;
}
const periods: [Period, string][] = [['time', '分时'], ['day', '日K'], ['week', '周K'], ['month', '月K']];
const amount = (value: number) => value >= 1e8 ? (value / 1e8).toFixed(2) + '亿' : value >= 1e4 ? (value / 1e4).toFixed(2) + '万' : Math.round(value).toLocaleString('zh-CN');
const date = (value: string) => value.length === 8 ? value.slice(0, 4) + '/' + value.slice(4, 6) + '/' + value.slice(6) : value;
const clock = (value: string) => value.length === 4 ? value.slice(0, 2) + ':' + value.slice(2) : date(value);
function el<K extends keyof HTMLElementTagNameMap>(tag: K, cls = '', text = '') {
  const node = document.createElement(tag); node.className = cls; node.textContent = text; return node;
}
function timeKey(time: Time): string {
  return typeof time === 'object' ? time.year + '-' + String(time.month).padStart(2, '0') + '-' + String(time.day).padStart(2, '0') : String(time);
}
function chartTime(data: Data, time: string): Time {
  if (data.period !== 'time') return time.slice(0, 4) + '-' + time.slice(4, 6) + '-' + time.slice(6);
  return (Date.UTC(Number(data.date.slice(0, 4)), Number(data.date.slice(4, 6)) - 1, Number(data.date.slice(6)), Number(time.slice(0, 2)) - 8, Number(time.slice(2))) / 1000) as UTCTimestamp;
}
const shanghaiClock = new Intl.DateTimeFormat('zh-CN', { timeZone: 'Asia/Shanghai', hour: '2-digit', minute: '2-digit', hour12: false });
function axisTime(time: Time, kind?: TickMarkType): string {
  if (typeof time === 'number') return shanghaiClock.format(new Date(time * 1000));
  const day = timeKey(time);
  if (kind === TickMarkType.Year) return day.slice(0, 4);
  if (kind === TickMarkType.Month) return day.slice(0, 7).replace('-', '/');
  return day.slice(5).replace('-', '/');
}

function chinaDate(): string {
  const fields = new Intl.DateTimeFormat('en-US', { timeZone: 'Asia/Shanghai', year: 'numeric', month: '2-digit', day: '2-digit' }).formatToParts(new Date());
  return ['year', 'month', 'day'].map(type => fields.find(field => field.type === type)!.value).join('');
}
function fade(color: string, alpha: number): string {
  const hex = color.match(/^#([\da-f]{6})$/i);
  if (hex) { const n = parseInt(hex[1], 16); return 'rgba(' + [n >> 16, n >> 8 & 255, n & 255, alpha].join(',') + ')'; }
  const rgb = color.match(/[\d.]+/g);
  return rgb && rgb.length >= 3 ? 'rgba(' + [...rgb.slice(0, 3), String(alpha)].join(',') + ')' : color;
}
const sessionLabels = [['0930', '09:30'], ['1000', '10:00'], ['1030', '10:30'], ['1100', '11:00'], ['1130', '11:30'], ['1330', '13:30'], ['1400', '14:00'], ['1430', '14:30'], ['1500', '15:00']];

export function mountStockChart(symbol: string, active: () => boolean, source: () => string) {
  touchSymbol(symbol);
  const element = el('section', 'stock-chart'); element.setAttribute('aria-label', '分时与K线');
  const toolbar = el('div', 'chart-toolbar');
  const tabs = el('div', 'chart-periods'); tabs.setAttribute('role', 'group'); tabs.setAttribute('aria-label', '图表周期');
  const phase = el('span', 'chart-phase'); phase.setAttribute('role', 'status');
  toolbar.append(tabs);
  const tooltip = el('div', 'chart-tooltip'); tooltip.hidden = true; tooltip.setAttribute('role', 'tooltip');
  const viewport = el('div', 'chart-viewport');
  const sessionAxis = el('div', 'chart-session-axis'); sessionAxis.hidden = true; sessionAxis.setAttribute('aria-hidden', 'true');
  const sessionTicks = sessionLabels.map(([, label]) => { const tick = el('span', '', label); if (label === '11:30') tick.append(el('br'), document.createTextNode('13:00')); sessionAxis.append(tick); return tick; });
  element.dataset.chartPeriod = selectedPeriods.get(symbol) || 'time';
  const host = el('div', 'chart-plot'); host.tabIndex = 0; host.setAttribute('role', 'img'); host.setAttribute('aria-label', '行情图表，左右方向键查看，增减键缩放');
  const initial = el('div', 'chart-initial');
  const priceGrid = el('div', 'chart-price-grid'); priceGrid.hidden = true; priceGrid.setAttribute('aria-hidden', 'true');
  const priceTicks = Array.from({ length: 5 }, () => { const row = el('div', 'chart-price-row'); const label = el('span'); row.append(label); priceGrid.append(row); return { row, label }; });
  const middayLine = el('div', 'chart-midday-line'); middayLine.hidden = true; middayLine.setAttribute('aria-hidden', 'true');
  viewport.append(host, priceGrid, middayLine, initial, tooltip, sessionAxis);
  const error = el('span', 'chart-error'); error.setAttribute('role', 'status');
  const status = el('div', 'quote-load-status'); status.setAttribute('aria-live', 'polite');
  status.append(phase, error);
  element.append(toolbar, viewport);
  let stopped = false, bootstrapFrame = 0;
  let runtime: { refresh: () => void; dispose: () => void } | undefined;
  function bootstrap() {
    if (stopped) return;
    const width = host.clientWidth, height = host.clientHeight;
    if (!host.isConnected || width <= 0 || height <= 0) {
      bootstrapFrame = requestAnimationFrame(bootstrap);
      return;
    }
    try { runtime = initialize(width, height); } catch (reason) {
      error.textContent = '初始化失败'; error.title = String(reason);
      console.error(reason);
    }
  }
  bootstrapFrame = requestAnimationFrame(bootstrap);
  return { element, toolbar, status, viewport, refresh: () => runtime?.refresh(), dispose: () => {
    stopped = true; cancelAnimationFrame(bootstrapFrame); runtime?.dispose();
  } };

  function initialize(initialWidth: number, initialHeight: number) {
    let requested: Period = selectedPeriods.get(symbol) || 'time', shown: Data | undefined, disposed = false, request = 0, pending = false;
    let commitVersion = 0, hovered: string | undefined, shownSource = '';
    const ranges = new Map<Period, LogicalRange>();
    let lookup = new Map<string, Point>();
    const buttons = new Map<Period, HTMLButtonElement>();
    const price = (value: number, indicator = false) => formatPrice(value, symbol, indicator);
    const chart = createChart(host, {
      autoSize: false, width: initialWidth, height: initialHeight,
      layout: { background: { type: ColorType.Solid, color: 'transparent' }, fontFamily: '"Segoe UI", "Microsoft YaHei UI", sans-serif', fontSize: 11, attributionLogo: false,
        panes: { enableResize: false, separatorColor: 'transparent', separatorHoverColor: 'transparent' } },
      grid: { vertLines: { visible: false }, horzLines: { visible: false } },
      rightPriceScale: { visible: false, borderVisible: false, scaleMargins: { top: .08, bottom: .08 } },
      leftPriceScale: { visible: false },
      timeScale: { borderVisible: false, timeVisible: true, secondsVisible: false, rightOffset: 2, minBarSpacing: 1, tickMarkFormatter: axisTime },
      crosshair: { mode: CrosshairMode.Normal, vertLine: { style: LineStyle.Dashed }, horzLine: { style: LineStyle.Dashed, labelVisible: false } },
      localization: { locale: 'zh-CN', timeFormatter: (time: Time) => typeof time === 'number' ? shanghaiClock.format(new Date(time * 1000)) : timeKey(time).replaceAll('-', '/') },
      handleScroll: { mouseWheel: false, pressedMouseMove: true, horzTouchDrag: true, vertTouchDrag: false },
      handleScale: { mouseWheel: false, pinch: true, axisPressedMouseMove: { time: true, price: false } },
    });
    const prices = chart.addSeries(AreaSeries, { lineWidth: 1, priceLineVisible: false, lastValueVisible: false, crosshairMarkerRadius: 2, autoscaleInfoProvider: fixedPriceScale });
    const candles = chart.addSeries(CandlestickSeries, { visible: false, priceLineVisible: false, lastValueVisible: false, autoscaleInfoProvider: fixedPriceScale });
    const movingAverages = [5, 10, 30].map(() => chart.addSeries(LineSeries, { visible: false, lineWidth: 1, priceLineVisible: false, lastValueVisible: false, crosshairMarkerVisible: false, autoscaleInfoProvider: fixedPriceScale }));
    const volume = chart.addSeries(HistogramSeries, { priceScaleId: 'volume', priceFormat: { type: 'volume' }, priceLineVisible: false, lastValueVisible: false }, 1);
    let maValues = new Map<string, (number | null)[]>();
    let pointer: { x: number; y: number } | undefined;
    function applyPricePrecision() {
      const format = { type: 'price' as const, ...getPriceFormat(symbol) };
      prices.applyOptions({ priceFormat: format }); candles.applyOptions({ priceFormat: format });
      movingAverages.forEach(series => series.applyOptions({ priceFormat: format }));
      if (shown) schedulePriceAxis();
      if (shown && hovered) describe(lookup.get(hovered), !tooltip.hidden);
    }
    const stopPrecision = subscribePriceFormat(code => { if (code === symbol && !disposed) applyPricePrecision(); });
    applyPricePrecision();
    chart.panes()[0].setStretchFactor(4);
    chart.panes()[1].setStretchFactor(1);
    volume.priceScale().applyOptions({ visible: false, scaleMargins: { top: .12, bottom: 0 } });
    function colors() {
      const style = getComputedStyle(document.documentElement);
      const get = (key: string) => style.getPropertyValue('--' + key).trim();
      return { background: get('canvas'), text: get('secondary'), grid: get('divider'), line: get('accent'), average: get('star'), maLong: get('chart-ma-long'), up: get('positive'), down: get('negative') };
    }
    function applyTheme() {
      if (disposed) return;
      const c = colors();
      chart.applyOptions({ layout: { background: { type: ColorType.Solid, color: c.background }, textColor: c.text, panes: { separatorColor: c.grid, separatorHoverColor: c.grid } },
        grid: { horzLines: { color: c.grid, style: LineStyle.Dotted } },
        crosshair: { vertLine: { color: c.text, labelBackgroundColor: c.grid }, horzLine: { color: c.text, labelBackgroundColor: c.grid } } });
      prices.applyOptions({ lineColor: c.up, topColor: fade(c.up, .55), bottomColor: fade(c.up, .08) });
      areaColor = c.up;
      movingAverages.forEach((series, i) => series.applyOptions({ color: [c.average, c.line, c.maLong][i] }));
      candles.applyOptions({ upColor: c.background, borderUpColor: c.up, wickUpColor: c.up, downColor: c.down, borderDownColor: c.down, wickDownColor: c.down });
      if (shown) { updateVolume(shown); if (shown.period === 'time') updateAreaColor(shown); schedulePriceAxis(); }
    }
    function volumePoint(data: Data, index: number, c = colors()): HistogramData<Time> {
      const point = data.points[index];
      return { time: chartTime(data, point.time), value: point.volume,
        color: (data.period === 'time' ? point.close >= (index ? data.points[index - 1].close : data.previous_close || point.close) : point.close >= point.open) ? c.up : c.down };
    }
    function updateVolume(data: Data) {
      const c = colors();
      volume.setData(data.points.map((_, index) => volumePoint(data, index, c)));
    }
    function positionTooltip() {
      const bounds = viewport.getBoundingClientRect();
      const box = tooltip.getBoundingClientRect();
      const cursor = pointer || { x: bounds.width * .6, y: 8 };
      let x = cursor.x + 14, y = cursor.y + 14;
      if (x + box.width > bounds.width - 5) x = cursor.x - box.width - 14;
      if (y + box.height > bounds.height - 5) y = cursor.y - box.height - 12;
      tooltip.style.left = Math.max(5, Math.min(x, bounds.width - box.width - 5)) + 'px';
      tooltip.style.top = Math.max(5, Math.min(y, bounds.height - box.height - 5)) + 'px';
    }
    function describe(point?: Point, show = false) {
      if (!shown || !point) { tooltip.hidden = true; return; }
      const title = shown.period === 'time' ? date(shown.date) + ' ' + clock(point.time) : date(point.time);
      const items: [string, string][] = shown.period === 'time'
        ? [['现价', price(point.close)], ['成交量', amount(point.volume)], ['成交额', point.amount !== null ? amount(point.amount) : '—']]
        : [['开盘', price(point.open)], ['最高', price(point.high)], ['最低', price(point.low)], ['收盘', price(point.close)], ['成交量', amount(point.volume)], ['成交额', point.amount !== null ? amount(point.amount) : '—']];
      if (shown.period !== 'time') {
        const values = maValues.get(timeKey(chartTime(shown, point.time))) || [];
        const unit = shown.period === 'day' ? '日' : shown.period === 'week' ? '周' : '月';
        [5, 10, 30].forEach((length, i) => items.push(['MA' + length + '（' + length + unit + '）', values[i] != null ? price(values[i]!, true) : '—']));
      }
      const grid = el('div', 'chart-tooltip-grid');
      items.forEach(([label, value], i) => {
        const name = el('span', '', label), number = el('b', '', value);
        if (shown!.period !== 'time' && i >= 6) name.className = 'ma-key ma-key-' + i;
        grid.append(name, number);
      });
      tooltip.replaceChildren(el('strong', 'chart-tooltip-title', title), grid);
      tooltip.title = shown.source + (shown.adjustment ? ' · ' + shown.adjustment : '');
      host.setAttribute('aria-label', shown.name + '，' + periods.find(([key]) => key === shown!.period)![1] + '，' + title + '。' + items.map(([label, value]) => label + ' ' + value).join('；') + '。左右方向键查看数据，增减键缩放。');
      tooltip.hidden = !show;
      if (show) positionTooltip();
    }
    function updateMovingAverages(data: Data) {
      maValues = new Map();
      movingAverages.forEach((series, index) => {
        const length = [5, 10, 30][index];
        if (data.period === 'time') { series.setData([]); series.applyOptions({ visible: false }); return; }
        let sum = 0;
        const values = data.points.map((point, i): LineData<Time> | WhitespaceData<Time> => {
          sum += point.close;
          if (i >= length) sum -= data.points[i - length].close;
          const time = chartTime(data, point.time), key = timeKey(time);
          const average = i >= length - 1 ? sum / length : null;
          const row = maValues.get(key) || [null, null, null]; row[index] = average; maValues.set(key, row);
          return average !== null ? { time, value: average } : { time };
        });
        series.setData(values); series.applyOptions({ visible: true });
      });
    }
    let sessionSlotCount = 242;
    let areaColor = '';
    function updateAreaColor(data: Data) {
      const c = colors(), baseline = data.previous_close || data.points[0]?.close || 0;
      const lineColor = (data.points[data.points.length - 1]?.close || baseline) >= baseline ? c.up : c.down;
      if (lineColor !== areaColor) {
        areaColor = lineColor;
        prices.applyOptions({ lineColor, topColor: fade(lineColor, .55), bottomColor: fade(lineColor, .08) });
      }
    }
    function updateArea(data: Data) {
      updateAreaColor(data);
      const slots = new Map<number, Point | undefined>();
      for (const [start, end] of [[570, 690], [780, 900]]) for (let value = start; value <= end; value++) {
        const text = String(Math.floor(value / 60)).padStart(2, '0') + String(value % 60).padStart(2, '0');
        slots.set(chartTime(data, text) as number, undefined);
      }
      for (const point of data.points) slots.set(chartTime(data, point.time) as number, point);
      const entries: (AreaData<Time> | WhitespaceData<Time>)[] = [...slots].sort(([left], [right]) => left - right).map(([time, point]) => {
        if (!point) return { time: time as UTCTimestamp };
        return { time: time as UTCTimestamp, value: point.close };
      });
      sessionSlotCount = entries.length;
      prices.setData(entries);
    }
    function appendIntraday(data: Data, prior: Data) {
      const c = colors();
      const oldPrices = new Map(prior.points.map(point => [point.time, point.close]));
      const oldVolumes = new Map(prior.points.map((point, index) => [point.time, volumePoint(prior, index, c)]));
      const lastVolumeTime = prior.points[prior.points.length - 1]?.time;
      updateAreaColor(data);
      data.points.forEach((point, index) => {
        if (oldPrices.get(point.time) !== point.close) {
          // All session slots already exist, including future whitespace up to
          // 15:00. Fill only this slot without replacing the full area dataset.
          prices.update({ time: chartTime(data, point.time), value: point.close }, true);
        }
        const next = volumePoint(data, index, c), old = oldVolumes.get(point.time);
        if (!old || old.value !== next.value || old.color !== next.color) {
          volume.update(next, lastVolumeTime !== undefined && point.time < lastVolumeTime);
        }
      });
      if (data.previous_close !== prior.previous_close) prices.applyOptions({ autoscaleInfoProvider: fixedPriceScale });
    }
    // Whitespace reserves the full trading day. fitContent anchors to the last
    // real bar, so explicitly include future slots and allow positive offsets.
    function fitSession() {
      if (shown?.period !== 'time') return;
      const current = chart.timeScale().getVisibleLogicalRange();
      const target = { from: -1, to: sessionSlotCount - 1 };
      if (!current || Math.abs(current.from - target.from) > .01 || Math.abs(current.to - target.to) > .01) {
        chart.timeScale().setVisibleLogicalRange(target);
      }
    }
    function priceBounds() {
      if (!shown?.points.length) return { minValue: 0, maxValue: 1 };
      const step = getPriceFormat(symbol).minMove;
      if (shown.period === 'time') {
        const previous = shown.previous_close || shown.points[0].close;
        let high = previous, low = previous;
        for (const point of shown.points) { high = Math.max(high, point.close); low = Math.min(low, point.close); }
        const distance = Math.max(high * 1.01 - previous, previous - low * .99, step * 2);
        return { minValue: previous - distance, maxValue: previous + distance };
      }
      const range = chart.timeScale().getVisibleLogicalRange();
      const first = Math.max(0, Math.floor(range?.from ?? 0));
      const last = Math.min(shown.points.length - 1, Math.ceil(range?.to ?? shown.points.length - 1));
      let low = Infinity, high = -Infinity;
      for (let i = first; i <= last; i++) {
        const point = shown.points[i]; low = Math.min(low, point.low); high = Math.max(high, point.high);
        for (const value of maValues.get(timeKey(chartTime(shown, point.time))) || []) {
          if (value !== null) { low = Math.min(low, value); high = Math.max(high, value); }
        }
      }
      if (!Number.isFinite(low)) { const point = shown.points[Math.min(first, shown.points.length - 1)]; low = point.low; high = point.high; }
      const padding = Math.max((high - low) * .03, step * 2);
      return { minValue: low - padding, maxValue: high + padding };
    }
    function fixedPriceScale() { return { priceRange: priceBounds(), margins: { above: 0, below: 0 } }; }
    let priceAxisFrame = 0, axisWidth = 72;
    function updatePriceAxis() {
        if (disposed || !shown) return;
        const bounds = priceBounds(), height = chart.panes()[0].getHeight();
        priceTicks.forEach(({ row, label }, index) => {
          const value = bounds.maxValue - (bounds.maxValue - bounds.minValue) * index / 4;
          label.textContent = value.toFixed(getPriceFormat(symbol).precision);
          row.style.top = ((height - 1) * (.08 + index * .21)) + 'px';
          row.classList.toggle('is-previous-close', shown!.period === 'time' && index === 2);
        });
        const width = Math.max(72, Math.ceil(Math.max(...priceTicks.map(({ label }) => label.textContent!.length)) * 6.8 + 12));
        if (width !== axisWidth) { axisWidth = width; viewport.style.setProperty('--chart-axis-width', width + 'px'); syncSize(); }
        priceGrid.hidden = false;
    }
    function schedulePriceAxis() {
      if (!priceAxisFrame) priceAxisFrame = requestAnimationFrame(() => { priceAxisFrame = 0; updatePriceAxis(); });
    }
    let axisFrame = 0;
    function scheduleSessionAxis() {
      schedulePriceAxis();
      if (!axisFrame) axisFrame = requestAnimationFrame(() => {
        axisFrame = 0;
        if (disposed || shown?.period !== 'time') return;
        fitSession();
        // The hidden native time-axis widget reports zero width. Price scales
        // remain visible, so derive the plot width from the actual container.
        const width = Math.max(0, host.clientWidth - chart.priceScale('right').width() - chart.priceScale('left').width());
        if (!width) return;
        sessionTicks.forEach((tick, index) => {
          let x: number | null = chart.timeScale().timeToCoordinate(chartTime(shown!, sessionLabels[index][0]));
          if (index === 4) { const other = chart.timeScale().timeToCoordinate(chartTime(shown!, '1300')); if (x !== null && other !== null) x = (x + other) / 2; }
          const position = x ?? index / (sessionLabels.length - 1) * width;
          const left = Math.max(0, Math.min(position, width));
          tick.style.left = left + 'px';
          if (index === 4) { middayLine.style.left = left + 'px'; middayLine.hidden = false; }
        });
        sessionAxis.hidden = false;
      });
    }
    chart.timeScale().subscribeSizeChange(scheduleSessionAxis);
    chart.timeScale().subscribeVisibleLogicalRangeChange(scheduleSessionAxis);
    function commit(data: Data) {
      if (disposed) return;
      observePrices(symbol, data.points.flatMap(point => [point.open, point.high, point.low, point.close]));
      const prior = shown;
      const range = chart.timeScale().getVisibleLogicalRange();
      if (prior && range) ranges.set(prior.period, range);
      const sameView = prior?.period === data.period && prior.date === data.date;
      const incremental = sameView && data.period === 'time' && prior.source === data.source && shownSource === source();
      shown = data; hovered = sameView ? hovered : undefined;
      shownSource = source();
      lookup = new Map(data.points.map(point => [timeKey(chartTime(data, point.time)), point]));
      if (incremental) {
        appendIntraday(data, prior);
        schedulePriceAxis();
        describe(hovered ? lookup.get(hovered) : data.points[data.points.length - 1], Boolean(hovered && pointer));
        return;
      }
      element.dataset.chartPeriod = data.period;
      if (data.period !== 'time') { sessionAxis.hidden = true; middayLine.hidden = true; }
      syncSize();
      if (data.period === 'time') { candles.setData([]); updateArea(data); }
      else {
        prices.setData([]);
        candles.setData(data.points.map(point => ({ time: chartTime(data, point.time), open: point.open, high: point.high, low: point.low, close: point.close })));
      }
      prices.applyOptions({ visible: data.period === 'time' }); candles.applyOptions({ visible: data.period !== 'time' });
      updateMovingAverages(data);
      updateVolume(data);
      const intraday = data.period === 'time';
      chart.applyOptions({ timeScale: { visible: !intraday, timeVisible: false, fixLeftEdge: false, fixRightEdge: false, minBarSpacing: .01, rightOffset: intraday ? 0 : 2 },
        handleScroll: intraday ? false : { mouseWheel: false, pressedMouseMove: true, horzTouchDrag: true, vertTouchDrag: false },
        handleScale: intraday ? false : { mouseWheel: true, pinch: true, axisPressedMouseMove: { time: true, price: false } } });
      if (intraday) fitSession();
      else if (sameView && range) chart.timeScale().setVisibleLogicalRange(range);
      else if (ranges.has(data.period)) chart.timeScale().setVisibleLogicalRange(ranges.get(data.period)!);
      else chart.timeScale().setVisibleLogicalRange({ from: Math.max(-.5, data.points.length - 65.5), to: data.points.length + 1.5 });
      scheduleSessionAxis();
      updatePriceAxis();
      initial.hidden = true;
      describe(hovered ? lookup.get(hovered) : data.points[data.points.length - 1], Boolean(hovered && pointer));
    }
    function enqueue(data: Data, id: number) {
      const version = ++commitVersion;
      // Commit before the next frame so Lightweight Charts can draw in that
      // same frame. An outer RAF would expose new axes over the old canvas.
      queueMicrotask(() => { if (!disposed && id === request && version === commitVersion) commit(data); });
    }
    function markPending() {
      element.setAttribute('aria-busy', String(pending));
      for (const [key, button] of buttons) {
        button.setAttribute('aria-pressed', String(key === requested));
        button.toggleAttribute('data-pending', pending && key === requested);
      }
      phase.textContent = pending ? (shown && shown.period !== requested ? '正在切换' : '正在加载') + periods.find(([key]) => key === requested)![1] + '…' : '';
    }
    async function load(force = false) {
      const id = ++request, period = requested;
      commitVersion++;
      const tradingDate = chinaDate();
      const selectedSource = source();
      touchSymbol(symbol);
      const cacheKey = dataKey(selectedSource, symbol, period);
      let cached = cache.get(cacheKey);
      if (period === 'time' && cached?.date !== tradingDate) cached = undefined;
      if (period === 'time' && shown?.period === 'time' && shown.date !== tradingDate) {
        shown = undefined; lookup.clear(); prices.setData([]); volume.setData([]); tooltip.hidden = true; initial.hidden = false;
      }
      error.textContent = ''; pending = true; markPending();
      if (cached && (!force || shown?.period !== period || !shown) && shown !== cached) enqueue(cached, id);
      if (cached && !force) { pending = false; markPending(); return; }

      try {
        const result = await requestData(symbol, period, selectedSource, force);
        if (disposed || id !== request) return;
        enqueue(result, id);
      } catch (reason) {
        if (disposed || id !== request) return;

        error.textContent = shown ? '暂未更新' : '加载失败'; error.title = String(reason);
        requested = cached?.period || shown?.period || period;
        selectedPeriods.set(symbol, requested);
      } finally {
        if (!disposed && id === request) { pending = false; markPending(); }
      }
    }
    for (const [period, text] of periods) {
      const button = el('button', '', text); button.type = 'button'; button.title = text; button.setAttribute('aria-label', text + '图表');
      button.addEventListener('click', () => { if (requested === period && !error.textContent) return; requested = period; selectedPeriods.set(symbol, period); void load(); });
      buttons.set(period, button); tabs.append(button);
    }
    chart.subscribeCrosshairMove(event => {
      if (!shown) return;
      hovered = event.time !== undefined ? timeKey(event.time) : undefined;
      describe(hovered ? lookup.get(hovered) : undefined, Boolean(hovered));
    });
    viewport.addEventListener('pointermove', event => {
      const rect = viewport.getBoundingClientRect(); pointer = { x: event.clientX - rect.left, y: event.clientY - rect.top };
      if (!tooltip.hidden) positionTooltip();
    }, { capture: true });
    viewport.addEventListener('pointerleave', () => { pointer = undefined; hovered = undefined; tooltip.hidden = true; });
    host.addEventListener('blur', () => { tooltip.hidden = true; });
    host.addEventListener('keydown', event => {
      if (!shown) return;
      const points = shown.points;
      let index = hovered ? points.findIndex(point => timeKey(chartTime(shown!, point.time)) === hovered) : points.length - 1;
      if (index < 0) index = points.length - 1;
      if (event.key === 'ArrowLeft') index = Math.max(0, index - 1);
      else if (event.key === 'ArrowRight') index = Math.min(points.length - 1, index + 1);
      else if (event.key === 'Home') index = 0;
      else if (event.key === 'End') index = points.length - 1;
      else if (event.key === '+' || event.key === '=' || event.key === '-') {
        if (shown.period === 'time') return;
        const range = chart.timeScale().getVisibleLogicalRange();
        if (range) { const size = Math.max(10, (range.to - range.from) * (event.key === '-' ? 1.25 : .8)); chart.timeScale().setVisibleLogicalRange({ from: range.to - size, to: range.to }); }
        event.preventDefault(); return;
      } else return;
      event.preventDefault();
      hovered = timeKey(chartTime(shown, points[index].time));
      chart.setCrosshairPosition(points[index].close, chartTime(shown, points[index].time), shown.period === 'time' ? prices : candles);
      describe(points[index], true);
    });
    let measuredWidth = initialWidth, measuredHeight = initialHeight, sizeFrame = 0;
    function syncSize() {
      sizeFrame = 0;
      if (disposed || !host.isConnected) return;
      const width = Math.round(host.clientWidth), height = Math.round(host.clientHeight);
      if (width <= 0 || height <= 0) return;
      if (width !== measuredWidth || height !== measuredHeight) {
        measuredWidth = width; measuredHeight = height;
        chart.resize(width, height);
        scheduleSessionAxis();
      }
    }
    function scheduleSize() { if (!sizeFrame) sizeFrame = requestAnimationFrame(syncSize); }
    const resize = new ResizeObserver(scheduleSize); resize.observe(viewport);
    window.addEventListener('resize', scheduleSize);
    const theme = new MutationObserver(applyTheme);
    theme.observe(document.documentElement, { attributes: true, attributeFilter: ['style', 'data-theme'] });
    applyTheme();
    async function refreshIntraday() {
      if (disposed || !active() || document.hidden) return;
      const selectedSource = source(), key = dataKey(selectedSource, symbol, 'time');
      // The request clock is independent of the selected tab. Switching tabs
      // only consumes memory; timer updates must never replace a visible K line.
      if (Date.now() - (minuteRequests.get(key) || 0) < 60_000) return;
      try {
        const result = await requestData(symbol, 'time', selectedSource, true);
        if (disposed || selectedSource !== source() || requested !== 'time') return;
        error.textContent = ''; enqueue(result, request);
      } catch (reason) {
        if (disposed || selectedSource !== source() || requested !== 'time') return;
        error.textContent = shown?.period === 'time' ? '暂未更新' : '加载失败'; error.title = String(reason);
      }
    }
    const timer = window.setInterval(() => { void refreshIntraday(); }, 1000);
    if (active()) void load();
    // Also warm the minute cache when reopening directly on a remembered K tab.
    if (requested !== 'time' && active()) void refreshIntraday();
    return { refresh: () => { if (!pending) void load(true); }, dispose: () => {
      disposed = true; request++; clearInterval(timer); commitVersion++; cancelAnimationFrame(sizeFrame); cancelAnimationFrame(axisFrame); cancelAnimationFrame(priceAxisFrame);
      resize.disconnect(); window.removeEventListener('resize', scheduleSize); theme.disconnect(); stopPrecision(); chart.remove();
      shown = undefined; lookup.clear(); maValues.clear(); ranges.clear(); buttons.clear(); tooltip.replaceChildren();
    } };
  }
}
