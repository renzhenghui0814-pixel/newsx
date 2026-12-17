// Mobile topic statistics use separate cards outside the normal feed styles.
(() => {
  if (location.hostname !== 'm.weibo.cn') return;
  const c = window.__newsxTheme;
  function install() {
    if (!document.documentElement) return;
    let style = document.getElementById('newsx-topic-cards');
    if (!style) {
      style = document.createElement('style');
      style.id = 'newsx-topic-cards';
      (document.head || document.documentElement).appendChild(style);
    }
    const css = `
      html body [data-nx-card] {
        background-image:none!important;
        background-color:${c.surface}!important;color:${c.fg}!important;
        border-color:${c.border}!important;
      }
      html body [data-nx-card] :is(div,section,header,ul,li,p,span,strong,h1,h2,h3,h4,em,button) {
        color:${c.secondary}!important;border-color:${c.border}!important;
      }
      html body [data-nx-card] [data-nx-surface] {background-color:${c.surface}!important;}
      html body [data-nx-card] :is([data-nx-heading],strong,b,h2,h3,[class*="num" i]) {
        color:${c.fg}!important;
      }
      html body [data-nx-card] :is(a,a span) {color:${c.link}!important;}
      html body [data-nx-card] [data-nx-periods] {background-color:${c.bg}!important;}
      html body [data-nx-card] [data-nx-periods] :is(div,span,li,button) {
        background-color:transparent!important;box-shadow:none!important;
      }
      html body [data-nx-card] [data-nx-periods] :is(.cur,.active,.selected,[class*="active" i],[aria-selected="true"],[class*="select" i]) {
        background-color:${c.raised}!important;color:${c.link}!important;
      }
      html body [data-nx-card] :is([data-nx-rule],hr) {background-color:${c.border}!important;}
    `;
    if (style.textContent !== css) style.textContent = css;
  }
  install();
  if (window.__nxCardWatcher) return;
  const heading = /^(数据总览|数据概览|主持人|发布媒体|话题分类|热搜记录|热搜规则|话题详情|话题数据|热度趋势)$/;
  const skip = 'script,style,video,canvas,.weibo-text,.pswp,.m-video-player';
  const bright = value => {
    const m = /^rgba?\((\d+),\s*(\d+),\s*(\d+)/.exec(value);
    return m && Math.min(+m[1],+m[2],+m[3]) >= 220;
  };
  function mark(label) {
    if (label.closest(skip)) return;
    let card = label.closest('[data-nx-card]');
    if (!card) {
      let candidate;
      for (let el = label, i = 0; el && i < 10; el = el.parentElement, i++) {
        if (el.matches('body,html,#app,.m-page-group,.m-container')) break;
        const s = getComputedStyle(el);
        if (el.offsetWidth < 190 || el.offsetHeight < 42) continue;
        if (bright(s.backgroundColor) || s.backgroundImage.includes('gradient(')) candidate = el;
        if (parseFloat(s.borderTopLeftRadius) >= 5 && (candidate || s.backgroundColor !== 'rgba(0, 0, 0, 0)')) {
          candidate = el;
          break;
        }
        if (candidate && el.offsetHeight > 450) break;
      }
      card = candidate;
      if (!card) return;
      card.dataset.nxCard = '';
    }
    label.dataset.nxHeading = '';
    if (card.dataset.nxScanned) return;
    card.dataset.nxScanned = '1';
    for (const el of card.querySelectorAll('div,section,header,ul,li,button,span')) {
      if (el.closest(skip)) continue;
      const text = el.textContent.replace(/\s/g,'');
      if (text === '全部24小时30天' && el.children.length >= 2) el.dataset.nxPeriods = '';
      if (bright(getComputedStyle(el).backgroundColor)) {
        if (el.offsetHeight > 0 && el.offsetHeight <= 2) el.dataset.nxRule = '';
        else if (el.offsetWidth >= 32) el.dataset.nxSurface = '';
      }
    }
  }
  function scan(root) {
    if (!root.isConnected) return;
    if (root.nodeType === 3) {
      if (root.parentElement && heading.test(root.data.trim())) mark(root.parentElement);
      return;
    }
    if (root.nodeType !== 1 || root.matches(skip)) return;
    const walker = document.createTreeWalker(root,NodeFilter.SHOW_TEXT);
    let node;
    while ((node=walker.nextNode())) {
      if (node.length < 24 && heading.test(node.data.trim())) mark(node.parentElement);
    }
  }
  const pending = new Set();
  let frame = 0;
  function flush() {
    frame = 0;
    for (const node of pending) {
      if (!pending.has(node.parentNode)) scan(node);
    }
    pending.clear();
  }
  window.__nxCardWatcher = new MutationObserver(records => {
    for (const record of records) {
      if (record.type === 'characterData') pending.add(record.target);
      else for (const node of record.addedNodes) pending.add(node);
    }
    if (pending.size && !frame) frame=requestAnimationFrame(flush);
  });
  window.__nxCardWatcher.observe(document,{subtree:true,childList:true,characterData:true});
  if (document.body) scan(document.body);
  else document.addEventListener('DOMContentLoaded',()=>{ install(); scan(document.body); },{once:true});
})();
