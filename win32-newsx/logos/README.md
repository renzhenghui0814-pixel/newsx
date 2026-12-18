# 内置证券图标

以下图标来自公司官网、公开矢量图或已有行情图标，只用于标识发行人。文件名与 NewsX 证券代码一致。主程序优先使用内置图标，不请求对应的第三方图片。

| 代码 | 发行人 | 来源 |
| --- | --- | --- |
| BJ920011 | 晨光电机 | [官网图标](https://www.zs-cg.com/template/cn/images/icon.ico) |
| USNIO | 蔚来 | [官网图标](https://www.nio.cn/cdn-static/luban/nextjs/nio-favicon-small.png) |
| SH601328 | 交通银行 | [官网图标](https://www.bankcomm.com/favicon.ico) |
| SH688825 | 长鑫科技 | [长鑫存储官网图标](https://www.cxmt.com/favicon.ico) |
| SH688836 | 宇树科技 | [官网图标](https://www.unitree.com/unitree-favicon.svg) |
| USXPEV | 小鹏汽车 | [官网图标](https://a-cdn.xpeng.com/mall/public/favicon.svg) |
| USSKHY | SK 海力士 | [SK Hynix SVG](https://commons.wikimedia.org/wiki/File:SK_Hynix.svg) 中的双色图形 |
| SH601211 | 国泰海通 | 根据行情缓存中的标志轮廓重绘，去除白底 |

## 美股精选

`us/` 中的图标选自 [LogoAPI.sh 热门股票合集](https://logoapi.sh/ticker/bundle/top500.json) 和 [Google 图标](https://logoapi.sh/icon/google.com.svg)，仅用于 NewsX 内标识公司。GOOG 和 GOOGL 共用一份资源。各品牌标志归相应权利人所有，参见 [LogoAPI.sh 使用条款](https://logoapi.sh/terms)。

为适配小尺寸显示，精选 SVG 使用纯色路径，部分图标只保留图形或简化渐变。构建时按 viewBox 等比缩放并编码为 64×64 透明 PNG，最终写入程序资源。构建无需联网，运行时只解码可见项。

构建脚本支持 ICO、PNG 和纯色路径的 SVG 文件。美股精选目录使用非零环绕填充规则，源文件需先展开变换并将图形转换为路径。
