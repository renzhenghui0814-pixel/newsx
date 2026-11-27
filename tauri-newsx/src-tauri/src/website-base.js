(() => {
  const host=location.hostname;
  const weibo=/(^|\.)weibo\.(cn|com)$/.test(host) || /(^|\.)sina\.com\.cn$/.test(host);
  const xhs=/(^|\.)xiaohongshu\.com$/.test(host);
  const cls=/(^|\.)cls\.cn$/.test(host);
  if(!weibo && !xhs && !cls) return;
  const apply=()=>{
    if(!document.documentElement) return false;
    const c=window.__newsxTheme, root=document.documentElement;
    root.style.colorScheme=c.dark?'dark':'light';
    let style=document.getElementById('newsx-base-theme');
    if(!style){style=document.createElement('style');style.id='newsx-base-theme';root.appendChild(style);}
    let css=`:root{color-scheme:${c.dark?'dark':'light'}!important}html,body,#app,.m-container,.m-page-group{background:${c.bg}!important;color:${c.fg}!important}.lite-page-wrap,.lite-page-list,.lite-msg,.lite-page-comment{background-color:${c.surface}!important;color:${c.fg}!important}.lite-topbar,.lite-page-tab,.lite-botbar,.lite-page-editor{background-color:${c.raised}!important;color:${c.fg}!important}`;
    if(xhs){
      root.setAttribute('data-theme',c.dark?'dark':'light');
      root.classList.toggle('dark',c.dark);
      css+=`:root,body,[data-theme]{--color-white:${c.surface}!important;--color-background:${c.bg}!important;--color-active-background:${c.raised}!important;--color-active-background-secondary:${c.raised}!important;--color-main:${c.fg}!important;--color-primary-label:${c.fg}!important;--color-secondary-label:${c.secondary}!important;--color-tertiary-label:${c.secondary}!important;--color-border:${c.border}!important;--color-shadow-border:${c.border}!important;--color-link:${c.link}!important;}
      :is(.main-container,.main-content,.feeds-page,.note-container,.note-content,.interaction-container,.login-container,.login-mask .login-container,.side-bar,.search-input,.search-input-container,.header-container){background-color:${c.surface}!important;color:${c.fg}!important;border-color:${c.border}!important;}
      :is(.note-text,.note-content .title,.note-content .desc,.comment-item .content,.user-name,.channel,.search-input input){color:${c.fg}!important;}
      :is(.note-content .date,.comment-item .date,.comment-item .user-name,.count){color:${c.secondary}!important;}`;
    }
    if(cls) css+=`:is(.wrap,.main,.main-content,.content,.article,.article-content,.detail-content,.telegraph-content,.telegraph-list,.telegraph-item,.header){background-color:${c.surface}!important;color:${c.fg}!important;border-color:${c.border}!important;}
      :is(.article-title,.article-content p,.detail-content p,.telegraph-content,.telegraph-content a,h1,h2,h3){color:${c.fg}!important;}
      :is(.article-time,.article-source,.telegraph-time,.time,.source){color:${c.secondary}!important;}a{color:${c.link};}`;
    if(style.textContent!==css)style.textContent=css;
    let loading=document.getElementById('newsx-loading-style');
    if(!loading){loading=document.createElement('style');loading.id='newsx-loading-style';root.appendChild(loading);}
    if(loading.textContent!==window.__newsxLoadingCss)loading.textContent=window.__newsxLoadingCss;
    return true;
  };
  if(!apply()){
    const observer=new MutationObserver(()=>{if(apply())observer.disconnect();});
    observer.observe(document,{childList:true,subtree:true});
  }
})();
