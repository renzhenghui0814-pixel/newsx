import { invoke } from '@tauri-apps/api/core';
import { listen, type UnlistenFn } from '@tauri-apps/api/event';

type Security = { symbol: string; name: string; kind: 'stock' | 'index' };
type Catalog = { items: Security[]; updated_at: number; source: string; refreshing: boolean; error: string | null; progress?: string | null; session?: string | null };
const normalized = (value: string) => value.normalize('NFKC').replace(/\s/g, '').toUpperCase();
const marketName: Record<string, string> = { SH: '沪', SZ: '深', BJ: '北' };
const ROW_HEIGHT = 44;
function element<K extends keyof HTMLElementTagNameMap>(tag: K, className = '', text = '') {
  const node = document.createElement(tag); node.className = className; node.textContent = text; return node;
}

export function mountSecuritySearch(watched: () => Set<string>, changed: (selected: Security | undefined, hint: string) => void) {
  const session = crypto.randomUUID();
  const root = element('div', 'security-search');
  const field = element('input', 'security-query');
  field.type = 'text'; field.placeholder = '输入代码或名称'; field.autofocus = true;
  field.autocomplete = 'off'; field.spellcheck = false; field.maxLength = 64;
  field.setAttribute('aria-label', '搜索股票或指数代码、名称');
  field.setAttribute('role', 'combobox'); field.setAttribute('aria-autocomplete', 'list');
  field.setAttribute('aria-controls', 'security-results'); field.setAttribute('aria-expanded', 'false');
  const filters = element('div', 'security-filters');
  const tabs = element('div', 'exchange-tabs'); tabs.setAttribute('role', 'group'); tabs.setAttribute('aria-label', '按交易所过滤');
  const status = element('span', 'security-catalog-status');
  status.setAttribute('role', 'status');
  status.setAttribute('aria-live', 'polite');
  const retry = element('button', 'security-retry', '刷新数据源'); retry.type = 'button'; retry.disabled = true;
  const stateActions = element('div', 'security-catalog-actions'); stateActions.append(status, retry);
  const failure = element('p', 'security-catalog-error'); failure.hidden = true;
  const list = element('div', 'security-results'); list.id = 'security-results'; list.hidden = true;
  list.setAttribute('role', 'listbox'); list.setAttribute('aria-label', '全部匹配证券');
  const spacer = element('div', 'security-results-spacer'); spacer.setAttribute('aria-hidden', 'true'); list.append(spacer);
  const empty = element('p', 'security-empty'); empty.hidden = true;
  filters.append(tabs); root.append(field, filters, stateActions, failure, list, empty);
  let catalog: Catalog = { items: [], updated_at: 0, source: '', refreshing: false, error: null };
  let loading = true, initialized = false;
  let prepared: { item: Security; name: string }[] = [];
  let matches: Security[] = [], active = -1, exchange = '', composing = false, disposed = false, frame = 0;
  let unlisten: UnlistenFn | undefined, stopProgress: UnlistenFn | undefined;
  const tabButtons = new Map<string, HTMLButtonElement>();

  function selected() {
    const item = matches[active];
    return item && !watched().has(item.symbol) ? item : undefined;
  }
  function announce() {
    const item = matches[active], query = field.value.trim();
    let hint = !query ? '输入代码或名称，搜索股票和指数'
      : !matches.length ? (catalog.refreshing ? '目录更新中，可继续输入' : '试试证券简称或部分代码')
        : `${matches.length.toLocaleString('zh-CN')} 个匹配` + (item ? ` · ${item.name}${watched().has(item.symbol) ? '已添加' : '，回车添加'}` : '，请选择');
    if (!catalog.items.length) hint = loading ? '正在读取证券列表缓存' : catalog.refreshing ? '正在下载证券列表' : '请点击刷新数据源，下载证券列表';
    changed(selected(), hint);
  }
  function renderRows() {
    frame = 0;
    if (disposed) return;
    const first = Math.max(0, Math.floor(list.scrollTop / ROW_HEIGHT) - 3);
    const end = Math.min(matches.length, first + Math.ceil((list.clientHeight || 132) / ROW_HEIGHT) + 6);
    const indexes = new Set(Array.from({ length: Math.max(0, end - first) }, (_, index) => first + index));
    // Keep the active descendant in the DOM even when the pointer scrolls away.
    if (active >= 0) indexes.add(active);
    const fragment = document.createDocumentFragment(), added = watched();
    for (const index of indexes) {
      const item = matches[index]; if (!item) continue;
      const row = element('div', 'security-result'); row.id = 'security-result-' + index;
      row.style.top = index * ROW_HEIGHT + 'px'; row.setAttribute('role', 'option');
      row.setAttribute('aria-selected', String(index === active));
      row.setAttribute('aria-posinset', String(index + 1)); row.setAttribute('aria-setsize', String(matches.length));
      row.setAttribute('aria-disabled', String(added.has(item.symbol)));
      const identity = element('div', 'security-result-identity');
      identity.append(element('strong', '', item.name), element('span', '', item.symbol));
      const badge = `${marketName[item.symbol.slice(0, 2)] || ''} · ${item.kind === 'index' ? '指数' : '股票'}`;
      row.append(identity, element('span', 'security-result-kind', added.has(item.symbol) ? '已添加' : badge));
      row.title = `${item.name} ${item.symbol} ${badge}${added.has(item.symbol) ? '（已添加）' : ''}`;
      row.addEventListener('pointerdown', event => { event.preventDefault(); });
      row.addEventListener('click', () => { active = index; renderRows(); announce(); field.focus({ preventScroll: true }); });
      fragment.append(row);
    }
    for (const row of list.querySelectorAll('.security-result')) row.remove();
    list.append(fragment);
    if (active >= 0) field.setAttribute('aria-activedescendant', 'security-result-' + active);
    else field.removeAttribute('aria-activedescendant');
  }
  function scheduleRows() { if (!frame) frame = requestAnimationFrame(renderRows); }
  function renderStatus() {
    const count = catalog.items.length.toLocaleString('zh-CN');
    status.textContent = loading ? '正在读取缓存…' : catalog.refreshing ? catalog.progress || '准备下载证券列表…'
      : catalog.error ? (catalog.items.length ? count + ' 项 · 刷新失败' : '下载失败')
      : catalog.items.length ? count + ' 项' : '尚未下载证券列表';
    status.title = [catalog.source, catalog.updated_at ? new Date(catalog.updated_at * 1000).toLocaleString('zh-CN') : '', catalog.error || ''].filter(Boolean).join(' · ');
    retry.disabled = loading || catalog.refreshing;
    retry.textContent = catalog.refreshing ? '刷新中…' : '刷新数据源';
    root.setAttribute('aria-busy', String(loading || catalog.refreshing));
    failure.hidden = !catalog.error;
    failure.textContent = catalog.error || '';
    failure.title = catalog.error || '';
  }
  function filter(keepSelection = false) {
    const previous = keepSelection ? matches[active]?.symbol : undefined;
    const query = normalized(field.value).replace(/^(\d{6})\.(SH|SZ|BJ)$/, '$2$1');
    matches = query ? prepared.filter(({ item, name }) => (!exchange || item.symbol.startsWith(exchange))
      && (item.symbol.includes(query) || name.includes(query))).map(({ item }) => item) : [];
    matches.sort((left, right) => {
      const rank = (item: Security) => item.symbol === query || item.symbol.slice(2) === query || normalized(item.name) === query ? 0 : 1;
      return rank(left) - rank(right) || left.symbol.localeCompare(right.symbol);
    });
    active = previous ? matches.findIndex(item => item.symbol === previous) : -1;
    if (active < 0) active = matches.length ? 0 : -1;
    list.scrollTop = 0; spacer.style.height = matches.length * ROW_HEIGHT + 'px';
    list.hidden = matches.length === 0;
    field.setAttribute('aria-expanded', String(matches.length > 0));
    empty.hidden = matches.length > 0;
    empty.textContent = !query && catalog.items.length ? '输入代码或名称，即时查看匹配结果。'
      : catalog.refreshing ? '正在更新证券目录，已加载的证券可先搜索。' : !catalog.items.length
      ? loading ? '正在读取证券列表缓存…' : '首次使用请点击“刷新数据源”下载证券列表。' : '未找到匹配证券，试试简称、部分代码或切换到“全部”。';
    renderStatus();
    renderRows(); scheduleRows(); announce();
  }
  function receive(data: Catalog) {
    if (disposed || (data.session && data.session !== session)) return;
    loading = false;
    catalog = data;
    prepared = data.items.map(item => ({ item, name: normalized(item.name) }));
    filter(true);
  }
  for (const [key, label] of [['', '全部'], ['SH', '沪'], ['SZ', '深'], ['BJ', '北']]) {
    const tab = element('button', 'exchange-tab', label); tab.type = 'button';
    tab.setAttribute('aria-pressed', String(key === exchange));
    tab.addEventListener('click', () => {
      exchange = key; for (const [value, button] of tabButtons) button.setAttribute('aria-pressed', String(value === key));
      filter(); field.focus({ preventScroll: true });
    });
    tabButtons.set(key, tab); tabs.append(tab);
  }
  field.addEventListener('compositionstart', () => { composing = true; });
  field.addEventListener('compositionend', () => { composing = false; filter(); });
  field.addEventListener('input', () => { if (!composing) filter(); });
  field.addEventListener('keydown', event => {
    if (composing || event.isComposing || !matches.length) return;
    if (event.key === 'ArrowDown') active = Math.min(matches.length - 1, active + 1);
    else if (event.key === 'ArrowUp') active = Math.max(0, active - 1);
    else return;
    event.preventDefault();
    const top = active * ROW_HEIGHT;
    if (top < list.scrollTop) list.scrollTop = top;
    else if (top + ROW_HEIGHT > list.scrollTop + list.clientHeight) list.scrollTop = top + ROW_HEIGHT - list.clientHeight;
    renderRows(); announce();
  });
  list.addEventListener('scroll', scheduleRows, { passive: true });
  retry.addEventListener('click', () => {
    if (loading || catalog.refreshing) return;
    receive({ ...catalog, refreshing: true, error: null, progress: '准备下载证券列表…' });
    void invoke<Catalog>('refresh_security_catalog', { session }).then(receive, reason => {
      receive({ ...catalog, refreshing: false, error: String(reason) });
    });
  });
  const resize = new ResizeObserver(scheduleRows); resize.observe(list);
  void (async () => {
    try {
      // Subscribe before reading so completion during dialog creation is seen.
      let events = 0;
      const stop = await listen<Catalog>('newsx:securities', event => { if (event.payload.session === session) { events++; receive(event.payload); } });
      if (disposed) { stop(); return; }
      unlisten = stop;
      const stopUpdates = await listen<{ progress: string; session: string }>('newsx:securities-progress', event => {
        if (!disposed && event.payload.session === session && catalog.refreshing) { catalog.progress = event.payload.progress; renderStatus(); }
      });
      if (disposed) { stopUpdates(); return; }
      stopProgress = stopUpdates;
      const version = events;
      const snapshot = await invoke<Catalog>('security_catalog', { session });
      initialized = true;
      if (disposed) { await invoke('release_security_catalog', { session }); return; }
      if (events === version) receive(snapshot);
    } catch (reason) {
      receive({ ...catalog, refreshing: false, error: String(reason) });
    }
  })();
  // The initial change callback runs after the caller has mounted its controls.
  queueMicrotask(() => { if (!disposed) filter(); });
  return { element: root, selected, dispose: () => {
    if (disposed) return;
    disposed = true; unlisten?.(); stopProgress?.(); resize.disconnect(); cancelAnimationFrame(frame);
    catalog = { items: [], updated_at: 0, source: '', refreshing: false, error: null };
    prepared = []; matches = []; active = -1;
    list.replaceChildren(); root.replaceChildren();
    if (initialized) void invoke('release_security_catalog', { session }).catch(console.error);
  } };
}
