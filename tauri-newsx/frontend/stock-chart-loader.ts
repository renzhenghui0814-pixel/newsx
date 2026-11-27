type ChartModule = typeof import('./stock-chart');
type Chart = ReturnType<ChartModule['mountStockChart']>;
let loaded: ChartModule | undefined;

export function releaseStockChartMemory() { loaded?.releaseStockChartMemory(); }

// Keep the synchronous page layout while loading the chart bundle only when
// a quote page is opened. A page closed during import must never mount a chart.
export function mountStockChart(symbol: string, active: () => boolean, source: () => string) {
  const element = document.createElement('section'); element.className = 'stock-chart';
  element.setAttribute('aria-label', '分时与K线'); element.setAttribute('aria-busy', 'true');
  const viewport = document.createElement('div'); viewport.className = 'chart-viewport';
  const loading = document.createElement('div'); loading.className = 'chart-initial';
  loading.textContent = '正在加载图表组件…'; viewport.append(loading); element.append(viewport);
  const toolbar = document.createElement('div'); toolbar.className = 'chart-toolbar';
  const status = document.createElement('div'); status.className = 'quote-load-status';
  status.setAttribute('role', 'status'); status.textContent = '正在加载图表…';
  let disposed = false, chart: Chart | undefined;
  async function load() {
    try {
      const module = await import('./stock-chart'); loaded = module;
      if (disposed || !active()) return;
      chart = module.mountStockChart(symbol, active, source);
      for (const button of viewport.querySelectorAll('.remove-stock')) chart.viewport.append(button);
      element.replaceWith(chart.element); toolbar.replaceWith(chart.toolbar); status.replaceWith(chart.status);
    } catch (reason) {
      if (disposed) return;
      element.setAttribute('aria-busy', 'false'); loading.textContent = '图表组件加载失败';
      status.textContent = ''; status.title = String(reason);
      const retry = document.createElement('button'); retry.type = 'button'; retry.textContent = '重新加载图表';
      retry.addEventListener('click', () => { retry.disabled = true; status.textContent = '正在加载图表…'; void load(); });
      status.append(retry);
    }
  }
  void load();
  return {
    get element() { return chart?.element || element; },
    get viewport() { return chart?.viewport || viewport; },
    get toolbar() { return chart?.toolbar || toolbar; },
    get status() { return chart?.status || status; },
    refresh: () => chart?.refresh(),
    dispose: () => { disposed = true; chart?.dispose(); chart = undefined; },
  };
}
