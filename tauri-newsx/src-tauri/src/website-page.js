(() => {
  if (window !== window.top || !/^https?:$/.test(location.protocol)) return;
  let style = document.getElementById('newsx-scroll-style');
  if (!style && document.documentElement) {
    style = document.createElement('style');
    style.id = 'newsx-scroll-style';
    style.textContent = '*{scrollbar-width:none!important}::-webkit-scrollbar{display:none!important;width:0!important;height:0!important}';
    (document.head || document.documentElement).appendChild(style);
  }
  if (window.__newsxPage) { window.__newsxPage.report(true); return; }
  let hovered = false, queued = false, pending = false, last = '', activeScroller, contentReady = false;
  const loadingLayer = ready => {
    let layer = document.getElementById('newsx-loading-layer');
    if (ready) { layer?.remove(); return; }
    if (!document.documentElement || layer) return;
    if (!layer) {
      layer = document.createElement('div');
      layer.id = 'newsx-loading-layer';
      layer.setAttribute('role', 'status');
      layer.className = 'website-loader';
      const deck = document.createElement('div');
      deck.className = 'loading-deck';
      deck.setAttribute('aria-hidden', 'true');
      for(let i=0;i<3;i++) {
        const card=document.createElement('div'); card.className='loading-news';
        const mark=document.createElement('span'); mark.className='loading-news-mark'; mark.textContent='N';
        card.append(mark,document.createElement('i'),document.createElement('i')); deck.appendChild(card);
      }
      const title=document.createElement('strong'); title.textContent='正在打开官方网页…';
      const caption=document.createElement('span'); caption.className='muted';
      caption.textContent='下一站，'+(location.hostname.includes('xiaohongshu')?'小红书':location.hostname.includes('cls.cn')?'财联社':'微博');
      layer.append(deck,title,caption);
      document.documentElement.appendChild(layer);
    }
    const c=window.__newsxTheme;
    for(const [key,value] of Object.entries({canvas:c.bg,card:c.surface,text:c.fg,secondary:c.secondary,divider:c.border,accent:c.link})) layer.style.setProperty('--'+key,value);
    Object.assign(layer.style, {position:'fixed',inset:'0',zIndex:'2147483647',display:'grid',alignContent:'center',justifyItems:'center',background:window.__newsxTheme.bg,color:window.__newsxTheme.secondary,font:'14px "Segoe UI","Microsoft YaHei UI",sans-serif'});
  };
  const started = Date.now();
  let lastScan = 0;
  const scroller = () => {
    const root = document.scrollingElement || document.documentElement;
    if (!root) return null;
    const scrollable = item => item && item.clientHeight > 0 && item.scrollHeight > item.clientHeight + 1;
    if (scrollable(activeScroller) && activeScroller.isConnected) return activeScroller;
    if (scrollable(root) && !/hidden|clip/.test(getComputedStyle(root).overflowY)
        && (!document.body || !/hidden|clip/.test(getComputedStyle(document.body).overflowY))) return root;
    // Bound discovery work while the site's SPA is building its first screen.
    if (performance.now() - lastScan < 500) return activeScroller?.isConnected ? activeScroller : root;
    lastScan = performance.now();
    let best = root, area = 0, count = 0;
    const walker = document.createTreeWalker(document.body || root, NodeFilter.SHOW_ELEMENT);
    for (let item = walker.nextNode(); item && count++ < 1500; item = walker.nextNode()) {
      if (item.clientHeight < innerHeight * .4 || item.scrollHeight <= item.clientHeight + 1 || !/auto|scroll/.test(getComputedStyle(item).overflowY)) continue;
      const bounds = item.getBoundingClientRect(), size = bounds.width * bounds.height;
      if (size > area) { best = item; area = size; }
    }
    activeScroller = best;
    return best;
  };
  const readable = () => {
    if (!document.body) return false;
    const weibo = /(^|\.)weibo\.(cn|com)$/.test(location.hostname);
    const selectors = weibo ? '.weibo-text,.card-main a[href],.card-main .m-text-box,.empty-failed,.m-tips:not(:has(.m-loading)),form input'
      : '.note-item,.login-container,.login-mask,.captcha-container,.error-page,[role="dialog"],form input';
    if ([...document.querySelectorAll(selectors)].some(item => item.getBoundingClientRect().height > 0 && getComputedStyle(item).visibility !== 'hidden')) return true;
    // A usable shell is enough; do not add a fixed delay to an already interactive page.
    return document.readyState !== 'loading' && (document.body.innerText || '').replace('正在打开官方网页…', '').trim().length > 80;
  };
  const snapshot = () => {
    const view = scroller();
    if (!view) return null;
    const ready = !pending && (contentReady || readable());
    if(ready) contentReady=true;
    loadingLayer(ready);
    return {kind:'newsx:page', url:location.href, sampledAt:performance.timeOrigin + performance.now(), ready, top:Math.max(0,view.scrollTop), height:view.clientHeight, total:view.scrollHeight, hovered};
  };
  const report = (force = false) => {
    const state = snapshot();
    if (!state) return;
    const { sampledAt, ...signature } = state;
    const json = JSON.stringify(signature);
    if (force || json !== last) { last = json; window.chrome?.webview?.postMessage(state); }
  };
  const schedule = () => {
    if (queued) return; queued = true;
    requestAnimationFrame(() => { queued = false; report(); });
  };
  window.__newsxPage = {report, snapshot, navigationComplete: () => { pending=false; report(true); }, loading: () => { pending=true; contentReady=false; loadingLayer(false); }, scrollTo: value => { const view = scroller(); if(view) view.scrollTop = value; schedule(); }};
  document.addEventListener('scroll', event => {
    if(event.target instanceof Element && event.target.clientHeight > innerHeight * .4) activeScroller=event.target;
    schedule();
  }, {capture:true, passive:true});
  document.addEventListener('pointermove', () => { if(!hovered) { hovered=true; schedule(); } }, {passive:true});
  document.addEventListener('pointerout', event => { if(!event.relatedTarget) { hovered=false; schedule(); } });
  window.addEventListener('resize', schedule);
  document.addEventListener('DOMContentLoaded', schedule, {once:true});
  new MutationObserver(schedule).observe(document, {childList:true, subtree:true, characterData:true});
  const resize = new ResizeObserver(schedule);
  if(document.documentElement) resize.observe(document.documentElement);
  const timer = setInterval(() => { report(); if(contentReady || Date.now()-started>20000) clearInterval(timer); }, 250);
  report();
})();
