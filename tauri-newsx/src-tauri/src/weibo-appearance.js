(()=>{
      if(!/(^|\.)weibo\.(cn|com)$/.test(location.hostname) && !/(^|\.)sina\.com\.cn$/.test(location.hostname)) return true;
      window.__newsxAppearance=window.__newsxTheme;
      if(!window.__newsxApplyAppearance){
        const normal=s=>(s||'').replace(/[\s‹〈←<]/g,'').trim();
        const isStatus=()=>location.hostname==='m.weibo.cn' && /^\/(detail|status)\/[^/]+/.test(location.pathname);
        window.__newsxApplyAppearance=()=>{
          if(!document.documentElement) return;
          const c=window.__newsxAppearance;
          const loginPage=c.loginOnly && ['passport.weibo.com','passport.weibo.cn','login.sina.com.cn'].includes(location.hostname);
          // The sign-in site's dark variants depend on the .dark class.
          if(loginPage) document.documentElement.classList.toggle('dark',c.dark);
          const cacheKey=JSON.stringify(c)+':'+loginPage;
          let css=window.__newsxCssCache?.key===cacheKey ? window.__newsxCssCache.css : null;
          if(css===null){
          css=loginPage ? `
            :root{color-scheme:${c.dark?'dark':'light'};}
            html,html :is(body,#app,.bg-card,.bg-white){
              background-color:${c.bg}!important;color:${c.fg};}
            html :is(.bg-cardin,.bg-white95){background-color:${c.raised}!important;}
            html :is(.text-main,.text-darkGray,ul a.border-brand,#dropdownDefaultButton){
              color:${c.fg}!important;}
            html :is(.text-mainb,.text-sub,ul a.inline-block:not(.border-brand)){
              color:${c.secondary}!important;}
            html .text-disabled{color:#929292!important;}
            html .text-alink{color:${c.link}!important;}
            html .text-red{color:#ffadac!important;}
            html :is(.border-line,.border-lineb,.border-input){border-color:${c.border}!important;}
            html form input.border-input{
              background-color:${c.raised}!important;color:${c.fg}!important;
              border:1px solid ${c.border};border-radius:8px;}
            html form input.border-input::placeholder{color:${c.secondary}!important;}
            html form input.border-input:not([class~="pl-20"]){padding-inline-start:12px;}
            html #dropdownDefaultButton{margin-inline-start:12px;}
            html form .w-25.justify-end{padding-inline-end:12px;}
            html :is(a,button,input):focus-visible{outline:2px solid ${c.link}!important;outline-offset:2px;}
            html form input.border-input:focus-visible{outline-offset:-2px;}
            html button.bg-brand{
              background-color:#ffb46a!important;color:#2b1a0c!important;font-weight:600;}
            html button.bg-brand:is(:hover,:active){background-color:#ffc591!important;}
            html .border-brand{border-color:#ffb46a!important;}
            html .text-brand{color:#ffb46a!important;}
            html input[type=checkbox]{accent-color:#ffb46a;}
            html img[class~="h-4.5"]{
              background-color:#eeeeee;box-sizing:content-box;border-radius:6px;padding:4px 7px;}
            html .w-45.h-45.p-5:has(>img){background-color:white;border-radius:8px;}
          ` : `:root{color-scheme:${c.dark?'dark':'light'}!important;
              --m-card-background:${c.surface};--m-card-background-alpha:transparent;
              --m-content-text:${c.fg};--m-subtitle-text:${c.secondary};
              --m-attachment-text:${c.secondary};--m-link-text:${c.link};--m-border-color:${c.border};}
            html,body,#app,.m-container,.m-page-group{background-color:${c.bg}!important;color:${c.fg}!important;}
            .m-panel,.card,.card-wrap,.lite-page-wrap,.lite-page-editor{
              background-color:${c.surface}!important;color:${c.fg}!important;border-color:${c.border}!important;}
            .card11,.m-top-nav,.m-nav-main,.m-nav-sub,.m-tab-bar,.m-bottom-bar{
              background-color:${c.raised}!important;background-image:none!important;
              color:${c.fg}!important;border-color:${c.border}!important;}
            .card-main,.card-list,.m-card-list,.m-item-box,.m-text-box,.m-box,.card-title,.m-toolbar,.m-tab{
              background-color:transparent!important;border-color:${c.border}!important;}
            .weibo-text,.weibo-text p,.m-text-box,.card-title,.card h1,.card h2,.card h3,.card h4,
            .card h5,.card .m-text-cut,.card-title a,.card-title span,.m-text-box>a,.m-text-box>span{
              color:${c.fg}!important;}
            .weibo-text a,.weibo-text a span,.card h1 a,.card h2 a,.card h3 a{color:${c.link}!important;}
            .time,.m-text-box h4,.m-text-box .time,.m-text-box h4 a,.m-text-box h4 span,
            .m-toolbar,.m-toolbar a,.m-toolbar span,.m-toolbar .m-font,.m-tab a,.m-nav-sub a,
            .m-tab .m-text-cut,.m-bottom-bar a,.m-bottom-bar span{color:${c.secondary}!important;}
            .m-tab .m-cur,.m-tab .m-cur a,.m-nav-sub .m-cur{color:${c.link}!important;}
            .m-nav-sub:before,.m-nav-sub:after,.m-nav-sub .m-nav-left,.m-nav-sub .m-nav-right{
              background-image:none!important;background-color:${c.raised}!important;}
            .card:before,.card:after,.m-panel:before,.m-panel:after,.m-toolbar:before,.m-toolbar:after,
            .m-toolbar li,.m-toolbar li:before,.m-toolbar li:after{
              border-color:${c.border}!important;}
            html,body,#app,.m-container,.m-page-group,[data-newsx-page-scroll]{
              background-image:none!important;box-shadow:none!important;}
            *{scrollbar-width:auto!important;scrollbar-color:auto!important;}
            ::-webkit-scrollbar{width:5px;height:5px;}
            ::-webkit-scrollbar-track,::-webkit-scrollbar-corner{background:transparent;}
            ::-webkit-scrollbar-thumb{background:${c.border};border-radius:5px;}
            ::-webkit-scrollbar-thumb:hover{background:${c.secondary};}
            ::-webkit-scrollbar-button{display:none;width:0;height:0;}
            input,textarea,select{color:${c.fg}!important;background-color:${c.surface}!important;}
            [data-newsx-topic-summary],[data-newsx-topic-summary] :is(h1,h2,h3,h4,h5,p,span,a,div,strong){
              color:${c.fg}!important;}
            [data-newsx-topic-summary] [data-newsx-topic-meta],
            [data-newsx-topic-summary] [data-newsx-topic-meta] *{color:${c.secondary}!important;}
            [data-newsx-topic-tabs],[data-newsx-topic-tabs] :is(a,span,div,li,button){
              color:${c.secondary}!important;background-color:transparent!important;background-image:none!important;
              border-color:${c.border}!important;box-shadow:none!important;}
            [data-newsx-topic-tabs]{background-color:${c.raised}!important;}
            [data-newsx-topic-tabs] :is(.m-cur,.cur,.active,.current,.selected,[aria-selected="true"]),
            [data-newsx-topic-tabs] :is(.m-cur,.cur,.active,.current,.selected,[aria-selected="true"]) *,
            [data-newsx-topic-tabs] [data-newsx-tab-label="综合"]{color:${c.fg}!important;}
            [data-newsx-topic-tabs] *:before,[data-newsx-topic-tabs] *:after{background-image:none!important;}
            [data-newsx-tabs-fade]:before,[data-newsx-tabs-fade]:after{
              background:transparent!important;box-shadow:none!important;}
            .m-ctrl-box,.m-ctrl-box *{color:${c.secondary}!important;border-color:${c.border}!important;}
            .m-ctrl-box,.m-ctrl-box:before,.m-ctrl-box:after,.m-ctrl-box *:before,.m-ctrl-box *:after,
            .m-toolbar *,.m-toolbar *:before,.m-toolbar *:after{
              border-color:${c.border}!important;box-shadow:none!important;}
            .line-top:before,.line-bottom:after,.line-left:before,.line-right:after{
              border-color:${c.border}!important;background-color:${c.border}!important;}
            hr{border-color:${c.border}!important;background-color:${c.border}!important;}
          `;
          if(!loginPage) css+=`
            /* Static pane rules cover the frame before loading text exists.
               They do not depend on route markers or MutationObserver timing. */
            :is(.lite-page-list,.lite-page-comment,.lite-page-repost,.lite-page-like,.lite-page-forward),
            :is(.lite-page-list,.lite-page-comment,.lite-page-repost,.lite-page-like,.lite-page-forward)
              > :is(div,section,ul):not(:is(.pswp,[class*="video" i],[class*="viewer" i])),
            :is(.lite-page-list,.lite-page-comment,.lite-page-repost,.lite-page-like,.lite-page-forward)
              > :is(div,section,ul):not(:is(.pswp,[class*="video" i],[class*="viewer" i]))
              > :is(div,section,ul):not(:is(.pswp,[class*="video" i],[class*="viewer" i])){
              background-color:${c.surface}!important;border-color:${c.border}!important;}
            [data-newsx-empty-state],
            :is(.lite-page-list,.lite-page-comment,.lite-page-repost,.lite-page-like,.lite-page-forward)
              :is(.empty,.empty-bg,.empty-page,.empty-list,.empty-box,.empty-content,.empty-container,.empty-text,.m-empty,.no-data,.no-result,
                  .loading,.loading-bg,.loading-box,.loading-wrap,.loading-container,.m-loading-wrap,.lite-loading,.lite-page-loading,.lite-page-empty){
              background-color:${c.surface}!important;background-image:none!important;
              color:${c.secondary}!important;border-color:${c.border}!important;}
            [data-newsx-empty-state] :is(p,span,div){color:${c.secondary}!important;}
            [data-newsx-empty-state] :is(a,button){color:${c.link}!important;}
          `;
          css+=`[data-newsx-ad],.ad-wrap,[class~="ad-card"],[class~="ad-wrap"],[data-ad-id]{display:none!important;}`;
          if(c.hideBack) css+=`
            :is(.lite-topbar,.lite-page-tab,.lite-botbar,.lite-page-editor){
              background-color:${c.raised}!important;color:${c.fg}!important;
              border-color:${c.border}!important;border-image:none!important;box-shadow:none!important;}
            .lite-page-top :is(.nav-main,.nav-main h3,.m-font){
              color:${c.fg}!important;}
            .lite-page-top .nav-main{background:transparent!important;}
            .lite-page-tab{color:${c.secondary}!important;box-shadow:0 1px 0 ${c.border}!important;}
            .lite-page-tab :is(.tab-item,a){color:inherit!important;}
            .lite-page-tab :is(.cur,.active,[aria-selected="true"]){color:${c.fg}!important;}
            .lite-page-tab .cur em{border-color:${c.link}!important;}
            :is(.lite-page-list,.lite-msg,.lite-page-comment){
              background-color:${c.surface}!important;color:${c.fg}!important;
              border-color:${c.border}!important;border-image:none!important;}
            .lite-page-list .cmt-sub-txt{
              background-color:${c.raised}!important;color:${c.fg}!important;}
            .lite-page-list .cmt-sub-txt *{color:${c.fg}!important;}
            :is(.lite-bot,.lite-bot .lite-iconf,.lite-time,.lite-page-editor .lite-iconf,
                .lite-page-editor .focus,.lite-botbar .m-diy-btn,.lite-botbar .lite-iconf){color:${c.secondary}!important;}
            :is(.lite-bot-link,.lite-page-list .m-text-box a,
                .lite-page-list .m-text-box a span,.lite-page-list .cmt-sub-txt .total,.lite-page-list .cmt-sub-txt a,
                .lite-page-list .cmt-sub-txt a *,.lite-page-list .cmt-sub-txt .total *){color:${c.link}!important;}
            .lite-page-wrap .ad-wrap,
            .mv-toast:has(.m-loading){display:none!important;}
            [data-newsx-back-hidden],.m-top-bar,div:empty:has(+ .m-top-bar){display:none!important;}
            html,body{overflow-x:clip!important;}
            body{padding-top:0!important;}
            /* PageTabs and module-page-fragment toggle .fixed and a sibling
               placeholder on scroll. Keep only their outer nav in normal flow,
               hide that placeholder in both states, and retain the inner flex
               positioning used by the official horizontal tab strip. */
            .m-top-nav,.m-top-nav.fixed,.module-page-fragment,.module-page-fragment.fixed{
              position:relative!important;top:auto!important;left:auto!important;right:auto!important;
              bottom:auto!important;transform:none!important;}
            .m-top-nav{margin-bottom:0!important;}
            .m-top-nav-wrapper,.m-top-nav-wrapper.hide{display:none!important;height:0!important;}
            .m-top-nav .nav-main{position:relative!important;}
            .m-top-nav .nav-main:before,.m-top-nav .nav-plus:before,
            .lite-topbar.main-top .nav-main .inner-box:before,
            .lite-topbar.main-top .nav-main .inner-box:after{display:none!important;content:none!important;}
            .m-top-nav .scroll-box{scrollbar-width:none!important;}
            .m-top-nav .scroll-box::-webkit-scrollbar{display:none!important;width:0!important;height:0!important;}
            .m-top-nav,.m-ctrl-box{border-image:none!important;}
          `;
          window.__newsxCssCache={key:cacheKey,css};
          }
          let style=document.getElementById('newsx-appearance');
          if(!style){style=document.createElement('style');style.id='newsx-appearance';(document.head||document.documentElement).appendChild(style);}
          if(style.textContent!==css) style.textContent=css;
          const status=c.hideBack && isStatus();
          document.documentElement.toggleAttribute('data-newsx-status',status);
          if(status && document.body){
            // The three interaction tabs use separate empty-state wrappers and
            // different messages. Theme their surfaces, not the media viewers.
            const isNotice=text=>{
              const value=normal(text);
              if(!value || value.length>120)return false;
              return /博主.*开启防火墙|部分内容不展示/.test(value)
                || /(?:还没有|还没人|尚无|暂无|暂时没有).{0,12}(?:评论|转发|点赞|赞)|(?:评论|转发|点赞).{0,8}(?:为空|暂无|还没有)|抢沙发/.test(value);
            };
            for(const item of document.querySelectorAll('[data-newsx-empty-state]')){
              if(!isNotice(item.textContent))item.removeAttribute('data-newsx-empty-state');
            }
            const lists=[...document.querySelectorAll('.lite-page-list,.lite-page-comment,.lite-page-repost,.lite-page-like,.lite-page-forward')];
            const roots=lists.length ? lists.filter(item=>!lists.some(other=>other!==item && other.contains(item))) : [document.body];
            for(const root of roots){
              const walker=document.createTreeWalker(root,NodeFilter.SHOW_TEXT);
              let leaf,count=0;
              while((leaf=walker.nextNode()) && ++count<4000){
                const parent=leaf.parentElement;
                if(!parent || parent.closest('script,style,noscript,.weibo-text') || !isNotice(leaf.nodeValue))continue;
                let surface=parent;
                for(let depth=0;surface && depth<12;depth++,surface=surface.parentElement){
                  if(surface.matches('body,#app,.lite-page-wrap,.lite-page-top,.m-container,.m-page-group'))break;
                  if(!isNotice(surface.textContent)
                    || surface.querySelector('video,iframe,canvas,.pswp,.mwb-video,.m-video-player,.weibo-text,.lite-topbar,.lite-page-tab,.lite-botbar'))break;
                  // Decorative empty-state images and the quick-comment link
                  // must not prevent the enclosing white panel from matching.
                  surface.setAttribute('data-newsx-empty-state','');
                  if(surface===root)break;
                }
              }
            }
          }

          if(c.hideBack && !status && document.body
              && (!document.querySelector('[data-newsx-topic-summary]') || !document.querySelector('[data-newsx-topic-tabs]'))){
            // Identify the official summary and tabs by their own text rather
            // than relying on version-specific card classes. Only add styling
            // hooks; all content and interactions stay owned by the website.
            const labels=['综合','实时','图片','视频','关注','热门','话题','超话'];
            const texts=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT);
            let leaf, count=0;
            while((leaf=texts.nextNode()) && ++count<3000){
              if(!leaf.parentElement || /^(SCRIPT|STYLE)$/.test(leaf.parentElement.tagName)) continue;
              const value=normal(leaf.nodeValue);
              if(value.includes('阅读')){
                let summary=leaf.parentElement;
                for(let depth=0;depth<6 && summary && summary!==document.body;depth++,summary=summary.parentElement){
                  const text=normal(summary.textContent);
                  if(text.length>500) break;
                  if(text.includes('阅读') && text.includes('讨论') && text.includes('#')){
                    summary.setAttribute('data-newsx-topic-summary','');
                    summary.querySelectorAll('span,p,div,a').forEach(meta=>{
                      const text=normal(meta.textContent);
                      if(text.length<160 && !text.includes('#') && /阅读|讨论|主持人|发布/.test(text))
                        meta.setAttribute('data-newsx-topic-meta','');
                    });
                    break;
                  }
                }
              }
              if(value==='综合'){
                let tabs=leaf.parentElement;
                leaf.parentElement.setAttribute('data-newsx-tab-label','综合');
                for(let depth=0;depth<6 && tabs && tabs!==document.body;depth++,tabs=tabs.parentElement){
                  const text=normal(tabs.textContent);
                  if(text.length>100) break;
                  if(labels.filter(label=>text.includes(label)).length>=4){
                    tabs.setAttribute('data-newsx-topic-tabs','');
                    break;
                  }
                }
              }
            }
          }
          if(c.hideBack){
            // The official TopBar component renders a 2.75rem spacer directly
            // before .m-top-bar. Hide that sibling, not arbitrary page padding.
            document.querySelectorAll('.m-top-bar').forEach(bar=>{
              const spacer=bar.previousElementSibling;
              if(spacer && spacer.tagName==='DIV' && spacer.children.length===0
                  && !normal(spacer.textContent) && /^([\d.]+)(rem|px)$/.test(spacer.style.height))
                spacer.setAttribute('data-newsx-back-hidden','');
            });
          }
        };
        let queued=false;
        const schedule=()=>{
          if(queued)return;
          queued=true;
          requestAnimationFrame(()=>{queued=false;window.__newsxApplyAppearance();});
        };
        new MutationObserver(schedule).observe(document,{childList:true,characterData:true,subtree:true});
        document.addEventListener('DOMContentLoaded',()=>window.__newsxApplyAppearance(),{once:true});
      }
      window.__newsxApplyAppearance();
    })();
