// Extra surfaces and narrow-panel sizing on top of the shared Tauri palette.
(() => {
  if (!/(^|\.)xiaohongshu\.com$/.test(location.hostname)) return;
  function apply() {
    const root = document.documentElement;
    if (!root) return;
    const c = window.__newsxTheme;
    let style = document.getElementById('newsx-xhs-panel');
    if (!style) {
      style = document.createElement('style');
      style.id = 'newsx-xhs-panel';
      root.appendChild(style);
    }
    style.textContent = `
      html body :is(.channel-container,.channel-list,.feeds-container,.comments-container,
        .note-detail-mask .interaction-container,.search-suggestion,.search-result-container,
        .login-container,.login-modal,.login-box,.login-container form) {
        background-color:${c.surface}!important;color:${c.fg}!important;border-color:${c.border}!important;
      }
      html body :is(.note-item .footer .title,.note-content .desc,.comment-item .content,
        .search-input,.search-input input,.login-container input,.login-container .title,
        .channel-container .active,.interaction-container textarea,.user-info .name) {
        color:${c.fg}!important;
      }
      html body :is(.author-wrapper .name,.note-item .count,.login-container .agreement,
        .channel-container .channel,.comment-item .date),html body input::placeholder {color:${c.secondary}!important;}
      html body :is(.search-input-container,.login-container .input-container,
        .channel-container .active,.comment-input) {background-color:${c.raised}!important;}
      html body :is(.note-content a,.comment-item a,.login-container .agreement a) {color:${c.link}!important;}
      html body .login-container :is(.qrcode,.qr-code,canvas) {background-color:white!important;}
      @media (max-width: 520px) {
        html,body,#app,.main-container,.main-content,.feeds-page,.header-container {
          min-width:0!important;max-width:100vw!important;
        }
        .main-container .side-bar {min-width:0!important;}
        .main-container .main-content {margin-left:0!important;width:100%!important;}
        .header-container .search-input-container {max-width:60vw!important;}
        .channel-container {max-width:100vw!important;overflow-x:auto!important;}
        .login-container,.login-modal,.note-detail-mask .note-container {
          max-width:calc(100vw - 12px)!important;box-sizing:border-box!important;
        }
        .login-container {max-height:96vh!important;overflow:auto!important;}
        .note-detail-mask .note-container {flex-direction:column!important;overflow-y:auto!important;}
        .note-detail-mask .note-container :is(.media-container,.interaction-container) {
          width:100%!important;min-width:0!important;flex-shrink:0!important;
        }
        .note-detail-mask .note-container .media-container {max-height:48vh!important;}
      }
    `;
  }
  if (document.documentElement) apply();
  else document.addEventListener('DOMContentLoaded',apply,{once:true});
})();
