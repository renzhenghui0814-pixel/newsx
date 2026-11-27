import themes from './themes.json';
import { formatPrice, observeQuotePrices, subscribePriceFormat } from './price-format';
import { mountStockChart } from './stock-chart';
import { mountSecuritySearch } from './security-search';
import { invoke } from '@tauri-apps/api/core';
import { listen } from '@tauri-apps/api/event';
import { getCurrentWindow } from '@tauri-apps/api/window';

type BoardName = 'stocks' | 'weibo' | 'cls';
type Mode = 'normal' | 'minimal' | 'hidden';
type Page = 'home' | BoardName | 'quote' | 'article' | 'articleWeb' | 'weiboDetail' | 'weiboLogin' | 'xiaohongshu' | 'posts';
type Time = string | number | null;
type Config = {
  theme: string; opacity: number; always_on_top: boolean; window_mode: Mode; minimal_card: BoardName;
  x: number; y: number; width: number; height: number; tora_front: string; chart_source: string;
  hot_refresh_minutes: number; headline_refresh_minutes: number;
  symbols: { symbol: string; followed: boolean }[];
};
type Level = [number | null, number | null];
type IndexBreadth = { symbol: string; up: number | null; flat: number | null; down: number | null; source: string; fetched_at: number; market_time: number | null };
const indexBreadths = new Map<string, IndexBreadth>();
const breadthAttempts = new Map<string, number>();
const breadthPending = new Set<string>();
const breadthErrors = new Map<string, string>();
type Quote = {
  symbol: string; name?: string; price_tick?: number; price_precision?: number; price?: string | number; change_percent?: string | number;
  turnover?: string | number; volume?: string | number; open_price?: number; high_price?: number;
  close_price?: number; low_price?: number; upper_limit?: number; lower_limit?: number; bids?: Level[]; asks?: Level[];
};
type Story = { title: string; url: string; rank?: number; tag?: string; hot?: string; brief?: string; published_at?: Time; source?: string; image?: string; reading_num?: number | string | null };
type Board = { platform: BoardName; items: Story[]; time: Time; origin?: string };
type Snapshot = {
  config: Config; stocks: Quote[]; tradingDay: string; marketTime: Time; marketStatus: string; boards: Board[];
};
type Market = Omit<Snapshot, 'config' | 'stocks' | 'boards'> & { reset: boolean; quotes: Quote[] };
type Article = { title?: string; source?: string; published_at?: Time; blocks: { type: string; text?: string; url?: string }[] };
type Post = {
  id: string; title: string; text: string; url: string; published_at: Time; avatar?: string; images?: string[];
  complete?: boolean; video_url?: string; video_poster?: string;
  links?: { url: string; label: string }[];
  reposts_count?: number; comments_count?: number; attitudes_count?: number;
};
type Comment = { id: string; author: string; text: string; published_at: Time };
type Site = { site: 'weibo' | 'xiaohongshu' | 'cls'; url: string };

const content = document.querySelector<HTMLElement>('#content')!;
const shell = document.querySelector<HTMLElement>('#shell')!;
const popup = document.querySelector<HTMLDialogElement>('#popup')!;
const windowHandle = getCurrentWindow();
const scrollbar = document.querySelector<HTMLElement>('#scrollbar')!;
const scrollThumb = scrollbar.firstElementChild as HTMLElement;
let scrollbarFrame = 0;
let scrollDrag: { pointer: number; y: number; offset: number; range: number } | undefined;
type WebsiteScroll = { top: number; height: number; total: number; hovered: boolean; sampledAt?: number };
let scrollThumbPosition: number | undefined;
let scrollThumbFrameTime = 0;
const reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)');
let websiteScroll: WebsiteScroll | undefined;
const quotes = new Map<string, Quote>();
const boards = new Map<BoardName, Board>();
const failures = new Map<BoardName, string>();
const stockNodes = new Map<string, HTMLElement>();
const boardNodes = new Map<BoardName, HTMLElement>();
const selected: Story = { title: '', url: '' };
const modes: readonly [Mode, string][] = [['normal', '常规模式'], ['minimal', '极简模式'], ['hidden', '隐藏模式']];
const cards: readonly BoardName[] = ['stocks', 'weibo', 'cls'];
const names = { stocks: '自选行情', weibo: '微博热搜', cls: '财联社头条' };
const statusNames: Record<string, string> = {
  idle: '未设置行情服务器', connecting: '正在连接行情前置', 'logging-in': '已连接，正在登录',
  disconnected: '行情连接断开，等待重连', subscribed: '实时行情已订阅',
  'subscription-failed': '订阅失败', 'login-failed': '登录失败', 'init-failed': '行情 SDK 初始化失败',
  'worker-exited': '行情进程已退出，按 Ctrl+R 重新连接',
};

let config: Config;
let page: Page = 'home';
let source: Page = 'home';
let symbol = '';
let marketTime: Time = null;
let marketStatus = 'idle';
let tradingDay = '';
let article: Article | undefined;
let articleError = '';
let website: Site | undefined;
let websiteError = '';
let websiteLoading = false;
let websiteRequest = 0;
let websiteTimer = 0;
let account: { loggedIn: boolean; name?: string } = { loggedIn: false };
let compact = false;
let asleep = false;
let renderEpoch = 0;
let resizeFrame = 0;
let marketFrame = 0;
let minimalDelay = 0;
let resizeDelay = 0;
let geometryDelay = 0;
let scrollbarDelay = 0;
let allowGeometry = false;
let postsPage = 0;
let postsLoading = false;
let postsMore = true;
let marketHead: HTMLElement | undefined;
let quoteDetail: HTMLElement | undefined;
let quoteSummaryNode: HTMLElement | undefined;
let stockChart: ReturnType<typeof mountStockChart> | undefined;
let stockFooter: HTMLElement | undefined;
const changedSymbols = new Set<string>();

function node<K extends keyof HTMLElementTagNameMap>(
  tag: K, css = '', text = '',
): HTMLElementTagNameMap[K] {
  const el = document.createElement(tag);
  if (css) el.className = css;
  if (text) el.textContent = text;
  return el;
}

function button(text: string, action: () => void, css = '', label = text): HTMLButtonElement {
  const el = node('button', css, text);
  el.type = 'button';
  el.title = label;
  el.setAttribute('aria-label', label);
  el.addEventListener('click', action);
  return el;
}

function icon(glyph: string, label: string, action: () => void) {
  return button(glyph, action, 'icon symbol', label);
}

function notice(text: string) { return node('p', 'notice', text); }
const control = (action: string, value: unknown = null) => invoke('control', { action, value });
let siteTransition = Promise.resolve();
function sendSite(action: string, args: object = {}) {
  if (action === 'bounds' || action === 'scroll') return invoke<void>('website', { action, ...args });
  const next = siteTransition.then(() => invoke<void>('website', { action, ...args }));
  siteTransition = next.catch(() => {});
  return next;
}
const requests = <T>(action: string, value = '', page?: number) => invoke<T>('fetch_news', { action, value, page });

function handle(error: unknown) {
  console.error(error);
  content.prepend(notice(String(error)));
}

function action<T>(promise: Promise<T>) { void promise.catch(handle); }

async function change(name: string, value: unknown = null) {
  const updated = await invoke<Config>('change', { action: name, value });
  // Geometry and other settings can finish while a live appearance change is pending.
  updated.theme = config.theme;
  updated.opacity = config.opacity;
  config = updated;
  applyConfig();
}

function applyConfig() {
  const theme = themes.find(item => item.id === config.theme) || themes[0];
  const el = document.documentElement;
  el.dataset.theme = theme.dark ? 'dark' : 'light';
  el.dataset.preset = theme.id;
  const tokens: Record<string, string> = {
    canvas: theme.canvas, card: theme.surface, input: theme.raised, selected: theme.raised,
    text: theme.fg, secondary: theme.secondary, divider: theme.border, accent: theme.accent, link: theme.link,
    'control-hover': theme.raised, hover: theme.accent + '1a', outline: theme.border,
    'tag-normal': theme.raised, 'scroll-thumb': theme.secondary, 'volume-track': theme.raised,
  };
  for (const [key, value] of Object.entries(tokens)) el.style.setProperty('--' + key, value);
  for (const item of popup.querySelectorAll<HTMLButtonElement>('[data-theme-id]')) {
    item.setAttribute('aria-pressed', String(item.dataset.themeId === theme.id));
  }
  document.querySelector<HTMLElement>('#mode .asset-icon')!.style.setProperty('--icon', 'url("./assets/mode-' + config.window_mode + '.svg")');
  document.querySelector('#theme .symbol')!.textContent = themes.find(item => item.id === config.theme)?.dark ? '\ue706' : '\ue708';
}

function time(value: Time | undefined, withDate = false): string {
  if (!value) return '';
  if (typeof value === 'string' && /^\d{8}-\d\d:\d\d/.test(value)) return value.slice(9, 17);
  if (typeof value === 'string' && !/^\d+$/.test(value)) {
    const date = new Date(value);
    if (!Number.isFinite(date.valueOf())) return value;
    value = date.valueOf() / 1000;
  }
  const date = new Date(Number(value) * 1000);
  if (!Number.isFinite(date.valueOf())) return '';
  return withDate ? date.toLocaleString('zh-CN', { hour12: false })
    : date.toLocaleTimeString('zh-CN', { hour12: false });
}

const price = (raw: unknown, code = symbol) => formatPrice(raw, code);
function quantity(raw: unknown): string {
  if (raw === '' || raw === undefined || raw === null) return '—';
  const number = Number(raw);
  if (!Number.isFinite(number)) return String(raw);
  return number >= 1e8 ? (number / 1e8).toFixed(2) + '亿'
    : number >= 1e4 ? (number / 1e4).toFixed(2) + '万' : Math.round(number).toString();
}
function changeText(quote: Quote): string {
  if (quote.change_percent === undefined || quote.change_percent === null || quote.change_percent === '') return '';
  const number = Number(quote.change_percent);
  return (number >= 0 ? '+' : '') + number.toFixed(2) + '%';
}
function tone(quote: Quote) { return changeText(quote) ? Number(quote.change_percent) < 0 ? 'down' : 'up' : ''; }
function marketClock() { return (tradingDay ? tradingDay.slice(4, 6) + '/' + tradingDay.slice(6, 8) + ' ' : '') + time(marketTime); }
function marketLabel() { return [statusNames[marketStatus] || marketStatus, time(marketTime)].filter(Boolean).join(' · '); }

function stockColumns(watched: boolean) {
  const col = node('div', 'columns' + (watched ? ' watched' : ''));
  for (const text of [...(watched ? ['关注'] : []), '名称 / 代码', '最新价 / 涨跌幅', '成交额']) col.append(node('span', '', text));
  return col;
}
function stockRow(code: string, watched: boolean, followed: boolean) {
  const row = node('div', 'stock' + (watched ? ' watched' : ''));
  if (watched) row.append(button(followed ? '★' : '☆', () => action(change('follow', code).then(() => render(true))),
    'star', followed ? '取消关注 ' + code : '关注 ' + code));
  const name = button('', () => openQuote(code), 'identity', '查看 ' + code);
  name.append(node('strong'), node('small', '', code));
  const priceCell = node('span', 'quote');
  priceCell.append(node('strong'), node('small'));
  row.append(name, priceCell, node('span', 'amount'));
  stockNodes.set(code, row);
  fillStock(code, row);
  return row;
}
function fillStock(code: string, row: HTMLElement) {
  const quote = quotes.get(code) ?? { symbol: code };
  const priceCell = row.querySelector<HTMLElement>('.quote')!;
  const amount = row.querySelector<HTMLElement>('.amount')!;
  row.querySelector('.identity strong')!.textContent = quote.name || code;
  priceCell.querySelector('strong')!.textContent = price(quote.price, code);
  priceCell.querySelector('small')!.textContent = changeText(quote);
  amount.textContent = quantity(quote.turnover);
  priceCell.className = 'quote ' + tone(quote);
  amount.className = 'amount ' + tone(quote);
}

function storyRow(board: 'weibo' | 'cls', item: Story, expanded = false) {
  if (board === 'cls' && expanded) return headlineCard(item);
  const row = button('', () => board === 'weibo' ? openHot(item) : openArticle(item), 'news-row', item.title);
  row.classList.add(board === 'weibo' ? 'hot-row' : 'headline-row');
  if (board === 'weibo') {
    const rank = item.rank || 0;
    row.dataset.rank = String(rank);
    row.append(node('span', 'rank', rank > 0 ? String(rank).padStart(2, '0') : ''));
  } else {
    row.append(node('time', 'headline-time', time(item.published_at).slice(0, 5)));
  }
  row.append(node('span', 'label', item.title));
  if (board === 'weibo') {
    const raw = String(item.hot || '').trim();
    const number = Number(raw);
    const hot = raw && Number.isFinite(number) ? number >= 1e8 ? (number / 1e8).toFixed(1) + '亿'
      : number >= 1e4 ? (number / 1e4).toFixed(1) + '万' : raw : raw;
    row.append(node('span', 'heat', hot));
    const tag = node('span', 'tag', item.tag?.trim() || '');
    if (!item.tag?.trim()) tag.classList.add('empty-tag');
    row.append(tag);
  }
  return row;
}
function headlineTime(value: Time | undefined) {
  if (!value) return '';
  const stamp = typeof value === 'string' && !/^\d+$/.test(value) ? Date.parse(value) : Number(value) * 1000;
  const date = new Date(stamp);
  if (!Number.isFinite(date.valueOf())) return time(value);
  const today = new Date();
  const yesterday = new Date(today);
  yesterday.setDate(today.getDate() - 1);
  const day = date.toDateString() === today.toDateString() ? '今天'
    : date.toDateString() === yesterday.toDateString() ? '昨天'
    : date.toLocaleDateString('zh-CN', { month: '2-digit', day: '2-digit' });
  return day + ' ' + time(value).slice(0, 5);
}
function headlineCard(item: Story) {
  const card = button('', () => openArticle(item), 'headline-card', item.title);
  const photo = image(item.image, '');
  if (photo instanceof HTMLImageElement) {
    const cover = node('span', 'headline-card-cover');
    photo.decoding = 'async';
    card.classList.add('has-cover');
    photo.addEventListener('error', () => { cover.remove(); card.classList.remove('has-cover'); }, { once: true });
    cover.append(photo);
    card.append(cover);
  }
  const body = node('span', 'headline-card-body');
  body.append(node('strong', 'headline-card-title', item.title));
  if (item.brief?.trim()) body.append(node('span', 'headline-card-brief', item.brief.trim()));
  const meta = node('span', 'headline-card-meta');
  if (item.reading_num !== undefined && item.reading_num !== null && item.reading_num !== '') {
    const count = Number(item.reading_num);
    if (Number.isFinite(count) && count >= 0) {
      const formatted = count >= 1e8 ? (count / 1e8).toFixed(1) + '亿'
        : count >= 1e4 ? (count / 1e4).toFixed(1) + '万' : Math.floor(count).toLocaleString('zh-CN');
      const reading = node('span', 'headline-card-reading', '阅读 ' + formatted);
      reading.title = '阅读 ' + Math.floor(count).toLocaleString('zh-CN');
      meta.append(reading);
    }
  }
  if (item.published_at) {
    const published = node('time', '', headlineTime(item.published_at));
    published.title = time(item.published_at, true);
    meta.append(published);
  }
  if (meta.childElementCount) body.append(meta);
  card.append(body);
  return card;
}

function rowsFor(kind: BoardName, limit?: number) {
  const slot = node('div');
  if (kind === 'stocks') {
    const watched = limit === undefined;
    const rows = watched ? config.symbols : config.symbols.filter(row => row.followed).slice(0, limit);
    slot.append(stockColumns(watched), ...rows.map(row => stockRow(row.symbol, watched, row.followed)));
    if (!rows.length) slot.append(node('div', 'empty', '暂无内容'));
  } else {
    const items = boards.get(kind)?.items ?? [];
    const expanded = kind === 'cls' && limit === undefined;
    if (expanded) slot.classList.add('headline-cards');
    slot.append(...items.slice(0, limit).map(row => storyRow(kind, row, expanded)));
    if (!items.length) slot.append(node('div', 'empty', failures.get(kind) || '暂无内容'));
  }
  return slot;
}
function card(kind: BoardName) {
  const root = node('section', 'card');
  const title = button('', () => { if (!compact) go(kind); }, 'card-title', names[kind]);
  if (compact) {
    title.addEventListener('pointerdown', event => { if (event.button === 0) action(control('drag')); });
    title.addEventListener('dblclick', () => go(kind));
  }
  const clock = node('time', '', kind === 'stocks' ? marketClock() : time(boards.get(kind)?.time));
  title.append(node('strong', '', names[kind]), clock, node('span', 'chevron', '›'));
  if (kind === 'stocks') marketHead = clock;
  root.append(title);
  if (compact) {
    const dots = node('nav', 'dotbar');
    dots.setAttribute('aria-label', '极简卡片切换');
    for (const key of cards) {
      const dot = button('', () => action(change('card', key).then(() => render())), '', names[key]);
      dot.setAttribute('aria-current', String(key === kind));
      dots.append(dot);
    }
    root.append(dots);
  }
  const rows = rowsFor(kind, 5);
  if (compact) rows.addEventListener('pointerenter', () => {
    window.clearTimeout(minimalDelay);
    minimalDelay = window.setTimeout(() => {
      if (!compact || !rows.matches(':hover') || popup.open) return;
      compact = false;
      render();
      action(panelHeight(config.height));
    }, 100);
  });
  root.append(node('hr', 'divider'), rows);
  if (kind !== 'stocks') boardNodes.set(kind, root);
  return root;
}

function heading(title: string, extra: HTMLButtonElement[] = []) {
  const row = node('header', 'page-title');
  row.append(icon('\ue72b', '返回', goBack), node('strong', '', title), ...extra);
  return row;
}
function external(url: string) { action(invoke('external', { url })); }
function footer(kind: BoardName) {
  const row = node('footer', 'footer');
  if (kind === 'stocks') {
    row.append(icon('\ue710', '添加自选', addDialog), icon('\ue774', '设置行情站点', frontDialog));
    stockFooter = node('div', 'muted', marketLabel());
    row.append(stockFooter);
  } else {
    row.append(icon('\ue713', '设置刷新频率', () => frequencyDialog(kind)));
    if (kind === 'weibo') {
      const login = button('', () => action(accountDialog()), 'icon', account.loggedIn ? '管理微博登录' : '登录新浪微博');
      login.append(imageAsset('weibo'));
      row.append(login);
    }
    const data = boards.get(kind);
    row.append(node('div', 'muted', [kind === 'weibo' ? account.loggedIn ? '已登录' : '匿名' : '',
      failures.get(kind) || data?.origin, time(data?.time)].filter(Boolean).join(' · ')));
  }
  for (const item of row.querySelectorAll('button')) item.classList.add('panel-action');
  return row;
}
function quoteSummary() {
  const quote = quotes.get(symbol) ?? { symbol };
  const summary = node('section', 'quote-summary');
  const latest = node('div', 'quote-latest ' + tone(quote));
  latest.append(node('strong', '', price(quote.price)), node('span', '', changeText(quote)));
  const identity = node('div', 'quote-identity');
  const name = node('strong', '', quote.name || symbol);
  name.title = quote.name || symbol;
  identity.append(name, node('span', '', symbol));
  summary.append(latest, identity);
  return summary;
}
function isMarketIndex(code: string) {
  return /^(SH000\d{3}|SZ399\d{3}|BJ899\d{3})$/.test(code);
}
function indexBreadthView(code: string) {
  const section = node('section', 'index-breadth');
  section.setAttribute('aria-label', '指数上涨、平盘、下跌股票数量');
  const breadth = indexBreadths.get(code);
  const error = breadthErrors.get(code);
  section.title = [breadth ? breadth.source + ' · ' + time(breadth.market_time || breadth.fetched_at, true) : '东方财富指数统计', error].filter(Boolean).join('；');
  for (const [label, key, cls] of [['上涨', 'up', 'up'], ['平盘', 'flat', 'muted'], ['下跌', 'down', 'down']] as const) {
    const item = node('div', 'breadth-item ' + cls);
    const value = breadth?.[key];
    item.append(node('span', 'breadth-label', label), node('strong', '', value != null ? value.toLocaleString('zh-CN') : '—'), node('span', 'breadth-unit', '家'));
    section.append(item);
  }
  return section;
}
async function refreshIndexBreadth() {
  const code = symbol;
  if (page !== 'quote' || !isMarketIndex(code) || asleep || document.hidden || breadthPending.has(code)) return;
  if (Date.now() - (breadthAttempts.get(code) || 0) < 30_000) return;
  breadthAttempts.set(code, Date.now()); breadthPending.add(code);
  try {
    const result = await invoke<IndexBreadth>('index_breadth', { symbol: code });
    if (result.symbol !== code) throw new Error('指数统计代码不匹配');
    indexBreadths.set(code, result); breadthErrors.delete(code);
  } catch (reason) { breadthErrors.set(code, String(reason)); }
  finally {
    breadthPending.delete(code);
    if (page === 'quote' && symbol === code && quoteDetail) {
      const next = quoteView(); quoteDetail.replaceWith(next); quoteDetail = next;
    }
  }
}
window.setInterval(() => { void refreshIndexBreadth(); }, 5000);

function quoteView() {
  const wrap = node('section', 'quote-content');
  const quote = quotes.get(symbol) ?? { symbol };
  const metrics = node('div', 'metrics');
  const data = [
    ['今开', price(quote.open_price), '最高', price(quote.high_price)],
    ['昨收', price(quote.close_price), '最低', price(quote.low_price)],
    ['成交量', quantity(quote.volume), '成交额', quantity(quote.turnover)],
  ];
  const index = isMarketIndex(symbol);
  if (!index) data.push(['涨停', price(quote.upper_limit), '跌停', price(quote.lower_limit)]);
  for (const [left, value, right, other] of data) {
    const row = node('div', 'metric-row');
    row.append(node('span', 'muted', left), node('strong', '', value), node('span', 'muted', right), node('strong', '', other));
    metrics.append(row);
  }
  if (index) {
    wrap.append(metrics, indexBreadthView(symbol));
    return wrap;
  }
  const levels = node('div', 'order-book');
  const columns = node('div', 'order-book-head');
  columns.append(node('span', '', '档位'), node('span', '', '价格'), node('span', '', '挂单量'));
  levels.append(columns);
  const asks = Array.from({ length: 5 }, (_, i) => quote.asks?.[i] ?? [null, null] as Level);
  const bids = Array.from({ length: 5 }, (_, i) => quote.bids?.[i] ?? [null, null] as Level);
  const volume = Math.max(1, ...[...asks, ...bids].map(item => item[1] ?? 0));
  for (let index = 0; index < 10; index++) {
    const ask = index < 5;
    const number = ask ? 4 - index : index - 5;
    const [value, size] = (ask ? asks : bids)[number];
    const row = node('div', 'level ' + (ask ? 'up' : 'down'));
    if (index === 4) row.classList.add('ask-end');
    if (index === 5) row.classList.add('bid-start');
    const track = node('span', 'volume-track');
    const bar = node('span', 'bar');
    bar.style.width = Math.min(100, (size ?? 0) / volume * 100) + '%';
    if (!size) bar.hidden = true;
    track.append(bar);
    row.append(node('span', 'level-name', (ask ? '卖' : '买') + (number + 1)), node('span', 'level-price', price(value)), track, node('span', 'level-size', quantity(size)));
    levels.append(row);
  }
  wrap.append(metrics, levels);
  return wrap;
}

function displayMedia(url: string | undefined): string | undefined {
  if (!url) return undefined;
  try {
    const parsed = new URL(url.startsWith('//') ? 'https:' + url : url);
    if (parsed.protocol !== 'https:') return undefined;
    const managed = ['sinaimg.cn', 'sina.com.cn', 'weibocdn.com', 'weibo.com', 'weibo.cn', 'cls.cn']
      .some(domain => parsed.hostname === domain || parsed.hostname.endsWith('.' + domain));
    return managed ? 'http://newsx-media.localhost/?url=' + encodeURIComponent(parsed.href) : parsed.href;
  } catch { return undefined; }
}
function image(url: string | undefined, alt: string) {
  const src = displayMedia(url);
  if (!src) return node('span');
  const img = node('img');
  img.src = src;
  img.alt = alt;
  img.loading = 'lazy';
  img.referrerPolicy = 'no-referrer';
  img.addEventListener('error', () => { img.hidden = true; }, { once: true });
  return img;
}
function articleView() {
  const root = node('section', 'article');
  if (!article) {
    root.append(node('h2', '', selected.title), notice(articleError || '正在获取正文…'));
    if (selected.brief) root.append(node('p', '', selected.brief));
    if (articleError && selected.url) {
      root.append(button('在组件内打开原文', () => openArticleWebsite(), 'link'));
    }
    return root;
  }
  root.append(node('h2', '', article.title || selected.title), node('div', 'muted',
    [article.source, time(article.published_at, true)].filter(Boolean).join(' · ')));
  for (const block of article.blocks) {
    root.append(block.type === 'image' ? image(block.url, '文章图片') : node('p', '', block.text));
  }
  return root;
}

function scrollContainer() {
  return content.querySelector<HTMLElement>('.board-scroll, .official') ?? content;
}

function websiteVisible() { return Boolean(website && !websiteLoading && !websiteError); }
function scrollMetrics() {
  if (websiteVisible() && websiteScroll) return websiteScroll;
  const view = scrollContainer();
  return { top: view.scrollTop, height: view.clientHeight, total: view.scrollHeight };
}
function setScrollPosition(top: number) {
  const metrics = scrollMetrics();
  const offset = Math.max(0, Math.min(metrics.total - metrics.height, top));
  if (websiteVisible() && websiteScroll) {
    websiteScroll.top = offset;
    websiteScroll.sampledAt = performance.timeOrigin + performance.now();
    action(sendSite('scroll', { offset }));
    scheduleScrollbar();
  } else scrollContainer().scrollTop = offset;
}

function scheduleScrollbar() {
  if (scrollbarFrame) return;
  scrollbarFrame = requestAnimationFrame(now => {
    scrollbarFrame = 0;
    const view = scrollContainer();
    const metrics = scrollMetrics();
    const range = metrics.total - metrics.height;
    scrollbar.hidden = compact || Boolean(website && websiteLoading) || range <= 1;
    if (scrollbar.hidden) { scrollThumbPosition = undefined; scrollThumbFrameTime = 0; return; }
    if (!view.id) view.id = 'page-scroll';
    const bounds = view.getBoundingClientRect();
    const host = shell.getBoundingClientRect();
    const height = view.clientHeight;
    const thumb = Math.min(height, Math.max(20, height * metrics.height / metrics.total));
    scrollbar.style.top = (bounds.top - host.top) + 'px';
    scrollbar.style.height = height + 'px';
    scrollThumb.style.height = thumb + 'px';
    const target = Math.max(0, Math.min(range, metrics.top)) / range * (height - thumb);
    const interpolate = websiteVisible() && !scrollDrag && !reducedMotion.matches && scrollThumbPosition !== undefined;
    const elapsed = scrollThumbFrameTime ? Math.min(64, now - scrollThumbFrameTime) : 16;
    scrollThumbPosition = interpolate ? scrollThumbPosition! + (target - scrollThumbPosition!) * (1 - Math.exp(-elapsed / 28)) : target;
    scrollThumbFrameTime = now;
    if (Math.abs(target - scrollThumbPosition) < .1) scrollThumbPosition = target;
    scrollThumb.style.transform = 'translateY(' + scrollThumbPosition + 'px)';
    if (scrollThumbPosition !== target) scheduleScrollbar();
    scrollbar.setAttribute('aria-controls', view.id);
    scrollbar.setAttribute('aria-valuemin', '0');
    scrollbar.setAttribute('aria-valuemax', String(Math.round(range)));
    scrollbar.setAttribute('aria-valuenow', String(Math.round(metrics.top)));
  });
}

scrollbar.addEventListener('pointerdown', event => {
  if (event.button !== 0) return;
  event.preventDefault();
  const metrics = scrollMetrics();
  const range = Math.max(0, metrics.total - metrics.height);
  let offset = metrics.top;
  if (event.target !== scrollThumb) {
    const track = Math.max(1, scrollbar.clientHeight - scrollThumb.offsetHeight);
    offset = Math.max(0, Math.min(range, (event.clientY - scrollbar.getBoundingClientRect().top - scrollThumb.offsetHeight / 2) / track * range));
    setScrollPosition(offset);
  }
  scrollDrag = { pointer: event.pointerId, y: event.clientY, offset, range };
  scrollbar.classList.add('dragging');
  scrollbar.setPointerCapture(event.pointerId);
  scheduleScrollbar();
});
scrollbar.addEventListener('pointermove', event => {
  if (!scrollDrag || event.pointerId !== scrollDrag.pointer) return;
  const { y, offset, range } = scrollDrag;
  const track = Math.max(1, scrollbar.clientHeight - scrollThumb.offsetHeight);
  setScrollPosition(offset + (event.clientY - y) / track * range);
});
scrollbar.addEventListener('lostpointercapture', () => { scrollDrag = undefined; scrollbar.classList.remove('dragging'); });
scrollbar.addEventListener('wheel', event => {
  event.preventDefault();
  const metrics = scrollMetrics();
  setScrollPosition(metrics.top + event.deltaY * (event.deltaMode === 1 ? 16 : event.deltaMode === 2 ? metrics.height : 1));
}, { passive: false });
scrollbar.addEventListener('keydown', event => {
  const metrics = scrollMetrics();
  const steps: Record<string, number> = { ArrowDown: 40, ArrowUp: -40, PageDown: metrics.height, PageUp: -metrics.height };
  if (event.key in steps) setScrollPosition(metrics.top + steps[event.key]);
  else if (event.key === 'Home') setScrollPosition(0);
  else if (event.key === 'End') setScrollPosition(metrics.total);
  else return;
  event.preventDefault();
});
document.addEventListener('scroll', scheduleScrollbar, { capture: true, passive: true });
new ResizeObserver(scheduleScrollbar).observe(content);
new MutationObserver(scheduleScrollbar).observe(content, { childList: true, subtree: true, characterData: true });

function settleScrollbars(delay = 120) {
  window.clearTimeout(scrollbarDelay);
  scrollbarDelay = window.setTimeout(() => shell.classList.remove('resizing'), delay);
}

function panelHeight(height: number) {
  shell.classList.add('resizing');
  settleScrollbars(300);
  return control('height', height);
}

function render(keepScroll = false) {
  if (!config) return;
  stockChart?.dispose();
  stockChart = undefined;
  quoteSummaryNode = undefined;
  const offset = keepScroll ? scrollContainer().scrollTop : 0;
  content.classList.toggle('board-page', page === 'stocks' || page === 'weibo' || page === 'cls' || page === 'quote' || page === 'article');
  stockNodes.clear();
  boardNodes.clear();
  marketHead = quoteDetail = stockFooter = undefined;
  shell.classList.toggle('compact', compact);
  shell.toggleAttribute('data-official', Boolean(website));
  if (page === 'home') {
    const home = node('div', 'home');
    if (compact) home.append(card(config.minimal_card));
    else {
      const secondary = node('div', 'boards');
      secondary.append(card('weibo'), card('cls'));
      home.append(card('stocks'), secondary);
    }
    content.replaceChildren(home);
    if (compact) resizeCompact();
  } else {
    const detail = node('div', 'detail');
    if (page === 'stocks' || page === 'weibo' || page === 'cls') {
      detail.classList.add('board-detail');
      const rows = rowsFor(page);
      rows.classList.add('board-scroll');
      rows.tabIndex = 0;
      rows.setAttribute('role', 'region');
      rows.setAttribute('aria-label', names[page] + '列表');
      const actions = page === 'stocks' ? [] : [icon('\ue72c', '刷新数据', () => refresh(page as 'weibo' | 'cls'))];
      for (const item of actions) item.classList.add('panel-action');
      detail.append(heading(names[page], actions), rows, footer(page));
    } else if (page === 'quote') {
      detail.classList.add('board-detail', 'quote-page');
      const remove = button('', () => action(change('remove', symbol).then(() => go('stocks'))), 'icon remove-stock panel-action', '移出自选');
      remove.append(node('span', 'remove-mark', '−'));
      const title = heading('行情');
      title.classList.add('quote-heading');
      const body = node('div', 'board-scroll');
      body.tabIndex = 0;
      body.setAttribute('role', 'region');
      body.setAttribute('aria-label', '五档行情');
      quoteDetail = quoteView();
      quoteSummaryNode = quoteSummary();
      const chartSymbol = symbol;
      stockChart = mountStockChart(chartSymbol, () => page === 'quote' && symbol === chartSymbol && !asleep, () => config.chart_source || 'auto');
      stockChart.viewport.append(remove);
      body.classList.add('quote-scroll');
      const top = node('div', 'quote-top');
      const nav = node('div', 'quote-nav');
      nav.append(title, stockChart.toolbar);
      top.append(nav, quoteSummaryNode);
      body.append(stockChart.element, node('hr', 'quote-chart-divider'), quoteDetail);
      const status = node('footer', 'footer quote-footer');
      stockFooter = node('div', 'muted', marketLabel());
      status.append(stockChart.status, stockFooter);
      detail.append(top, body, status);
    } else if (page === 'article') {
      detail.classList.add('board-detail');
      const body = node('div', 'board-scroll');
      body.tabIndex = 0;
      body.setAttribute('role', 'region');
      body.setAttribute('aria-label', '财联社正文');
      body.append(articleView());
      detail.append(heading('财联社头条', [icon('\ue8a7', '在浏览器打开', () => external(selected.url))]), body);
    } else if (page === 'posts') {
      detail.append(heading(selected.title || '微博热搜', [
        icon('\ue8a7', '返回官方网页', () => openWeibo()),
      ]), node('div', 'posts'));
      detail.append(button('加载更多', () => action(loadPosts()), 'link'));
    } else {
      const title = page === 'xiaohongshu' ? '小红书' : page === 'weiboLogin' ? '微博账号登录'
        : page === 'articleWeb' ? '财联社头条' : '微博热搜';
      const actions = [icon('\ue72c', '刷新网页', () => action(showWebsite(true)))];
      if (page === 'weiboDetail') actions.push(icon('\ue8a5', '备用阅读', openPosts));
      if (page === 'xiaohongshu') actions.unshift(icon('\ue72b', '网页后退', () => action(sendSite('back'))));
      if (website) actions.push(icon('\ue8a7', '在浏览器打开', () => external(website!.url)));
      detail.append(heading(title, actions));
      const slot = node('div', 'official');
      slot.classList.toggle('loading', websiteLoading);
      slot.setAttribute('aria-busy', String(websiteLoading));
      if (websiteError || websiteLoading) {
        slot.append(websiteError ? notice(websiteError) : websiteLoader());
        if (websiteError && website) {
          const url = website.url;
          const links = node('div', 'official-actions');
          links.append(button('重试', () => action(showWebsite(true)), 'link'),
            button('在浏览器打开', () => external(url), 'link'));
          if (page === 'weiboDetail') links.append(button('备用阅读', openPosts, 'link'));
          slot.append(links);
          if (page === 'articleWeb' && selected.brief) slot.append(notice(selected.brief));
        }
      }
      detail.append(slot);
      scheduleBounds();
    }
    content.replaceChildren(detail);
  }
  scrollContainer().scrollTop = offset;
  scheduleScrollbar();
  if (page === 'quote') void refreshIndexBreadth();
}

let pageAnimation: Animation | undefined;
let pageGhost: HTMLElement | undefined;
function capturePage() {
  pageAnimation?.cancel();
  pageGhost?.remove();
  pageGhost = undefined;
  if (reducedMotion.matches || website || !content.firstElementChild) return;
  const rect = content.getBoundingClientRect();
  const host = shell.getBoundingClientRect();
  const ghost = content.cloneNode(true) as HTMLElement;
  ghost.removeAttribute('id');
  ghost.className = 'page-ghost';
  ghost.inert = true;
  ghost.setAttribute('aria-hidden', 'true');
  for (const el of ghost.querySelectorAll('[id]')) el.removeAttribute('id');
  for (const el of ghost.querySelectorAll('video, iframe')) el.remove();
  Object.assign(ghost.style, { left: (rect.left - host.left - shell.clientLeft) + 'px',
    top: (rect.top - host.top - shell.clientTop) + 'px', width: rect.width + 'px', height: rect.height + 'px' });
  shell.append(ghost);
  ghost.scrollTop = content.scrollTop;
  const scrolls = content.querySelectorAll('.board-scroll');
  ghost.querySelectorAll('.board-scroll').forEach((el, index) => { el.scrollTop = scrolls[index]?.scrollTop || 0; });
  pageGhost = ghost;
}
function animatePage(back: boolean) {
  if (reducedMotion.matches) { pageGhost?.remove(); return; }
  const direction = back ? -1 : 1;
  const ghost = pageGhost;
  if (ghost) {
    const exit = ghost.animate([{ opacity: 1, transform: 'translateX(0) scale(1)' },
      { opacity: 0, transform: 'translateX(' + (-direction * 18) + 'px) scale(.98)' }],
      { duration: 230, easing: 'cubic-bezier(.4,0,1,1)', fill: 'forwards' });
    exit.finished.then(() => ghost.remove(), () => ghost.remove());
  }
  // Native website bounds must stay fixed; only fade their local loading surface.
  const target = website ? content : content.firstElementChild;
  if (!target) return;
  pageAnimation = target.animate(website
    ? [{ opacity: 0 }, { opacity: 1 }]
    : [{ opacity: 0, transform: 'translateX(' + (direction * 28) + 'px) scale(.975)' },
       { opacity: 1, transform: 'translateX(0) scale(1)' }],
    { duration: 380, easing: 'cubic-bezier(.16,1,.3,1)' });
}
function go(next: Page, site?: Site) {
  if (popup.open) popup.close();
  const back = next === 'home' || next === source;
  capturePage();
  renderEpoch++;
  websiteRequest++;
  window.clearTimeout(websiteTimer);
  if (website) action(sendSite('hide'));
  website = site;
  websiteScroll = undefined;
  shell.classList.remove('official-hover');
  websiteLoading = Boolean(site);
  websiteError = '';
  page = next;
  if (compact) {
    compact = false;
    action(panelHeight(config.height));
  }
  render();
  animatePage(back);
  if (next === 'home') armMinimal();
}
function goBack() {
  if (popup.open) { popup.close(); return; }
  if (['quote', 'article', 'articleWeb', 'weiboDetail', 'weiboLogin', 'posts'].includes(page)) go(source);
  else go('home');
}
function openQuote(code: string) { source = page; symbol = code; go('quote'); }
function openHot(item: Story) {
  Object.assign(selected, item);
  source = page;
  openWeibo();
}
function openWeibo() {
  const url = new URL('https://m.weibo.cn/p/index');
  url.searchParams.set('containerid', '100103type=1&q=#' + selected.title + '#');
  url.searchParams.set('page_type', 'searchall');
  openWebsite('weiboDetail', { site: 'weibo', url: url.href });
}
function openXiaohongshu() {
  openWebsite('xiaohongshu', { site: 'xiaohongshu', url: 'https://www.xiaohongshu.com/explore' });
}
function openArticle(item: Story) {
  Object.assign(selected, item);
  if (page !== 'article') source = page;
  article = undefined;
  articleError = '';
  go('article');
  const epoch = renderEpoch;
  void requests<Article>('article', item.url).then(value => {
    if (renderEpoch === epoch) { article = value; render(true); }
  }, error => {
    if (renderEpoch !== epoch) return;
    articleError = String(error);
    if (/^https:\/\/www\.cls\.cn\/detail\/\d+(?:[?#].*)?$/.test(item.url)) openArticleWebsite();
    else render(true);
  });
}
function openArticleWebsite() {
  openWebsite('articleWeb', { site: 'cls', url: selected.url });
}
function openWebsite(next: Page, site: Site) {
  go(next, site);
  action(showWebsite());
}
function siteBounds() {
  const slot = content.querySelector<HTMLElement>('.official');
  if (!slot) return undefined;
  const { x, y, width, height } = slot.getBoundingClientRect();
  return width > 0 && height > 0 ? { x, y, width, height } : undefined;
}
function showWebsiteError(request: number, error: string) {
  if (request !== websiteRequest || !website || asleep) return;
  window.clearTimeout(websiteTimer);
  websiteError = error;
  websiteLoading = false;
  websiteScroll = undefined;
  shell.classList.remove('official-hover');
  action(sendSite('hide'));
  render(true);
}
async function showWebsite(reload = false) {
  const bounds = siteBounds();
  if (!website || !bounds || popup.open || asleep) return;
  const request = ++websiteRequest;
  websiteLoading = true;
  websiteError = '';
  websiteScroll = undefined;
  shell.classList.remove('official-hover');
  render(true);
  window.clearTimeout(websiteTimer);
  try {
    await sendSite('open', { ...website, bounds, request, reload });
    if (request === websiteRequest && websiteLoading) {
      websiteTimer = window.setTimeout(() => {
        if (request === websiteRequest && websiteLoading && !popup.open && !asleep) showWebsiteError(request, '官方网页加载超时');
      }, 30000);
    }
  } catch (error) {
    showWebsiteError(request, String(error));
  }
}
function scheduleBounds() {
  if (resizeFrame || !website) return;
  resizeFrame = requestAnimationFrame(() => {
    resizeFrame = 0;
    const bounds = siteBounds();
    if (website && bounds && !websiteLoading && !websiteError && !popup.open && !asleep) action(sendSite('bounds', { bounds }));
  });
}

function openPosts() {
  go('posts');
  postsPage = 0;
  postsMore = true;
  postsLoading = false;
  action(loadPosts());
}
async function loadPosts() {
  const rows = content.querySelector('.posts');
  if (!rows || postsLoading || !postsMore) return;
  const tail = rows.nextElementSibling as HTMLButtonElement;
  postsLoading = true;
  tail.disabled = true;
  tail.textContent = '正在加载…';
  const epoch = renderEpoch;
  try {
    const result = await requests<{ items: Post[]; hasMore: boolean }>('posts', selected.title, postsPage + 1);
    if (epoch !== renderEpoch) return;
    postsPage++;
    for (const item of result.items) {
      if (!Array.from(rows.children).some(el => (el as HTMLElement).dataset.id === item.id)) rows.append(postView(item));
    }
    postsMore = result.hasMore;
    tail.hidden = !postsMore;
    if (!rows.children.length) rows.append(notice('暂无可显示的微博'));
  } catch (error) {
    if (epoch === renderEpoch) rows.append(notice(String(error)));
  } finally {
    if (epoch === renderEpoch) { postsLoading = false; tail.disabled = false; tail.textContent = '加载更多'; }
  }
}
function postView(item: Post) {
  const post = node('article', 'post');
  post.dataset.id = item.id;
  const author = node('div', 'post-author');
  author.append(image(item.avatar, ''), node('strong', '', item.title || '微博用户'), node('time', '', time(item.published_at, true)));
  const body = node('p', '', item.text);
  post.append(author, body);
  if (!item.complete) post.append(button('展开全文', () => action(requests<{ text: string }>('extend', item.id)
    .then(result => { body.textContent = result.text || item.text; })), 'link'));
  if (item.links?.length) {
    const links = node('div', 'footline');
    for (const link of item.links) links.append(button(link.label, () => external(link.url), 'link'));
    post.append(links);
  }
  if (item.images?.length) {
    const gallery = node('div', 'post-images');
    for (const url of item.images) {
      const preview = button('', () => external(url), '', '打开原图');
      preview.append(image(url, '微博图片'));
      gallery.append(preview);
    }
    post.append(gallery);
  }
  const video = displayMedia(item.video_url);
  if (video) {
    const player = node('video');
    player.preload = 'none';
    player.controls = true;
    player.src = video;
    player.poster = displayMedia(item.video_poster) ?? '';
    player.addEventListener('play', () => {
      for (const other of content.querySelectorAll('video')) if (other !== player) other.pause();
    });
    post.append(player);
  }
  const footer = node('div', 'footline');
  const comments = node('section');
  comments.hidden = true;
  let commentPage = 0;
  const more = button('再展开10条评论 ↓', () => action(loadComments()), 'link');
  async function loadComments() {
    more.disabled = true;
    try {
      const result = await requests<{ items: Comment[]; hasMore: boolean }>('comments', item.id, commentPage + 1);
      commentPage++;
      for (const item of result.items) {
        const comment = node('div', 'comment');
        comment.append(node('strong', '', item.author), node('time', '', time(item.published_at, true)), node('p', '', item.text));
        comments.insertBefore(comment, more);
      }
      if (!result.items.length && commentPage === 1) comments.insertBefore(notice('暂无可显示的评论'), more);
      more.hidden = !result.hasMore;
    } catch (error) { comments.insertBefore(notice(String(error)), more); }
    finally { more.disabled = false; }
  }
  comments.append(more);
  footer.append(node('span', 'muted', '转发 ' + (item.reposts_count ?? 0)),
    button('评论 ' + (item.comments_count ?? 0), () => {
      comments.hidden = !comments.hidden;
      if (!comments.hidden && !commentPage && !more.disabled) action(loadComments());
    }, 'link'), node('span', 'muted', '赞 ' + (item.attitudes_count ?? 0)),
    button('原文', () => external(item.url), 'link'));
  post.append(footer, comments);
  return post;
}

function websiteLoader() {
  const loading = node('div', 'website-loader');
  loading.setAttribute('role', 'status');
  const deck = node('div', 'loading-deck');
  deck.setAttribute('aria-hidden', 'true');
  for (let i = 0; i < 3; i++) {
    const card = node('div', 'loading-news');
    card.append(node('span', 'loading-news-mark', 'N'), node('i'), node('i'));
    deck.append(card);
  }
  const brand = website?.site === 'xiaohongshu' ? '小红书' : website?.site === 'cls' ? '财联社' : '微博';
  loading.append(deck, node('strong', '', '正在打开官方网页…'), node('span', 'muted', '下一站，' + brand));
  return loading;
}

let popupSession = 0;
function updateWebsiteOverlay() {
  if (!popup.open) return;
  const rect = popup.getBoundingClientRect();
  const bounds = website && !websiteLoading && !websiteError && !asleep ? siteBounds() : undefined;
  action(control('popupWatch', {
    session: popupSession,
    popup: { x: rect.x, y: rect.y, width: rect.width, height: rect.height },
    website: bounds || null,
  }));
  if (!bounds) return;
  const radius = parseFloat(getComputedStyle(popup).borderTopLeftRadius) || 14;
  action(sendSite('overlay', { bounds, overlay: {
    bounds: { x: rect.x, y: rect.y, width: rect.width, height: rect.height }, radius,
  } }));
}
new ResizeObserver(() => updateWebsiteOverlay()).observe(popup);

function openDialog(body: HTMLElement, style = '') {
  shell.classList.remove('official-hover');
  if (popup.open) popup.close();
  popup.className = style + (website && !websiteLoading && !websiteError ? ' website-popup' : '');
  popup.replaceChildren(body);
  popupSession++;
  popup.show();
  updateWebsiteOverlay();
  action(control('block', true));
}
function settings(title: string, children: HTMLElement[], save: () => Promise<void>) {
  const form = node('form');
  const done = button('保存', () => {}, 'solid');
  done.type = 'submit';
  const error = node('div', 'danger');
  error.setAttribute('role', 'status');
  const buttons = node('div', 'actions');
  buttons.append(done, button('取消', () => popup.close()));
  form.append(node('strong', '', title), ...children, error, buttons);
  form.addEventListener('submit', event => {
    event.preventDefault();
    done.disabled = true;
    void save().then(() => popup.close(), reason => { error.textContent = String(reason); })
      .finally(() => { done.disabled = false; });
  });
  openDialog(form);
}
function input(type: string, label: string, value: string) {
  const field = node('input');
  field.type = type;
  field.value = value;
  field.setAttribute('aria-label', label);
  return field;
}
function stockSettings(title: string, fields: HTMLElement, hint: string, submit: string, save: () => Promise<void>) {
  let saving = false;
  const form = node('form', 'stock-form');
  form.noValidate = true;
  const header = node('div', 'stock-popup-title');
  header.append(node('strong', '', title), icon('\ue8bb', '关闭', () => popup.close()));
  const help = node('p', 'stock-help', hint);
  help.setAttribute('role', 'status');
  const done = button(submit, () => {}, 'solid');
  done.type = 'submit';
  const bottom = node('div', 'stock-popup-bottom');
  bottom.append(help, done);
  form.append(header, fields, bottom);
  form.addEventListener('submit', event => {
    event.preventDefault();
    if (saving) return;
    saving = true;
    done.disabled = true;
    void save().then(() => popup.close(), reason => {
      help.textContent = String(reason).replace(/^Error: /, '');
      help.classList.add('danger');
    }).finally(() => { saving = false; done.disabled = false; });
  });
  openDialog(form, 'stock-popup');
  return { form, help, done, isSaving: () => saving };
}
function addDialog() {
  const search = mountSecuritySearch(() => new Set(config.symbols.map(row => row.symbol)), (selected, hint) => {
    controls.done.disabled = controls.isSaving() || !selected;
    controls.help.textContent = hint;
    controls.help.classList.remove('danger');
  });
  const controls = stockSettings('添加自选', search.element, '输入代码或名称，选择匹配结果', '添加', async () => {
    const selected = search.selected();
    if (!selected) throw new Error('请选择尚未添加的股票或指数');
    await change('add', selected.symbol);
    render(true);
  });
  controls.done.disabled = true;
  popup.classList.add('stock-search-popup');
  function closed() {
    if (popup.open && search.element.isConnected) return;
    search.dispose(); popup.removeEventListener('close', closed);
  }
  popup.addEventListener('close', closed);
}
function frontDialog() {
  const field = input('text', '五档行情站点', config.tora_front);
  field.placeholder = 'tcp://主机:端口';
  field.autofocus = true;
  let selectedSource = config.chart_source || 'auto';
  const source = node('div', 'chart-source-options'); source.id = 'chart-source';
  source.setAttribute('role', 'radiogroup'); source.setAttribute('aria-labelledby', 'chart-source-label');
  const options = [['auto', '自动切换'], ['tencent', '腾讯财经'], ['eastmoney', '东方财富']];
  const optionButtons: HTMLButtonElement[] = [];
  const selectSource = (value: string) => {
    selectedSource = value;
    optionButtons.forEach((item, i) => { const checked = options[i][0] === value; item.setAttribute('aria-checked', String(checked)); item.tabIndex = checked ? 0 : -1; });
  };
  options.forEach(([value, label], index) => {
    const item = button(label, () => selectSource(value), 'chart-source-option'); item.type = 'button'; item.setAttribute('role', 'radio');
    item.addEventListener('keydown', event => {
      let next: number;
      if (event.key === 'ArrowRight' || event.key === 'ArrowDown') next = (index + 1) % options.length;
      else if (event.key === 'ArrowLeft' || event.key === 'ArrowUp') next = (index + options.length - 1) % options.length;
      else if (event.key === 'Home') next = 0;
      else if (event.key === 'End') next = options.length - 1;
      else return;
      event.preventDefault(); selectSource(options[next][0]); optionButtons[next].focus();
    });
    optionButtons.push(item); source.append(item);
  });
  selectSource(selectedSource);
  const fields = node('div', 'stock-fields market-source-fields');
  const frontLabel = node('label', '', '五档实时行情'); frontLabel.htmlFor = field.id = 'market-front';
  const sourceLabel = node('span', 'market-source-label', '分时与 K 线'); sourceLabel.id = 'chart-source-label';
  fields.append(frontLabel, field, sourceLabel, source);
  stockSettings('行情站点', fields, '行情地址支持英文逗号分隔；图表数据源保存后生效', '保存', async () => {
    const frontChanged = field.value.trim() !== config.tora_front;
    if (frontChanged) { await change('front', field.value.trim()); marketStatus = field.value.trim() ? 'connecting' : 'idle'; }
    if (selectedSource !== config.chart_source) { await change('chartSource', selectedSource); stockChart?.refresh(); }
    if (page === 'quote') { if (stockFooter) stockFooter.textContent = marketLabel(); } else render(true);
  });
}
function frequencyDialog(kind: 'cls' | 'weibo') {
  const field = input('text', '刷新间隔（分钟）', String(kind === 'weibo' ? config.hot_refresh_minutes : config.headline_refresh_minutes));
  field.inputMode = 'numeric';
  field.maxLength = 4;
  field.autofocus = true;
  field.placeholder = '1–1440';
  const fields = node('div', 'stock-fields frequency-fields');
  fields.append(field, node('span', 'muted', '分钟'));
  stockSettings(kind === 'weibo' ? '微博刷新频率' : '财联社刷新频率', fields, '1–1440 分钟，保存后重新计时', '保存', async () => {
    const minutes = Number(field.value);
    if (!Number.isInteger(minutes) || minutes < 1 || minutes > 1440) throw new Error('请输入 1–1440 分钟');
    await change(kind === 'weibo' ? 'hotMinutes' : 'headlineMinutes', minutes);
  });
  field.select();
}
async function accountDialog() {
  try { account = await requests('account'); } catch { /* keep last known state */ }
  const body = node('div', 'account-popup');
  const title = node('div', 'stock-popup-title');
  title.append(node('strong', '', account.loggedIn ? '微博账号' : '登录微博'), icon('\ue8bb', '关闭微博账号', () => popup.close()));
  body.append(title, notice(account.loggedIn ? account.name || '已登录' : '未登录 · 使用匿名会话'));
  if (account.loggedIn) body.append(button('登出', () => action(sendSite('logout').then(() => {
    account = { loggedIn: false };
    popup.close();
    refresh('weibo');
  })), 'solid'));
  else body.append(button('微博登录', () => {
    popup.close();
    source = page;
    openWebsite('weiboLogin', { site: 'weibo', url: 'https://passport.weibo.com/sso/signin?entry=miniblog&source=miniblog&url=https%3A%2F%2Fm.weibo.cn%2F' });
  }, 'solid'));
  openDialog(body, 'stock-popup');
}
// Keep a single native update in flight and coalesce rapid slider input.
let opacityPending: { value: number; save: boolean; status: HTMLElement } | undefined;
let opacityBusy = false;
async function updateOpacity(value: number, save: boolean, status: HTMLElement) {
  config.opacity = value;
  opacityPending = { value, save, status };
  if (opacityBusy) return;
  opacityBusy = true;
  try {
    while (opacityPending) {
      const next = opacityPending;
      opacityPending = undefined;
      try {
        await control('opacityPreview', next.value);
        if (next.save && !opacityPending) {
          await invoke<Config>('change', { action: 'opacity', value: next.value });
          next.status.textContent = '已保存';
          next.status.classList.remove('danger');
        }
      } catch (error) {
        next.status.textContent = '调整未完成，请重试：' + String(error);
        next.status.classList.add('danger');
      }
    }
  } finally { opacityBusy = false; }
}
function opacityDialog() {
  const body = node('div', 'opacity-settings');
  const header = node('div', 'opacity-heading');
  const value = node('output', 'opacity-value');
  const close = icon('\ue711', '关闭透明度设置', () => popup.close());
  header.append(node('strong', '', '窗口透明度'), close);
  const field = input('range', '窗口不透明度', String(config.opacity));
  field.id = 'window-opacity';
  field.min = '.45'; field.max = '1'; field.step = '.01';
  field.value = String(config.opacity);
  value.setAttribute('for', field.id);
  const status = node('div', 'opacity-status', '拖动即生效，自动保存');
  status.setAttribute('role', 'status');
  const presets = node('div', 'opacity-presets');
  let saveTimer = 0;
  let dirty = false;
  const paint = () => {
    const current = Number(field.value);
    value.textContent = Math.round(current * 100) + '%';
    field.style.setProperty('--range-fill', ((current - .45) / .55 * 100) + '%');
    field.setAttribute('aria-valuetext', Math.round(current * 100) + '% 不透明度');
    for (const item of presets.querySelectorAll<HTMLButtonElement>('button')) {
      item.setAttribute('aria-pressed', String(Math.abs(Number(item.dataset.value) - current) < .005));
    }
  };
  const commit = () => {
    window.clearTimeout(saveTimer);
    if (!dirty) return;
    dirty = false;
    void updateOpacity(Number(field.value), true, status);
  };
  field.addEventListener('input', () => {
    dirty = true;
    paint();
    status.textContent = '实时预览';
    status.classList.remove('danger');
    void updateOpacity(Number(field.value), false, status);
    window.clearTimeout(saveTimer);
    saveTimer = window.setTimeout(commit, 200);
  });
  field.addEventListener('change', commit);
  for (const [amount, title] of [[.45, '通透'], [.72, '柔和'], [1, '清晰']] as const) {
    const preset = button(title, () => { field.value = String(amount); dirty = true; paint(); commit(); }, 'opacity-preset');
    preset.dataset.value = String(amount);
    presets.append(preset);
  }
  const scale = node('div', 'opacity-scale');
  scale.append(node('span', '', '更通透'), node('span', '', '更清晰'));
  const top = input('checkbox', '窗口置顶', '');
  top.checked = config.always_on_top;
  top.addEventListener('change', () => action(change('top', top.checked)));
  const label = node('label', 'opacity-pin');
  label.append(node('span', '', '窗口置顶'), top);
  body.append(header, value, field, scale, presets, label, status);
  paint();
  openDialog(body, 'opacity-popup');
  popup.addEventListener('close', commit, { once: true });
}
let themeQueue = Promise.resolve();
let themeRevision = 0;
function themeDialog() {
  const body = node('div', 'theme-settings');
  const header = node('div', 'opacity-heading');
  header.append(node('strong', '', '选择主题'), icon('\ue711', '关闭主题设置', () => popup.close()));
  const status = node('div', 'opacity-status', '选择即生效，自动保存');
  status.setAttribute('role', 'status');
  body.append(header);
  for (const dark of [true, false]) {
    const group = node('div', 'theme-group');
    group.setAttribute('role', 'group');
    group.setAttribute('aria-label', dark ? '深色主题' : '浅色主题');
    group.append(node('span', 'theme-group-label', dark ? '深色' : '浅色'));
    const options = node('div', 'theme-options');
    for (const theme of themes.filter(item => item.dark === dark)) {
      const option = button('', () => {
        const revision = ++themeRevision;
        config.theme = theme.id;
        applyConfig();
        status.textContent = '正在保存…';
        themeQueue = themeQueue.then(async () => {
          await invoke<Config>('change', { action: 'theme', value: theme.id });
          if (revision === themeRevision) {
            status.textContent = '已保存';
            status.classList.remove('danger');
          }
        }).catch(error => {
          if (revision === themeRevision) {
            status.textContent = '保存失败，请重新选择：' + String(error);
            status.classList.add('danger');
          }
        });
      }, 'theme-option', theme.name);
      option.dataset.themeId = theme.id;
      option.setAttribute('aria-pressed', String(config.theme === theme.id));
      option.style.setProperty('--preview-bg', theme.canvas);
      option.style.setProperty('--preview-card', theme.surface);
      option.style.setProperty('--preview-ink', theme.secondary);
      option.style.setProperty('--preview-accent', theme.accent);
      const preview = node('span', 'theme-preview');
      preview.setAttribute('aria-hidden', 'true');
      preview.append(node('i'), node('i'), node('i'));
      option.append(preview, node('span', '', theme.name));
      options.append(option);
    }
    group.append(options);
    body.append(group);
  }
  body.append(status);
  openDialog(body, 'theme-popup');
}

function modeDialog() {
  const body = node('div');
  for (const [mode, label] of modes) {
    const item = button('', () => { popup.close(); action(selectMode(mode)); }, 'mode-item', label);
    item.append(imageAsset('mode-' + mode), node('span', '', label));
    if (config.window_mode === mode) item.setAttribute('aria-current', 'true');
    body.append(item);
  }
  openDialog(body);
}
function imageAsset(name: string) {
  const el = node('span', 'asset-icon');
  el.setAttribute('aria-hidden', 'true');
  el.style.setProperty('--icon', 'url("./assets/' + name + '.svg")');
  return el;
}
async function selectMode(mode: Mode) {
  window.clearTimeout(minimalDelay);
  // Update the visible mode immediately, before persisting it in the main process.
  config.window_mode = mode;
  applyConfig();
  if (compact) {
    compact = false;
    action(panelHeight(config.height));
    render();
  }
  await change('mode', mode);
  armMinimal();
}

function resizeCompact() {
  cancelAnimationFrame(resizeDelay);
  resizeDelay = requestAnimationFrame(() => {
    const card = content.querySelector('.card');
    if (compact && card) action(panelHeight(Math.ceil(card.getBoundingClientRect().height + 2)));
  });
}
function armMinimal() {
  window.clearTimeout(minimalDelay);
  if (page !== 'home' || config.window_mode !== 'minimal' || popup.open || shell.matches(':hover') || compact) return;
  minimalDelay = window.setTimeout(() => {
    if (page !== 'home' || config.window_mode !== 'minimal' || popup.open || shell.matches(':hover') || compact) return;
    compact = true;
    render();
  }, 230);
}
function refresh(kind?: BoardName) {
  if (kind === 'stocks') { action(invoke('reconnect')); return; }
  for (const board of kind ? [kind] : ['weibo', 'cls'] as const) {
    void requests<Board>(board).then(receiveBoard, error => {
      failures.set(board, String(error));
      if (page === board) render(true);
    });
  }
}
function receiveBoard(board: Board) {
  if (boards.get(board.platform)?.time === board.time) return;
  boards.set(board.platform, board);
  failures.delete(board.platform);
  if (page === board.platform) render(true);
  else if (page === 'home') {
    const previous = boardNodes.get(board.platform);
    if (previous) previous.replaceWith(card(board.platform));
    if (compact) resizeCompact();
  }
}
function refreshQuoteValues() {
  if (!quoteDetail) return;
  if (quoteSummaryNode) {
    const summary = quoteSummary(); quoteSummaryNode.replaceWith(summary); quoteSummaryNode = summary;
  }
  const next = quoteView(); quoteDetail.replaceWith(next); quoteDetail = next;
}
subscribePriceFormat(code => {
  const row = stockNodes.get(code); if (row) fillStock(code, row);
  if (page === 'quote' && symbol === code) refreshQuoteValues();
});

function market(update: Market) {
  marketStatus = update.marketStatus;
  tradingDay = update.tradingDay;
  marketTime = update.marketTime;
  if (update.reset) { quotes.clear(); for (const code of stockNodes.keys()) changedSymbols.add(code); }
  for (const row of update.quotes) { quotes.set(row.symbol, row); observeQuotePrices(row); changedSymbols.add(row.symbol); }
  if (asleep || marketFrame) return;
  marketFrame = requestAnimationFrame(() => {
    marketFrame = 0;
    if (marketHead) marketHead.textContent = marketClock();
    if (stockFooter) stockFooter.textContent = marketLabel();
    for (const code of changedSymbols) {
      const row = stockNodes.get(code);
      if (row) fillStock(code, row);
    }
    if (quoteDetail && (changedSymbols.has(symbol) || update.reset)) {
      refreshQuoteValues();
    }
    changedSymbols.clear();
  });
}
function applySnapshot(snapshot: Snapshot) {
  config = snapshot.config;
  marketStatus = snapshot.marketStatus;
  marketTime = snapshot.marketTime;
  tradingDay = snapshot.tradingDay;
  quotes.clear();
  for (const row of snapshot.stocks) { quotes.set(row.symbol, row); observeQuotePrices(row); }
  for (const board of snapshot.boards) if (board.platform !== 'stocks') boards.set(board.platform, board);
  applyConfig();
}
function queueGeometry() {
  if (!allowGeometry || compact || asleep) return;
  window.clearTimeout(geometryDelay);
  geometryDelay = window.setTimeout(() => {
    if (asleep || compact) return;
    action(invoke<Config | null>('control', { action: 'geometry', value: null }).then(async rect => {
      if (rect && rect.height >= 390) await change('geometry', rect);
    }));
  }, 350);
}

async function start() {
  await windowHandle.onFocusChanged(({ payload: focused }) => {
    if (!focused && popup.open) popup.close();
  });
  await listen<Market>('newsx:market', event => market(event.payload));
  await listen<Board>('newsx:board', event => receiveBoard(event.payload));
  await listen<{ platform: BoardName; error: string }>('newsx:news-error', ({ payload }) => {
    failures.set(payload.platform, payload.error);
    if (page === payload.platform) render(true);
  });
  await listen<number>('newsx:popup-outside', ({ payload }) => {
    if (popup.open && payload === popupSession) popup.close();
  });
  await listen<Mode>('newsx:mode', event => action(selectMode(event.payload)));
  await listen<string>('newsx:key', ({ payload }) => { shortcut(payload); });
  await listen('newsx:sleep', () => {
    asleep = true;
    shell.classList.remove('official-hover');
    websiteRequest++;
    window.clearTimeout(websiteTimer);
    for (const video of content.querySelectorAll('video')) video.pause();
    action(sendSite('hide'));
  });
  await listen('newsx:wake', () => action(invoke<Snapshot>('snapshot').then(snapshot => {
    asleep = false;
    applySnapshot(snapshot);
    if (page !== 'posts') render(true);
    return showWebsite();
  })));
  await listen<WebsiteScroll & { site: string; request: number }>('newsx:website-scroll', ({ payload }) => {
    if (payload.site !== website?.site || payload.request !== websiteRequest || asleep || popup.open || websiteError) return;
    if (payload.sampledAt && websiteScroll?.sampledAt && payload.sampledAt < websiteScroll.sampledAt) return;
    websiteScroll = payload;
    shell.classList.toggle('official-hover', websiteVisible() && payload.hovered);
    scheduleScrollbar();
  });
  await listen<{ site: string; request: number; error: string | null }>('newsx:website', ({ payload }) => {
    if (payload.site !== website?.site || payload.request !== websiteRequest || asleep || popup.open) return;
    if (payload.error) { showWebsiteError(payload.request, payload.error); return; }
    const bounds = siteBounds();
    if (!bounds) return;
    window.clearTimeout(websiteTimer);
    void sendSite('reveal', { request: payload.request, bounds }).then(() => {
      if (payload.request !== websiteRequest) return;
      websiteLoading = false;
      websiteError = '';
      const slot = content.querySelector<HTMLElement>('.official');
      slot?.replaceChildren();
      slot?.classList.remove('loading');
      slot?.setAttribute('aria-busy', 'false');
      shell.classList.toggle('official-hover', Boolean(websiteScroll?.hovered));
      scheduleScrollbar();
    }, error => showWebsiteError(payload.request, String(error)));
    if (page === 'weiboLogin') {
      void requests<typeof account>('account').then(value => {
        account = value;
        if (page === 'weiboLogin' && value.loggedIn) { goBack(); refresh('weibo'); }
      }).catch(console.error);
    }
  });
  applySnapshot(await invoke<Snapshot>('snapshot'));
  compact = config.window_mode === 'minimal';
  render();
  await windowHandle.onMoved(queueGeometry);
  await windowHandle.onResized(() => {
    if (shell.classList.contains('resizing')) settleScrollbars();
    scheduleBounds();
    updateWebsiteOverlay();
    queueGeometry();
  });
  await control('ready');
  // Stagger cold profile initialization after the first local paint.
  for (const [index, site] of ['xiaohongshu', 'weibo'].entries()) {
    window.setTimeout(() => {
      if (!asleep && !website) void sendSite('warm', { site }).catch(console.error);
    }, 900 + index * 1200);
  }
  window.setTimeout(() => { allowGeometry = true; }, 450);
}

let popupTrigger = '';
function click(id: string, handler: () => void) {
  const el = document.querySelector<HTMLButtonElement>('#' + id)!;
  const activate = () => {
    const toggle = popup.open && popupTrigger === id;
    if (popup.open) popup.close();
    if (toggle) return;
    popupTrigger = id;
    handler();
  };
  // Resolve toolbar toggles at pointerdown, before focus or native child changes.
  el.addEventListener('pointerdown', event => {
    if (event.button !== 0) return;
    event.preventDefault();
    activate();
  });
  // Keyboard/assistive activation still arrives as a click without a pointer.
  el.addEventListener('click', event => { if (event.detail === 0) activate(); });
}
// Non-modal popovers keep toolbar controls usable; a click elsewhere dismisses them.
document.addEventListener('pointerdown', event => {
  const target = event.target;
  if (!popup.open || !(target instanceof Node) || popup.contains(target)) return;
  if (target instanceof Element && target.closest('#tools button')) return;
  popup.close();
}, true);
click('xiaohongshu', openXiaohongshu);
click('mode', modeDialog);
click('theme', themeDialog);
click('opacity', opacityDialog);
click('hide', () => action(control('hide')));
popup.addEventListener('close', () => {
  if (popup.open) return;
  action(control('popupWatch'));
  action(control('block', false));
  if (website) {
    action(sendSite('overlay'));
    if (websiteLoading) action(showWebsite());
  }
  armMinimal();
});
popup.addEventListener('pointerdown', event => { if (event.target === popup) {
  const rect = popup.getBoundingClientRect();
  if (event.clientX < rect.left || event.clientX > rect.right || event.clientY < rect.top || event.clientY > rect.bottom) popup.close();
} });
document.querySelector('#drag')!.addEventListener('pointerdown', event => {
  if ((event as PointerEvent).button === 0) action(control('drag'));
});
for (const resize of document.querySelectorAll<HTMLElement>('.resize')) {
  resize.addEventListener('pointerdown', event => { if (event.button === 0 && !compact) action(control('resize', resize.dataset.edge)); });
}
shell.addEventListener('pointerenter', () => {
  window.clearTimeout(minimalDelay);
});
shell.addEventListener('pointerleave', () => { if (config) armMinimal(); });
content.addEventListener('scroll', () => {
  if (page === 'posts' && content.scrollHeight - content.scrollTop - content.clientHeight < 110) action(loadPosts());
}, { passive: true });
function shortcut(key: string) {
  if (!config) return false;
  if (key === 'Escape') {
    if (page === 'xiaohongshu' && !popup.open) action(sendSite('back'));
    else goBack();
    return true;
  }
  if (popup.open) return false;
  if (key === '1') go('stocks');
  else if (key === '2') go('weibo');
  else if (key === '3' || key === '4') go('cls');
  else if (key === '5') openXiaohongshu();
  else if (key === 'r') {
    if (website) action(showWebsite(true));
    else if (page === 'stocks' || page === 'quote') { refresh('stocks'); stockChart?.refresh(); }
    else if (page === 'cls' || page === 'weibo') refresh(page);
    else if (page === 'article') openArticle({ ...selected });
    else refresh();
  } else return false;
  return true;
}
window.addEventListener('keydown', event => {
  if (!event.repeat && (event.key === 'Escape' || event.ctrlKey)
      && shortcut(event.key === 'Escape' ? event.key : event.key.toLowerCase())) event.preventDefault();
});

action(start());
