# 桌面歌词 · Plasma 6 部件设计文档

> 本文档记录本项目的设计决策（第 3 节，编号 1–82，没有 8）、决定它们的外部事实，
> 以及明确不做的事；每条决策写的都是现行结论。改动实现前请先读第 1 节——那里的事实是本设计所有形状的来源。

## 0. 这个项目是什么

一个 KDE Plasma 6 小部件，在桌面上显示当前播放歌曲的歌词。

**为什么不用现成方案。** 本机已装 `waylyrics`（在用）、
`osdlyrics`、以及 plasmoid `ink.chyk.lyricakde`（Lyrica）。诉求不是"没有能用的"，而是
**waylyrics 是一个贴在桌面上的独立 GTK 窗口，不是 Plasma 桌面的一部分**。本项目的目标是把
同等能力做成真正长在 Plasma 桌面里的东西，并最终替代 waylyrics。

**与两个参考实现的关系。** waylyrics（MIT）的 provider 与匹配思路可参考、可抄；它没有任何
可读取"当前歌词行"的对外接口（只有 `org.gtk.Actions` 控制动作 + ksni 托盘），所以"套壳复用"
这条捷径不存在——时间轴推进无论如何要自己做。Lyrica 的架构（Rust 后端 + QML 前端）与本项目
同构，但它没有偏移调节、后端配置全局共享导致多实例互踩、硬编码回环端口 15650、重启靠
`killall -9`。这些是本设计要避开的具体坑。

---

## 1. 已验证的环境事实

环境：Plasma 6.7.4 / Wayland / Qt 6.11.2 / Arch。以下每条都在本机或上游源码中核对过。

### 1.1 MPRIS：音源的真实行为

主音源是浏览器网页版网易云音乐，经 `plasma-browser-integration`（下称 pbi）暴露。

| 事实 | 依据 | 对设计的影响 |
|---|---|---|
| `Position` 真实推进 | 播放期间持续推进 | 同步可行 |
| 元数据完整 | 标题、歌手、时长齐全 | 可用于搜索匹配 |
| **`mpris:trackid` 恒为 `/org/kde/plasma/browser_integration/1337`** | 换歌前后不变；上游源码硬编码，注释 `// HACK this is needed or else SetPosition won't do anything` | **换歌检测不能用 trackid** |
| **pbi 从不发 `Seeked`** | 上游源码里是 `// FIXME actually invoke "Seeked" signal` | **拖进度条只能靠轮询 Position + 跳变检测** |
| `Metadata` 随 `PropertiesChanged` 主动推送 | 换歌时随信号到达 | 换歌不需要轮询 |
| **同一份播放被两个服务同时暴露** | `chromium.instance<pid>` 与 pbi 并存 | 必须去重 |
| **chromium 自带服务把标签页标题当歌名** | `title='网易云音乐'`, `artist=['']`, `album=''` | 不去重会拿"网易云音乐"去搜歌词 |
| pbi 元数据含 `kde:pid` = 浏览器 pid | 与 `chromium.instance<pid>` 的后缀一致；上游是 `getppid()` | 可用于去重，**但只有一个观测点**；集成未上报可用 pid 时才降级为"只信 pbi"；pid 在而对不上任何 `.instance<pid>` 服务时，chromium 服务照常保留（决策 10） |
| **一个 pbi 服务在多个标签页之间切换** | 同一服务的 `xesam:url` 会先后是 `bilibili.com/video/…` 与 `music.163.com/st/webplayer` | 必须判断"这是音乐还是视频" |
| `xesam:artist` 是**单元素数组内塞斜杠拼接** | `['闹闹丶/FFF君/欧Ωhm/洛天依Official']`；源自 MediaSession 的单个 DOMString | 搜索前必须拆分清洗 |
| `xesam:url` 对网页版恒为 `https://music.163.com/st/webplayer` | 与歌曲无关 | 可作音乐源白名单判据 |
| 真实音频 URL 在 `kde:mediaSrc`，含内容 hash | 形如 `.../<hash>.mp3` | 最强的换歌指纹 |
| **拿不到网易云 song id** | MPRIS 里没有任何平台 id | 歌词只能靠"标题+歌手+时长"搜索匹配 |

### 1.2 网易云接口：能做什么、不能做什么

- **明文 GET 搜索可用，无需 cookie、无需加密**：
  `GET https://music.163.com/api/search/get?s=<关键词>&type=1&limit=N` → `code=200`，
  返回 `songs[].{id,name,duration,artists[].name,album.name}`。**搜索结果里的 `artists` 是
  干净的数组**（脏的斜杠拼接只在查询侧）。
- **`lrc` 字段开头夹着 JSON 行**，不是 LRC：
  ```
  {"t":0,"c":[{"tx":"作词: "},{"tx":"初繁言"}]}
  {"t":933,"c":[{"tx":"作曲: "},{"tx":"闹闹丶"}]}
  [00:02.80]编曲/伴奏混音：闹闹丶
  ```
  标准 LRC 解析器会在前两行翻车，必须单独处理。
- **provider 使用 `/api/song/lyric/v1`，不是 `/api/song/lyric`**。两者返回的"制作人员"形态不同，
  按错端点的形态写过滤会让它整体失效（见 §6.1）：v1 把制作人员返回成**结构化条目**
  （`{"t":0,"c":[{"tx":"作词: "},{"tx":"爆音常安","li":"…"}]}`，带艺人链接），可以按结构识别；
  老端点把同一条制作人员**摊平成带时间轴的行**且给冒号加了留白：`[00:00.000] 作词 : 爆音常安`。
  v1 用 GET 即可（`id&cp=false&lv=0&tv=0&rv=0&kv=0`），`tlyric` 照常返回。
- **逐字歌词（`yrc`）拿不到**。POST `/api/song/lyric/v1` 并带足 `yv/ytv/yrv` 参数，响应里**根本没有
  `yrc`/`ytlrc`/`yromalrc`**，`klyric` 恒空；再加 `os=pc` / `os=android` / `os=ios` +
  `appver` cookie 伪装官方客户端，依然只有 `lrc`。Rust 侧同样不通：`ncmapi2` 的 `LyricResp`
  只有 `{lrc, klyric, tlyric}`，`ncmapi` v1.0.0 未实现歌词。
  **结论：逐字歌词的门槛是自行实现 weapi/eapi 加密调用，不是多写一个解析器。**
- **同人/V家音乐的歌词前段是制作人员名单**，且带真实时间轴：如 `[00:02.80]编曲/伴奏混音：闹闹丶`、
  `[00:05.60]调教：FFF君`、`[00:19.60]歌姬：洛天依`，其后才是第一句真歌词。
  waylyrics 的默认过滤正则只认 `^作词`/`^作曲`，**这类行全部漏掉**——而这正是本项目的主要曲库。

### 1.3 Plasma 6 的能力边界（源码/本机核对）

- **桌面小部件永远在窗口之下**，没有任何"置顶"开关。想要"全屏也可见"的唯一 KDE 原生路径是
  **放进面板并把面板可见性设为「覆盖窗口」**（`WindowsGoBelow`）。真 OSD 悬浮要
  LayerShellQt 独立窗口——那就不是 plasmoid 了。
- **部件自己画不了毛玻璃，桌面上的毛玻璃只能由 shell 画。** KWin 的模糊插件里
  `BlurEffect::shouldBlur()` 有 `if (w->isDesktop()) return false;` 无条件否决；更根本的是桌面小部件与壁纸共享同一个
  `DesktopView` 窗口，而该窗口最底层、壁纸本身由它绘制。`desktopview.cpp` 里
  `blur`/`WindowEffects` 一次都没出现，对比 `panelview.cpp` 的
  `KWindowEffects::enableBlurBehind(this, ...)`。面板的模糊由 KWin 对整条面板统一施加，
  **单个部件无权决定**。主题里的 `translucentbackground.svgz` 只有 alpha 渐变、没有模糊滤镜。
  shell 这一侧有一条例外：Plasma 主题的 `widgets/background` 带 `blurred-*` 元素时，
  `BasicAppletContainer.qml` 会把底板切到 `prefix: "blurred"`，并叠一个 `MultiEffect` 在 QML 里采样壁纸自行模糊。
  这依赖容器内部结构，applet 内部无法复制，所以部件在静止时把 `ksvg` 底板交给 shell 画（决策 25/32/36、40）。
- **QML 的文字描边只有 `Text` 自带的 `style: Text.Outline`**，线条较细、粗细不可调；`MultiEffect` 无 outline 属性且只有一组
  shadow 参数。整行描边的实做方式是**把 Text 复制 8 份按八方向偏移垫在真文字后**（短单行成本可接受）；
  逐字模式每词 8 份副本在换行那一帧开销太大，改用 `Text.Outline`（决策 69）。`Qt5Compat.GraphicalEffects`
  本机已装（`Glow`/`DropShadow` 可用），但 KDE 的 Plasma 6 移植指南导向 `MultiEffect`。
- **超长文本三种策略均有原生支持**：`fontSizeMode: Text.HorizontalFit` + `minimumPixelSize`
  （低于下限自动转 elide）；`wrapMode: WordWrap` + `maximumLineCount: 2` + `ElideRight`
  （Qt 6 确认可共存）；跑马灯用 `NumberAnimation` on `x` + `clip: true`（走场景图动画驱动，
  不需要每帧 JS 定时器）。
- **一个 plasmoid 包可同时支持桌面与面板**：`Plasmoid.formFactor === PlasmaCore.Types.Planar`
  判别，`preferredRepresentation` 切换 compact/full。
- **plasmoid 包不能内嵌进程内原生 QML 插件**，原生 QML 模块必须系统级安装到
  `/usr/lib/qt6/qml/...`。**QML 模块 URI 不能带连字符。**
- **`org.kde.plasma.private.mpris` 存在但属 private 命名空间**，不稳定，不采用。
- 开发期陷阱（沿用 `proc_net_monitor` 的既有经验）：plasmashell 缓存 QML，改动已摆放的部件需
  `systemctl --user restart plasma-plasmashell`；`~/.local` 副本会遮蔽 `/usr` 副本，排查前先确认
  是否装了两份；`plasmoidviewer -a <id> -f planar|horizontal` 可免注销预览指定形态。

### 1.4 QtDBus 的阻塞调用（Qt 6.11.2）

- **阻塞的 `QDBusInterface::call()` 不会旋转 Qt 事件循环**，`QDBus::AutoDetect`（默认）与显式
  `QDBus::Block` 行为一致，从 `QCoreApplication::exec()` 内部发起也一样：
  阻塞期间 `QTimer` 不触发，先前 pending 的 `deleteLater()` 也不执行。
- **因此阻塞期间不会有槽被重入，`this` 也不会在调用中途被销毁。** `MprisPlayer::pollPosition()`
  和 `getAll()` 里的阻塞调用不构成 use-after-free 窗口，不需要改成 `QDBusPendingCall`；
  同理，构造函数阻塞期间 `NameOwnerChanged` 也不会插进来，不会留下僵尸 `m_players` 条目。
- 会重入的是 `QDBus::BlockWithGui`（Qt 文档明写），本项目不使用。

---

## 2. 架构

### 2.1 三个组件与接缝

```
会话 D-Bus (MPRIS)            网易云 / AMLL / QQ音乐 HTTP、本地 .lrc
        │                                     │
        ▼                                     ▼
┌─────────────────────────────────────────────────────┐
│ plasma-lyricsd   (C++/Qt6, systemd --user service)  │
│  监听 MPRIS → 去重/过滤 → 指纹 → 缓存/provider       │
│  → 原子写快照                                        │
└───────────────────────┬─────────────────────────────┘
                        │  $XDG_RUNTIME_DIR/plasma-lyricsd/state.json
                        │  （QSaveFile rename 就位 + 单调 seq）
        ┌───────────────┴───────────────┐
        ▼                               ▼
┌──────────────────┐            ┌──────────────────┐
│ 桌面上的部件实例  │            │ 面板里的部件实例  │
│ LyricSource 各一份│            │ LyricSource 各一份│
│ 本地推进时间轴    │            │ 本地推进时间轴    │
└────────┬─────────┘            └────────┬─────────┘
         └──────────────┬────────────────┘
                        ▼
      会话 D-Bus io.github.swim233.PlasmaLyrics.Control → plasma-lyricsd
      （换源、恢复自动、重搜、偏移）
```

**读取只经过快照文件，写入走会话 D-Bus 的 `Control` 接口。** 部件实例只读快照、互不冲突，
这正好满足"同时摆两个部件"。换源、恢复自动、重搜与偏移调整这类用户操作经
`io.github.swim233.PlasmaLyrics.Control` 交给守护进程执行（右键菜单的命令都带预期指纹），
结果随下一份快照原子地到达所有实例（决策 54、55、79）；设置页另经同一接口的 `AvailableProviders`
取守护进程支持的全部源（决策 57）。例外有两处，都在配置对话框里：「歌词服务」页的 `BackendConfig`
直接用 `QSettings` 写守护进程的 INI，保存后经 `systemctl --user restart plasma-lyricsd` 重启服务才生效（决策 18、51）；
「全局设置」页的 `GlobalConfig` 直连 SQLite 写全局偏移，再以 `RefreshGlobalOffset` 通知守护进程重发快照（决策 55）。

### 2.2 数据契约：推整首 + 时间锚点

后端**每首歌写一次**完整歌词（外加暂停/跳转时更新锚点），**"现在该显示第几行"由前端本地计算**。

对比"推当前行"（Lyrica 的做法）：那需要频繁写文件，且前端只有文本、无从做任何插值。
本方案写入频率降到每首一次，前端可逐帧插值，拖进度条本地即时重算，而且逐字时间轴进来时
**渲染侧不用改契约**（决策 13、69）。

```json
{
  "schema": 1,
  "seq": 1372,
  "daemon": { "pid": 4711 },
  "player": {
    "service": "org.mpris.MediaPlayer2.plasma-browser-integration",
    "identity": "Google Chrome",
    "kdePid": 3893
  },
  "track": {
    "fingerprint": "mediaSrc:c739729316bedb013393e5a6c543223f",
    "title": "老街北",
    "artists": ["闹闹丶", "FFF君", "欧Ωhm", "洛天依Official"],
    "album": "老街北",
    "lengthUs": 227708345,
    "ref": { "provider": "netease", "trackId": "1299289240" }
  },
  "playback": {
    "status": "Playing",
    "positionUs": 3872211,
    "anchorMonotonicNs": 918273645000000,
    "rate": 1.0
  },
  "lyric": {
    "state": "ok",
    "offsetMs": 0,
    "trackOffsetMs": 0,
    "lines": [
      { "startMs": 28630, "endMs": 31620, "text": "若能再相见", "translation": null, "words": null },
      { "startMs": 31620, "endMs": 35000, "text": "那条长街",   "translation": null, "words": null }
    ],
    "preferredProvider": "",
    "effectivePreferredProvider": "local",
    "actualProvider": "netease",
    "temporaryFallback": true,
    "globalOffsetEnabled": false,
    "switchingProvider": "",
    "availableProviders": ["local", "netease", "amll", "qq"],
    "metadata": {}
  }
}
```

- `lyric.state` ∈ `ok` | `searching` | `not-found` | `network-error` | `filtered`（被白名单/启发式判定为非音乐，或当前没有任何播放器）| `no-lyric`（匹配成功但源站无词）
- 没有任何播放器时 `player` 与 `track` 为 `null`，`playback` 写 `Stopped` 与零值锚点，`lyric.state` 为 `filtered`。
  `track.ref` 是当前歌词引用，没有时为空对象 `{}`。
- `daemon.pid` 是守护进程的 pid，部件每 2 秒据此检测守护进程是否还活着（决策 55）。
- 来源字段（决策 54、57、60）：`preferredProvider` 是用户为这首歌手动指定的首选源，空串表示自动；
  `effectivePreferredProvider` 是实际放在链首的源（手动首选，或解析链的第一个源）；`actualProvider` 是当前歌词实际来自的源，
  没有歌词引用时为空串；`temporaryFallback` 为真表示歌词来自链首以外的源；`availableProviders` 是当前解析链里已启用、
  已配置、可搜索的源，供右键菜单列出（D-Bus 的 `AvailableProviders` 则返回守护进程支持的全部源）；`switchingProvider`
  见决策 60。`metadata` 是歌词文档的来源元数据（来源、作者、内容版本等，与 `lyric` 表的 `metadata` 列同一份）。
- 每行可另带 `romanization`（整行罗马音）与 `"credit": true`（provider 标记的制作人员行），缺省时不写键；
  `words` 为 `null` 或 `[{startMs, endMs, text, romanization?}]`，词的 `romanization` 同样缺省不写（决策 68）。
- **`anchorMonotonicNs` 必须取 `CLOCK_MONOTONIC`**，不能用墙钟——系统对时或休眠唤醒会让歌词瞬间跑飞。
- 前端推进：`当前位置 = positionUs + (now_monotonic - anchorMonotonicNs) * rate`，
  `status != "Playing"` 时不推进。
- `words` 由源决定：QQ音乐（QRC）与 AMLL（TTML）提供词级时间，网易云（见 1.2：`yrc` 拿不到）与本地 LRC 为 `null`。
  这个字段**从第一天就存在于结构里**，所以接入词级数据源时不必迁移缓存格式。
- **`lyric.offsetMs` 是守护进程算好的生效值**：（全局偏移开启 ? 全局值 : 0）+ 当前 `(provider, track_id)` 的本曲值
  （决策 55、79）；`lyric.trackOffsetMs` 是本曲值本身（没有歌词引用时为 0），供菜单与设置页显示；
  `globalOffsetEnabled` 照写，`LyricSource` 也解析并暴露它，但部件的 QML 不读它（菜单文案两种模式相同，设置页读 `GlobalConfig`）。
  部件不打开 SQLite，偏移变化通过新快照原子地到达所有实例。

### 2.3 目录布局

```
plasma-lyrics/
├── CMakeLists.txt              顶层，-DBUILD_DAEMON / -DBUILD_PLASMOID / -DBUILD_IMPORT_WAYLYRICS 可分别关闭；
│                               另含生成 Debian 包的 CPack 配置
├── CLAUDE.md  AGENTS.md  commit-message-style.md
├── README.md  README.en.md  CHANGELOG.md
├── LICENSE                     GPL-2.0-only
├── docs/                       DESIGN.md（本文档）、RELEASE.md 与两份计划文档
│
├── core/                       纯逻辑：依赖 QtCore 与 QtSql，禁 QtNetwork / QtDBus
│   ├── config/                 代理地址解析（ProxySpec）、带伴生键的列表设置（StringListSetting）
│   ├── log/                    日志字段格式、设置变更日志的共享 formatter
│   ├── lyric/                  LRC（含 JSON 制作信息行）/ QRC / TTML 解析、整首模型、模拟逐字、
│   │                           「给定 position 求当前行」
│   ├── match/                  关键词清洗、打分、候选排序与选择
│   ├── store/                  SQLite 缓存、指纹映射、负缓存（LyricStore）；手工覆盖读取器（LyricOverrideStore）
│   └── tests/                  测试重心
│
├── providers/                  横向扩展点 1
│   ├── provider.h              抽象接口
│   ├── local/                  本地 .lrc：音频同级 sidecar 与歌词目录
│   ├── netease/                网易云
│   ├── amll/                   AMLL TTML DB
│   ├── qq/                     QQ音乐（含 QRC 解密）
│   ├── lrclib/                 预留目录，尚未实现，不参与构建
│   └── tests/fixtures/         录制的真实 API 响应（含脏数据）
│
├── daemon/
│   ├── src/
│   │   ├── mpris/              会话总线监听、去重、黑白名单、指纹、锚点采样
│   │   ├── resolver.cpp        编排：指纹 → 手工覆盖/缓存 → provider
│   │   ├── controlservice.cpp  会话 D-Bus 的 Control 接口
│   │   ├── snapshot.cpp        QSaveFile 原子写 + seq
│   │   ├── config.cpp          后端全局配置，含各源的 providers/<id>/… 配置块
│   │   └── main.cpp            装配、日志输出、--explain，经 publish 写快照
│   └── tests/                  假 MPRIS 播放器，重放真实脏数据
│
├── frontend/                   横向扩展点 2
│   ├── qmlmodule/              io.github.swim233.lyrics
│   │   ├── lyricsource.{h,cpp} 读快照 + 持有时间轴 + 边界唤醒
│   │   ├── backendconfig / globalconfig / visibilitypolicy / fontcatalog / plasmastyle / wordparticlelayer …
│   │   └── tests/
│   └── plasmoid/
│       ├── package/{metadata.json, contents/{ui,config}/}
│       ├── autotests/
│       └── translations/
│
├── tools/import-waylyrics/     一次性导入 waylyrics 缓存，独立可执行，不进 daemon
├── systemd/                    **user** 单元与 preset
└── packaging/aur/              AUR 的 PKGBUILD 与生成脚本
```

**为什么不照抄 `proc_net_monitor` 的布局**：nethogs 的难点在内核侧采集、业务逻辑很薄；本项目
的难点是"匹配对不对、时间轴准不准"，而这两件事完全可以离线单测——所以它们必须住在独立的
`core/` 层，而不是埋在 `daemon/src` 里。另外时间轴归前端（见 2.2），所以前端不是哑管道，
需要自己的测试；provider 与 frontend 是两个真实的横向扩展点，必须是目录级接缝。

**与 nethogsd 的三个结构性差异**：本 daemon **无需任何权限**（不要 `AmbientCapabilities`）；
它**必须看得见会话 D-Bus**（MPRIS 在 session bus 上，system 服务看不到）；快照写
`$XDG_RUNTIME_DIR/`，不是 `/run/`。

**沿用 nethogs 已验证的**：`QSaveFile` rename 就位 + 前端同时监听文件与目录、每次事件后重新
`addPath`、用 `seq` 区分真更新（`QFileSystemWatcher` 在 rename 后会丢监听）；`packaging/aur` 的发布路径。

**构建期检查按 CI 实际运行的为准**（`.github/workflows/ci.yml`），没有照搬 nethogs 的
`qmllint` / `xmllint` / `qmltestrunner` / `qml -a` 四道命令：Qt 6 的 `/usr/lib/qt6/bin/qmllint`
覆盖 `config.qml`、`ui/` 与 `ui/config/` 下的全部 QML（QML 测试套件不实例化 `main.qml`、`config.qml` 与
`ConfigGlobal.qml`——前两个无法实例化，后者直接打开真实的 `LyricStore` 与快照（决策 41）——这是它们唯一的静态检查）；QML 测试经 QuickTest 编译成 `tst_appearance` 跑（`PATH` 上的 `qmltestrunner`
在 Arch 上是 Qt 5 的，对 Qt 6 QML 静默失败）；`main.xml` 由 `tst_configschema` 打开核对，不用 `xmllint`；
另有翻译目录检查、Arch job 的 `-Wall -Wextra -Wpedantic -Werror` 构建（决策 72）与对 Arch 包的 namcap 检查，
Debian job 构建 `.deb` 并跑 lintian。

---

## 3. 决策清单

### 定位与范围
| # | 决策 |
|---|---|
| 1 | 目标：把 waylyrics 的能力做成真正长在 Plasma 桌面里的部件，**最终替代 waylyrics** |
| 2 | 一等音源：浏览器网页版网易云（pbi）；本地播放器二等；kdeconnect 手机源**支持但默认忽略** |
| 3 | 形态：一个 plasmoid，桌面 + 面板双形态自适应；"全屏可见"用「面板 + 覆盖窗口」满足 |
| 4 | 曲库无必达项，查不到就算了；默认按本地 → 网易云 → AMLL → QQ音乐串行查询，首选源无可用歌词时回退，不跨源拼接正文与翻译 |
| 5 | 显示：**曲目信息（可关）+** 单行歌词 + 副歌词（翻译或罗马音，决策 78）；逐字渲染见决策 69（默认开） |
| 6 | 桌面上只显示歌词**与曲目信息**，其余功能全部放进设置菜单，**不做播放控制**——这条约束的是**交互**，不是信息密度 |
| 7 | 按 AUR 与 Debian `.deb` 正式发布（决策 35）；代码结构从第一天就切开 provider 与 UI |

### 数据获取
| # | 决策 |
|---|---|
| 9 | 不复用 waylyrics 缓存文件；用 `tools/import-waylyrics/` 一次性导入（格式已知 `{olyric, tlyric, offset}`） |
| 37 | **播放器发现只能直接匹配 `NameOwnerChanged`，不能用 `QDBusServiceWatcher`**（Qt 6.11.2）：该类只对 `addWatchedService()` 登记过的名字发信号，**且不接受通配符**——`org.mpris.MediaPlayer2.*` 一样收不到。而能登记的名字只有构造时已在总线上的那些，于是形成闭环：新播放器不在监听表里 → 不发 `serviceRegistered` → 永远进不了监听表。daemon 随会话启动、那时一个播放器都还没开，所以这个洞覆盖的是**全部**播放器，表现为"放着歌，部件却一直显示未在播放"，重启 daemon 才好。因此直接连 `org.freedesktop.DBus` 的 `NameOwnerChanged` 并在槽里按前缀过滤；名字易主时（新旧 owner 都非空）必须先 remove 再 add |
| 10 | 播放器选择：自动跟随"最近变为 Playing 的"，外加可编辑黑名单（默认含 `org.mpris.MediaPlayer2.kdeconnect.*`）。去重用 `kde:pid` **定向**压制：只删掉服务名后缀为 `.instance<该 pid>` 的那一个，因此"集成代理着另一个浏览器、同时本机浏览器在原生播放"时后者仍然可选；集成未上报可用 pid 时才降级为"只信 pbi" |
| 11 | 换歌指纹：有 `kde:mediaSrc` 用其路径段，否则用 `(title, artist, album, length)` 四元组；**另加"Position 倒退 > 3s 视为重新对轴"**（覆盖单曲循环与拖动） |
| 12 | 匹配照 waylyrics 的思路：标题+歌手+专辑搜索 → 时长容差打分（2s 内为最佳档）→ 记录清洗前后关键词与候选打分 |
| 15 | 非音乐过滤：URL 白名单 + 元数据启发式 + "搜不到就算了"，三者均可在设置中配置 |
| 19/20 | 单个 SQLite；主键为 `(provider, track_id)` 复合键；`overrides/*.lrc` 目录承载手工修正 |
| 23 | provider 通过源码模块扩展；本地、网易云、AMLL TTML DB 与 QQ音乐固定编译，启停和排序由运行时配置控制，接口允许每 provider 带自己的配置块；不引入运行时动态插件 ABI。没有按源裁剪的 CMake option，也没有对应的裁剪 CI 构建，全部功能测试照常运行；旧 `ENABLE_PROVIDER_*=OFF` 参数或缓存值使配置失败，迁移时需移除这些参数并清理缓存。QtNetwork 与 zlib 为固定构建依赖 |
| 42 | **来源平台判定**：在决策 15 的 URL 白名单之上引入「来源平台」概念（`netease` / `apple`），由 D-Bus service 通配（`*.sidra`、`*.cider*`）与 `xesam:url` 前缀（`music.163.com`、`music.apple.com`、`classical.music.apple.com`）共同推导，**service 优先**——Sidra 的电台/古典条目没有 `xesam:url`，只有 service name 能认出它。`*.cider*` 点锚定（而非 `*cider*`）是为了不误吃 `org.mpris.MediaPlayer2.decider` 这类服务名里恰好含 `cider` 子串但并非 Cider 的播放器，和旁边 `*.sidra` 的锚定方式一致；真实 Cider（`ciderapp/Cider` 的 `src/main/plugins/mpris.ts`）注册的服务名是字面量 `org.mpris.MediaPlayer2.cider`。`isMusic` 消费同一个判定：平台非空则只看是否在设置里勾选；**平台为空（未知来源）时只走 URL 白名单 + 元数据启发式，来源平台不参与判定**——本地播放器大多没有平台，绝不能因此一起变哑。设置只列默认勾选的两个平台（网易云音乐、Apple Music），不列 YouTube Music / QQ音乐 / Spotify——列了又不勾会造成静默回归。`filter/musicUrlPrefixes` 保持原义（只装自定义 URL 前缀），勾选结果另存 `filter/platforms`，两者互不影响、零迁移 |
| 43 | **`transNames` 参与打分**：`Candidate` 带 `alternateTitles`（网易云 `transNames`，storefront 本地化译名），`scoreCandidate` 对每个别名重算 `textSimilarity` 并取与主标题的 `max` 作为 `score.title`——只加证据、不降标准。**只读 `transNames`，不读 `alias`**：如 `alias=["TV动画《我推的孩子》片头曲"]` 是番剧挂钩语，`transNames=["偶像"]` 才是「アイドル」的译名；混进 `alias` 会把不相关的宣传文案当证据。字段缺失或为 `null` 都当空处理（`QJsonValue::toArray()` 对两者返回同一个空数组，天然安全）。`ScoreBreakdown::titleViaAlternate` 记下标题分是否来自别名，`explainMatch` 打印 `titleVia=alias`/`titleVia=title`——否则诊断日志只会看到分数无端变高，看不出是哪条候选证据起的作用。本地 provider 同样构造 `Candidate`，但不使用 `alternateTitles` |
| 44 | **`cleanArtists` 拆分「主名 (括号内容)」的并列写法**：网易云把部分艺人名存成复合串（如 `BTS (防弹少年团)`），不拆分时 `artistSimilarity` 把整串当一个 token，得分远低于本该有的精确匹配。仅当整条艺人字符串**以括号收尾**（`(...)`/`（...）`）时才把结尾这组拆成独立的一条，前后两段各自再走原有的斜杠/顿号/`&`/`feat.` 分隔逻辑；限定在结尾是为了不误拆名字本身带括号的艺人（如 `(Sandy) Alex G`）。ACG 角色曲的 `神楽ひかり(CV:三森すずこ)` 也会被拆成角色与声优两条，这里无害：拆开只是让任一段都有机会单独匹配上。**这个改动不是单调的**：`cleanArtists` 由 query、candidate 两侧共用，`artistSimilarity` 的分母取 query 侧的 token 数，所以对侧给出没有分隔的合并写法（如 `BTS 防弹少年团`）时，拆分反而降分。不用「保留合并串、再追加拆出的两段」，因为它应用在 query 侧会撑大分母，同样降分。采用它的依据是经验性的：MPRIS 侧报的是裸名字，没有观测到会这样合并艺人字段的来源。**副作用**：`MprisPolicy::fingerprint` 只在没有 `kde:mediaSrc` 时用到 `cleanArtists`（决策 11 的四元组分支），所以 pbi 不受影响；没有该键的本地播放器（如 mpv/VLC）受影响曲目升级后指纹会变，第一次播放重新搜索一次（Sidra/Cider 与本条同一版本才开始支持，没有历史缓存），已缓存的歌词与偏移不丢失 |
| 45 | **本地化标题兜底 + 别名艺人闸**：决策 43 的 `transNames` 只救得了汉字化译名（`偶像`→`アイドル`），救不了 Apple us storefront 的罗马字形态（`Gunjou`→`群青`）——网易云从不把日文标题罗马字化，这类候选没有 `transNames`，标题证据彻底缺失。`Resolver` 经 `chooseMatch(ranked, allowLocalizedFallback)` 选候选：第一优先级是主路径——Default 策略下按排序遍历、跳过被闸门拒绝的候选，第一个通过闸门的候选再判 `isAcceptableMatch`（决策 65；`PreserveVersions` 按版本层级遍历，决策 54）；主路径没有结果时，`allowLocalizedFallback`（**仅 `MprisState::platform == "apple"` 时置真**——这条路完全绕开标题证据，是刻意降低的标准，必须关在已知成因的场景里）才允许走第二判据：候选池至少 3 条（池子只有一两条时"唯一"是白送的，恰是证据最弱的情形）+ 艺人相似度至少 0.9、时长差落在兜底窗口内且两侧时长都已知（`scoreCandidate` 在任一侧缺失时长时把 `durationDifferenceMs` 置 0，`ScoreBreakdown::durationComparable` 供这一步单独判断）+ 按 `(normalizeSearchText(cleanTitle(title)), cleanArtists(artists))` 去重后**恰好一组**唯一候选（网易云同一首歌挂多个 id 是常态，不去重会把正确匹配当"歧义"拒掉），取组内时长差最小的一条。**兜底窗口 250ms，不复用主路径的 2000ms**：真曲的时长落在窗外、而同一艺人另一首不相干的歌恰好是窗内唯一候选时，其余判据全部通过，`chooseMatch` 会自信地返回错误的歌；唯一性判据不知道有候选已被时长筛掉，收紧窗口是唯一能压低这类误配的办法。Apple 与网易云对同一发行版的时长几乎逐毫秒一致，所以 250ms 不挡真匹配；它是两头够用的折中，不是校准出来的最优值。取向是宁可显示 `notFoundText` 也不给错歌词（用户裁定）。**残留风险**：收紧只降低、没有消除这类误配，现有测试也覆盖不到（`genuineAmbiguityIsRejected` 只覆盖两首都在窗内的歧义）。**别名艺人闸**堵住决策 43 打开的口子：`transNames` 会传播到同一首歌的翻唱/remix 条目上，错艺人的翻唱靠它就能让标题满分、总分越过阈值，所以 `titleViaAlternate` 为真的候选额外要求 `score.artists >= kAliasArtistThreshold`。这道闸由 `chooseMatch` 的主路径检查，不在 `isAcceptableMatch` 里；Default 策略下它与决策 65／66／70 的三道闸同在「跳到下一个候选」的集合里（决策 65）。兜底路径对艺人的要求更严，不再判它。它的阈值低于兜底判据，因为这里标题证据本身存在且强，艺人只需排除"完全不相干的人"；0.5 未经校准，取自正确原曲与已知错误候选之间的观测空档，有错误候选落进这段空档时再收紧。**已知未处理**：`isAcceptableMatch` 从不检查 `score.artists`，"标题字面相同、艺人完全不相干"的候选不靠 `transNames` 也可能被接受；守护进程路径下只有时长差较大时才会被时长分拦住，`--explain` 不传时长时必然显形。修它会改变一条已经在工作的路径，需要单独立项 |
| 46 | **匹配诊断与实际决策一致**：`Resolver::resolve` 传入已判定的来源平台，`explainMatch` 的 `selected:` 必须与实际 `chooseMatch` 结果相同；仅有在反事实中开启本地化标题兜底才会改变结果时，额外输出 `would-select-with-fallback:`。搜索本身失败时不得调用 `explainMatch`、不得打印会被误读为成功搜索结果的 `selected: none`，而应只记录 provider 错误。`--explain` 默认遍历当前配置启用的实际 provider 链，也接受 `--provider` 限定来源、`--platform` 显式提供播放平台；逐源打印 provider、匹配策略、版本层级、选择或阈值/版本拒绝原因，搜索失败仍只输出该 provider 的具体错误 |
| 47 | **provider 全链路异步**：网络 provider 以回调交付搜索与获取结果，不用 `QEventLoop::exec()` 重入主事件循环；`Resolver::resolve` 发起工作后返回，完成时发 `resolved` 信号。daemon 在调用前先发布 `searching` 快照。每次解析带世代号，换曲或播放器消失后到达的旧回调不得写缓存、不得覆盖当前快照 |
| 48 | **网络重试与错误分类**：搜索与歌词获取最多尝试 3 次，网络传输错误可重试——既包括完全没收到 HTTP 响应，也包括已经收到 2xx 响应头、随后正文截断而产生的 `RemoteHostClosedError`；HTTP 非成功响应是服务端明确答复，JSON/业务解析错误发生在传输成功之后，二者均立即交付错误、不重试。provider 结果显式携带 `transportFailed`，Resolver 只把该标志归为 `network-error`；HTTP/解析错误归为 `not-found`，不能靠非空错误字符串冒充网络失败。`providers/netease/timeoutMs` 表示第一次尝试的超时（默认 4000 ms），后续尝试逐次放宽（`NeteaseProvider::timeoutForAttempt()`）。`network` 负缓存只短期保留，网络恢复后可重新尝试；`no-candidate` 长期保留（第 4 节） |
| 49 | **日志配置在单实例锁之前生效**：`Config` 的构造和日志文件安装有意放在 daemon 单实例锁检查之前，使第二个实例的「已在运行」失败原因也能写入用户配置的日志文件。日志 handler 在 `main()` 的所有正常返回路径退出前卸载并清空文件指针，必须早于函数局部静态 `QFile` 的析构，不能把悬垂风险推迟到静态析构期 |
| 50 | **新增文案开关必须迁移旧实例**：`notFoundText` 早于 `notFoundTextUseDefault` 存在，若只给新 Bool 配 `true` 默认值，升级后会遮蔽旧实例已有的非空自定义文案。每实例 kcfg 因此保存 `textConfigVersion`：版本 0 且旧文案非空时把伴生 Bool 置 `false`，空值（新安装）仍使用本地化默认；随后写版本 1。版本闸使迁移幂等，也保证迁移后用户重新选择默认值不会被下次启动覆盖。`noLyricText`/`networkErrorText` 与各自 Bool 同时引入，不参与这次迁移 |
| 51 | **服务重启结果必须可见且可重试**：`BackendConfig` 用自己持有的异步 `QProcess` 运行 `systemctl --user restart plasma-lyricsd`，分别处理启动失败、非零退出码、crash 与成功，配置页显示成功/失败 InlineMessage。运行中拒绝重复调用并禁用按钮；保存成功会清掉 `dirty`，但重启失败后按钮仍可直接再次执行重启，不要求用户制造一次无意义的配置编辑。对象销毁时终止仍在运行的子进程，避免完成回调访问失效对象 |
| 52 | **缓存诊断覆盖读写两端**：解析日志把「fingerprint 映射不存在」（`cache mapping missing`）与「映射存在但歌词正文不存在」（`cache lyric missing`）分开记录，均为 debug 级；provider 搜索失败记录 provider id 与原始错误文本，为 info 级。`putLyric`、`mapFingerprint`、`recordProviderMiss` 的 Bool 结果都必须检查，失败分别写 warning 级日志；负缓存写入成功时不另记日志，不能把失败误报成成功。当前播放仍可使用刚获取的内存文档，原子整首快照契约不因缓存持久化失败而改变 |
| 53 | **空文案回退改为单一策略开关**：四个旧的伴生开关（`idleTextUseDefault`、`notFoundTextUseDefault`、`noLyricTextUseDefault`、`networkErrorTextUseDefault`）在设置页合并为一个每实例 `emptyTextUseDefault`。非空自定义文案始终优先；只有字段为空时，该开关才决定显示本地化默认文案还是保持空白，因此编辑一个字段不会连带关闭其他字段的回退。旧四键保留在 kcfg 中只供迁移读取，不参与运行时渲染。`textConfigVersion` 从 1 升至 2：从版本 0 直升时先执行决策 50 的 `notFoundText` 保护，再以四个旧 Bool 的逻辑或写入新键；只要旧实例任一状态仍使用默认文案就继续开启，只有四项全部明确关闭时才迁移为关闭。版本闸保持迁移幂等，迁移后用户对新开关的选择不会被旧键覆盖 |
| 54 | **多歌词源与 AMLL**：后端全局顺序默认 `local → netease → amll → qq`，单曲首选按现有指纹持久化并移到链首，其余已配置源仍按全局顺序回退且每次只查询一次。缓存分为用户首选、实际命中、按 provider 失败冷却三种状态；旧 `fingerprint` 只迁移为实际结果，旧全局 `miss` 不抑制 AMLL。正常播放可先发布已有回退歌词；只有保留项是非空、状态为 `ok` 的有效歌词时，强制重搜失败才不清屏，否则必须发布 `not-found` 或具体错误终态。首选源冷却结束后仅在明确的播放轮次事件后台重试且一轮最多一次。MPRIS `Seeked` 到达时立即用目标位置和单调时钟重新锚定，通常作为手工跳转抑制轮次；考虑少数播放器也会在自然循环时发送该信号，只有同一套自然过尾证据独立成立时仍保留一轮事件。对 pbi 等不发 `Seeked` 的来源，曲尾→开头只有在 `(单调时间差 × Rate)` 已足以消耗上一采样点的曲尾剩余时长、且当前位置接近预期的循环后相位时才算新轮次；轮询、`Seeked` 与脏 `PropertiesChanged(Position)` 共用判据并在采样后统一重锚，普通回退仍只重新对轴且同一次回跳不会重复。协议极限是：若用户跳转发生在恰好与自然过尾相同的时刻且目标又与预期相位吻合，MPRIS 没有提供 seek 原因，客户端没有可观察信息区分两者；错误的曲长、Rate 或严重延迟也可能让非标准播放器越出容差。手动换源/恢复自动/重搜经带预期指纹的会话 D-Bus 控制接口执行，均为强制请求，由世代号阻止旧回调提交。手动换源与恢复自动先查链首源（所选源；恢复自动时为全局顺序中首个已配置源）的缓存：本地已有该曲的映射与非空歌词时直接显示该缓存、不重新查询，非空手工覆盖优先于缓存，与普通解析一致；没有才从链首源起按搜索链重新查询。重搜跳过这份缓存，直接从链首源起按搜索链重新查询——是否联网取决于链上的源：链首是本地源（默认顺序如此）且本地有匹配时不联网，代理地址非法熔断（决策 63）后链里只剩本地源时也不联网。按搜索链重新查询的强制请求一律绕过实际结果映射、回退源缓存与负缓存，用户主动操作不等失败冷却。AMLL 缓存 JSONL 索引，24 小时后条件刷新，校验成功才原子替换；缓存版本纳入规范化索引与内容 URL，索引元数据记录来源，来源变化时强制无条件重验证并丢弃旧 ETag/Last-Modified。历史记录以关联为边做传递合并，稳定引用优先使用最早组；标题、艺人和已知 ISRC 冲突阻止误合并，具体 `rawLyricFile` 仅作为内容版本。AMLL 匹配保留 Live/Remix/Cover/重制等后缀：版本一致或双方无标记为正常层，仅单边标记为低层，明确冲突排除。TTML 在 `core/` 解析为现有整首模型，接受带单位或无单位秒时间、保留 `span` 间有效空白，并把官方 `<translations>/<translation>/<text for>` 按行 id 映射；翻译语言按 BCP-47 主语言、脚本和地区确定性选择。保存行/词时间及来源元数据；`x-bg` 与罗马音不拼入主歌词，前端的逐字渲染见决策 69。音乐播放平台（MPRIS 来源）与歌词 provider 是两个独立概念 |
| 55 | **部件是 SQLite 零接触的快照消费者**：`lyric.offsetMs` 是生效偏移（全局模式下为全局值 + 本曲值），快照另带本曲值 `lyric.trackOffsetMs` 与 `globalOffsetEnabled`（§2.2、决策 79）；偏移调整经带预期指纹的 `AdjustOffset(deltaMs)` / `ResetOffset` 写入守护进程并立即重发快照，两者只写本曲值，任何模式都要求有当前歌曲、歌词引用和一致的预期指纹；配置对话框按歌词引用写本曲值走 `SetOffsetForTrack(provider, trackId, offsetMs)`（决策 79）。2 秒健康检查只做 daemon pid 存活检测。不碰 SQLite 这一条的唯一例外是配置对话框中的 `GlobalConfig`：它为同步报告保存失败而直连 `LyricStore`，成功后以 `RefreshGlobalOffset` 通知 daemon 调用只写快照的窄重发布函数；该函数校验当前 MPRIS 指纹仍与已解析状态一致，绝不借偏移刷新触发完整解析。通知失败不改变已经成功落盘的设置，下次 daemon 启动会读取它。因此常驻组件里 `LyricStore` 只有守护进程与配置对话框两类调用方（一次性导入工具 `tools/import-waylyrics` 也直接写库）。`Control` 接口另有四个只管记日志、不写任何状态的方法（决策 75）：`NoteConfigChange`/`NoteSaveFailed`/`NoteRestartRequested`/`NoteRestartFinished` |
| 56 | **MPRIS Position 与锚点永远同刻采样**：每次位置轮询都同时更新 `positionUs` 与 `anchorMonotonicNs`；跳变判据只决定是否发布状态，不得决定缓存配对是否自洽。媒体指纹和 `m_lastSample*` 跳变检测逻辑保持独立 |
| 57 | **歌词源配置是顺序与启用集合两个维度**：`providers/order` 保存全部源的稳定顺序，`providers/enabled` 保存勾选集合；设置页使用可拖拽、可勾选列表且至少保留一个可见源。守护进程的 `AvailableProviders` 经 D-Bus 提供它支持的全部源（包括未启用源），与 Resolver 的启用解析链严格分离；否则重启后被禁用的源会从设置页消失、无法重新启用。停机时前端退回静态列表；保存必须原样保留未知 id。空顺序/空启用结果回退内置默认并写日志。例外是一个源都装配不出时（例如本地源已停用，同时代理地址非法或网络源地址全部无效），daemon 记一条 warning，并把本地源放进链中，不论它是否启用——本地源总能找音频同级的 sidecar，解析链不能为空 |
| 58 | **本地歌词是可搜索 provider**：默认顺序为 `local → netease → amll → qq`，升级旧顺序时自动前置并启用 `local`。先尝试本地音频同级 sidecar，再递归扫描配置的歌词目录；sidecar 无有效时间行时不得遮蔽目录内的有效匹配。本地路径优先使用有效且存在的 KDE 私有 `kde:mediaSrc`，否则回退到标准 MPRIS `xesam:url`，只影响查询输入而不改变指纹/曲目身份语义。只收录可读 `.lrc`，目录状态由相同文件集合的相对路径、大小和修改时间组成 `cacheVersion()`；版本变化时才重新解析文件名和 LRC `[ti:]`/`[ar:]`/`[al:]`/`[length:]` 建立内存候选索引，版本不变时复用，并像 AMLL 一样只把排名最前的一批交给 Resolver 复核。Resolver 的一次 provider 尝试只读取一次版本，异步获取后的竞态检查使用 provider 已知版本，不重复扫描本地目录。对本地音频的查询从搜索到获取、空歌词及过滤后为空的全部失败路径都不写 provider 负缓存，因为新增或原地修复 sidecar 不会改变目录版本，旧失败不得抑制新内容 |
| 59 | **手工覆盖不是 provider 能力**：`overrideFor` 从 `Provider` 接口移除，覆盖读取器位于 `core/store/` 并由 Resolver 在缓存正文之前独立调用。`overrides/<provider>:<track-id>.lrc` 的路径与行为保持不变（解析约定见决策 62） |
| 60 | **强制切源进度由快照表达**：`lyric.switchingProvider` 非空表示指定源的强制解析仍在进行；部件据此禁用所有来源命令并显示目标源，Resolver 成功或失败都清空该字段。旧歌词在有效时继续显示，不使用前端固定超时猜测后端状态 |
| 61 | **日志格式与优雅退出**：`[time] type category message` 是日志文件以及 stderr 被重定向到文件/管道时的形态，tty 与 journald 下的形态见决策 64。`Resolver` 的每次解析以 `#<generation> ` 前缀关联同一请求的全部日志行，取消（如播放器消失）也会消耗一个编号，不产生对应的 `resolve:` 行，因此编号本身不连续。字段一律 `key=value`；可能含空格的字符串值（`fingerprint`、`title`、路径、以及任何来自 D-Bus 调用方的字符串）经 `quoted()` 转义为带引号的值——D-Bus 调用方字符串可被劈行伪造出多余的 `key=value`，本地文件名可含空格，不转义会被当作多个字段误读。info 级只在一次解析/发现事件的起点、经过的关键节点、终点各打一行，且是用户能感知的动作（触发原因、候选数与选中结果、最终来源）；debug 级解释「为什么」（候选打分明细、原始标题/艺人、缓存查找细节、索引变化重试），默认关闭，`logging/debug` 或 `QT_LOGGING_RULES` 打开。同一原则下，Resolver 的 `resolve:` 起点行在 `music=false` 时不带 `title=`/`artist=`，只有确认是音乐才记录曲目信息；MPRIS 的 `filtered` 行同理在 info 级出现但不带标题——非音乐来源的标题多是浏览器里的视频名，不该默认写进 journal，标题只出现在 debug 级的 `metadata changed` 行。严重级按「是不是系统故障」判定，而不是按「是不是导致退出」：「另一个实例已在运行」是良性的启动竞争，记 warning——退出码仍为 2，`Restart=on-failure` 依据的是退出码而不是日志级别，两者不可混为一谈；`qCCritical` 只留给打不开歌词库、注册 D-Bus 接口失败这类真实故障，因为 critical 映射到 `LOG_CRIT`，会进入 `journalctl -p 3 -xb` 这种「系统哪里出问题了」的排查视图。daemon 收到 `SIGTERM`/`SIGINT` 时经 self-pipe 在 Qt 事件循环里优雅退出（打印 `stopping reason=SIGTERM`/`SIGINT` 后 `QCoreApplication::quit()`），不依赖默认信号处置；安装点在单实例锁获取成功后立即执行，早于 store/resolver/D-Bus 初始化，缩短「默认处置」窗口，且不在 `--explain` 路径安装 |
| 62 | **本地与手工覆盖 LRC 的双语约定**：本地歌词目录、sidecar 与 `overrides/<provider>:<track-id>.lrc` 都识别 LDDC / 163MusicLyrics 一类工具导出的双语 LRC——相邻两行时间戳相同时，第一行为原文、第二行为译文。解析先复用 `LrcParser::parse()` 得到已排序、已应用 `[offset]`、已确定结束时间的行序列，再按 `startMs` 切出连续 run；run 内前两行任一带 `credit` 标记或经 `looksLikeCredit()` 判定像制作人员署名时，整个 run 原样保留——这组行是否会被随后的「过滤开头制作人员」逻辑再处理掉，取决于 `lyrics/filterLeadingCredits` 开关（默认开）：关闭时同样原样保留，只是不再被该逻辑过滤。否则两行文本相同则只留第一行，不同则第二行并入第一行的 `translation`，run 中第三行起一律丢弃。`looksLikeCredit()` 从 `filterLeadingCredits` 的行内判定中抽出并导出，两处判据保持同一套，但不带决策 29 的「前奏区」上限——这里安全，因为守卫误命中的后果只是「不配对、原样保留」，永不删行，与决策 29 针对「正则误伤真歌词是无声的数据损坏」的场景不同。新入口 `LrcParser::parseBilingual()` 只用于 `LocalProvider::fetch()` 与 `LyricOverrideStore::lyric()`；`candidateForFile()` 与网易云路径（`parse()`/`merge()`）不受影响。丢弃的行数经可选出参回传，`core/` 无日志分类，由 `providers/local`（`lcLocal`）与 `daemon/src/resolver.cpp`（`lcResolver`）在各自调用处记 debug 日志。`[offset]` 为负把多条不同时间戳的行截到 0ms 时形成的人为 run 按普通 run 处理、不特判：这类输入本身病态（偏移量超过了开头几行的时间戳），配对前这组行本来就只显示 run 最后一条，配对后显示的变成第一条并带译文——两种行为都有损，只是丢的行不同，不值得为病态输入加特判 |
| 63 | **网络代理三档、daemon 全局生效、解析失败即熔断**：`network/proxyMode`（`none`/`system`/`manual`，未知值按 `none` 处理并 `qCWarning`）与 `network/proxyUrl` 是 daemon 全局设置，经进程级代理对网易云、AMLL 与 QQ音乐三个网络 provider 生效（含 `--explain` 命令行路径），**不做回环地址例外**——`127.0.0.1` 目标同样走代理。地址解析放在 `core/config/proxyspec.{h,cpp}`（`ProxySpec`，仅依赖 `QUrl`/QtCore），前端校验（`BackendConfig::proxyUrlError`）与 daemon 解析共用同一份逻辑，避免「UI 判定合法、daemon 判定不合法」两套标准。`manual` 模式解析失败是 fail-closed：网易云、AMLL 与 QQ音乐视为未选中（效果等同 `providers/enabled` 未勾选它们），本地 provider 不受影响。失败原因只记枚举名；原始地址经 `ProxySpec::redactedForLog()` 处理后才写日志——只有 `QUrl` 认出 authority（`scheme://host[:port]`）时才用 host/port 单独重拼一个新地址，从不读取原始输入的 path/query/fragment/userinfo，凭据无论落在其中哪一处都进不了日志（`QUrl::RemoveUserInfo` 单独用不够：地址漏写 `//` 时凭据会被 `QUrl` 当成 opaque path 的一部分，`RemoveUserInfo` 认不出它是 userinfo）；authority 缺失或重拼结果仍含 `@` 时返回空串，此时只记字符串长度，不回显任何原文。凭据（`user:password@host:port`）落盘为明文，配置页说明与 README 均需提示这一点。SOCKS5 一支使用 `QNetworkProxy::Socks5Proxy` 的默认 capabilities（含 `HostNameLookupCapability`，见 Qt 文档 `QNetworkProxy` 页），目标主机名交由代理端解析，不在本机查询。生效方式与其余后端设置一致——保存并重启服务，无热加载 |
| 64 | **日志输出形态按 stderr 的实际去向三分**：`isatty(2)` 为真走 ANSI 彩色并保留 `[时间] 级别 分类` 前缀；非 tty 且 `$JOURNAL_STREAM` 的 `device:inode` 与 `fstat(2)` 得到的 stderr 一致时判定为 journald，此时逐行加 syslog 优先级前缀 `<N>` 并去掉自带的时间戳与级别（journald 本身已记录这两项，重复渲染正是要消除的冗余）；两者都不满足（重定向到文件或管道）时用纯文本格式。判定用字符串相等比对 `device:inode`，不对环境变量做数值解析；`$JOURNAL_STREAM` 缺失、畸形或不匹配一律退回纯文本，不静默进入错误形态。**优先级映射直接取 Qt 自己 journald 后端的取值**——debug=7、info=6、warning=4、critical=2（`LOG_CRIT`）、fatal=1（`LOG_ALERT`），**不是直觉上的 `LOG_ERR(3)`**：`qInstallMessageHandler` 安装之前（`QCoreApplication` 构造期间，例如 Qt 自己的 locale 警告）产生的日志走 Qt 原生 sink、用的就是这套取值，自研映射若另选一套，同一份 journal 里同一严重级会分裂成两个优先级，`journalctl -p` 的结果将取决于日志发生在安装前还是安装后。这五个数字不得按「LOG_ERR 才对」的直觉改回。分类显示名在三种形态与日志文件里一律去掉 `plasmalyrics.` 前缀，但 `QLoggingCategory` 的真实名字不变——`QT_LOGGING_RULES`、`daemon/plasma-lyricsd.categories` 与用户既有 `qtlogging.ini` 都依赖真实名。`QT_MESSAGE_PATTERN` 被设置时消息主体改用 `qFormatLogMessage()` 渲染（stderr 三种形态与日志文件一致），此路径下 `%{category}` 保留**真实**名：那是 Qt 自己的语义，且真实名正是用户要粘进 `QT_LOGGING_RULES` 的字符串，在这条逃生舱上剥皮是主动做坏。journald 形态下多行消息的**每一行**都加前缀，不只首行——续行若无前缀会退回 journald 默认优先级，更要紧的是续行文本以 `<数字>` 开头时会被 journald 当作真的优先级标记解析（默认 `ForwardToWall=yes` + `MaxLevelWall=emerg` 下 `<0>` 会 wall 广播到该用户所有已登录终端），逐行占位从结构上封死这个注入口；`QT_MESSAGE_PATTERN` 用户可控，可达性不为零。消息处理器**无条件**安装（不只在 `logging/fileEnabled` 为真时安装），代价是默认配置用户得不到 Qt 原生 sink 的 `QT_CATEGORY` 结构化字段（`CODE_FILE`/`CODE_LINE`/`CODE_FUNC` 在 Release 构建下本来就不存在，项目未定义 `QT_MESSAGELOGCONTEXT`），换取的是跨发行版行为确定：链式调用 Qt 默认 handler 的方案会让日志形态取决于打包者有没有给 Qt 编 journald 支持，而 AUR 的源码包在用户机器上编译，打包环境不由本项目控制。格式化逻辑抽到 `daemon/src/logmirrorformat.{h,cpp}` 的纯函数，`isatty`/`fstat` 探测、全局状态与 I/O 外壳留在 `main.cpp`；`mirrorMessage` 是**全体用户**默认路径上的代码，4 种目的地（tty/journald/纯文本 stderr/日志文件）× 2 种 `QT_MESSAGE_PATTERN` 状态的矩阵必须由单元测试覆盖，因为格式回归是静默的——处理器自己吞掉自己的输出，没有别的机制能发现。测试目标统一设置 `LC_ALL=C.UTF-8`：带 journald 支持的 Qt（Arch 的是，Debian 13 的 `libqt6core6t64` 6.8.2 不是）只在进程有控制终端、stderr 是 tty 或设了 `QT_FORCE_STDERR_LOGGING=1` 时把消息写到 stderr，否则经 `sd_journal_send()` 写进 journal；ctest 用管道收集输出，stderr 不是 tty，所以没有控制终端的 ctest 运行（例如 agent 的 shell）里，每个测试二进制启动时的 Qt locale 警告都会进开发者真实的 journal，而 `sd_journal_send()` 不看 `DBUS_SESSION_BUS_ADDRESS` 也不看 XDG 目录，任何进程级隔离都拦不住它；从终端直接运行时它照样写 stderr |
| 65 | **译名括号靠查询侧变体处理，且只在精确命中时算数**：查询标题的尾部括号内**不含**版本标记词时，剥离括号后的主体作为**额外变体**参与打分，与候选侧（`candidate.title` + `alternateTitles`）取最大。判据是**反向**的——用 `versionEvidence()` 词表 ∪ `cleanTitle` 正则的标记词（`伴奏\|纯音乐\|live\|版\|ver\.?\|cover\|remix`）取**并集**，两份任一认为是版本标记就不剥离。不单独用一份：`版`/`ver` 只在 `cleanTitle` 里有，`歌名 (2024版)`、`Song (Ver. 2)` 会被 `versionEvidence` 判成「无版本标记」而错剥，捅穿决策 54 的版本区分；守卫宁可漏剥（退回 not-found）也不能错剥（选错版本）。**不得改 `versionEvidence()` 自身的词表**，那会连带改变 `VersionTier` 分类。**剥离变体只有相似度精确等于 1.0 时才参与取最大**：剥离后的主体更短，短串被长串包含的概率大得多，`textSimilarity` 的包含快路径会让 CJK 短标题轻易过标题阈值（如 `心跳 (跳动的心)` 选中同歌手的无关曲目 `心跳吧`）。做成「不采纳」而不是「先抬分再靠闸门拒绝」，因为后者会改变排序。**「括号内文本本身」不作为第三个变体**，因为 `Song (Intro)` 会和同专辑无关的 `Intro` 曲目同分，而 Intro/Interlude/Outro/Skit 正是专辑里最常见的短曲名。**时长可比较时一律以时长为准；只有在时长不可比较时，才看非剥离路径本身是否已经够格**：`ScoreBreakdown::titleViaGlossVariant` 标记「哪个变体胜出」，`passesGlossVariantGate` 把判定交给与另外两道闸门共享的 `strippedVariantDurationGateOutcome`——**先看 `durationComparable`**，为真则只按时长差是否在 `kStrippedVariantDurationWindowMs` 内判（复用决策 12 的最佳档窗口，不新造常数），**为假才**轮到 `nonStrippedMatchAloneIsAcceptable`（决策 66）的逃生口：非剥离路径自身已跨过两道验收线就放行，否则拒绝。整体 AND 进 `isAcceptableMatch`，不要求调用方自己记得加。起因是「同艺人 + 剥离后主体字面撞车」的错歌总分就能过线，时长分的权重太小，拦不住。**时长未知时不得无条件放行**，否则缺时长的候选就是绕过闸门的通道。不用 album 做替代佐证，因为最常见的碰撞形态恰恰是同专辑的 Intro/Outro/Skit 短曲，与正确答案共享专辑；不用候选侧 `alternateTitles`，因为它只对填 `transNames` 的网络源有意义；不用曲目编号，因为要扩 `Candidate` schema；不用语种/字形判断，因为只覆盖日→中。**代价**：AMLL 索引不提供时长，该源上这条修复只能靠决策 66 的逃生口；缺 `[length:]` 标签的本地 `.lrc` 同样如此（sidecar 路径不受影响，它直接拷贝 `query.lengthMs`）。拒绝原因因此分成 `gloss-duration-threshold`（时长已知但超窗口，不可操作）与 `gloss-duration-unknown`（任一侧缺时长，用户可补 `[length:]` 标签）。`titleVia=` 相应加入 `gloss` 分量（与 `alias` 组合为 `alias+gloss`，拼接写法见决策 70）；平手时优先非剥离变体——闸门的语义是「这次匹配**依赖了**剥字符才成立」，存在等分的非剥离路径就说明它不依赖。**`chooseMatch` 的 Default 分支遍历排序结果，但只跳过被闸门取消资格的候选**：否则一个排第一、被闸门拒绝的候选会让整次匹配返回 none，把排第二的合格候选埋掉。**跳过范围必须限于闸门，不能用 `isAcceptableMatch` 整体跳过**：排序键是 `total` 而标题阈值不是，首位候选可以总分最高却栽在标题阈值上，整体跳过会把「不给歌词」变成「给一首错歌词」。阈值失败时用 `break` 而非 `return`——本地化标题兜底（决策 45）是独立判定，不得被连带截胡。**诊断必须跟得上**（决策 46）：`--explain` 提供 `--length-ms` 选项（具名而非第三个位置参数，因为 ARTIST 本就可选）；不传时长时凡需剥离才能匹配的候选一律显示 `gloss-duration-unknown`，本地化标题兜底同样无法复现，与守护进程实际行为相反。`title variants:` 行列出实际参与打分的全部查询侧变体。**性能**：打分是热路径。`queryTitleVariants` 只依赖查询标题，必须在 `rankCandidates` 里算一次传入，不得在 `scoreCandidate` 内每候选重算；`versionEvidence()` 与 `normalizeSearchText` 的正则都必须是 `static const` |
| 66 | **艺人拼进标题靠候选相关的第三个标题变体处理，门槛复用决策 65**：播放源偶尔把艺人名拼进标题字段（如查询 `title="浴火者 被遗忘者的哀伤" artists=["北山薇"]`，候选 `title="浴火者" artists=["被遗忘者的哀伤","北山薇"]`）。**与决策 65 的变体不同，这个变体是候选相关的**：查询标题的尾部连续 token 只有在能与某个候选的艺人字段完整匹配（`normalizeSearchText` 后相等，不接受包含/部分匹配，否则「浴火」会误配「浴火者乐队」）时才被剥离，因此不能在 `queryTitleVariants()` 里一次算好，只能在 `scoreCandidateWithVariants` 内部按候选现算——`title variants:` 那一行因此**不会**列出它，`--explain` 只能在每个候选自己的 `titleVia=artist-strip` 里看到它。**分隔符是本条自己的一套**：空白、`/`、`-`（`titleStripTokens`），不沿用 `cleanArtists` 的那一套，因为两者服务不同的字符串（标题 vs 艺人字段）。**只剥尾部、不挖中间**，且返回每一种能让尾部整体匹配上某个艺人的切法，不只试最长的那种：查询 `A B C` 对候选标题 `A B`、艺人 `["C","B C"]`，只试最长尾缀会剥出 `A` 而漏掉正确切法。**剥离变体只在与候选标题精确相等时才参与取最大**（理由同决策 65），多算的错误切法因此自然出局。**平手时优先非剥离路径**的判据从「非 gloss」推广为「非任一剥离变体（gloss 或 artist-strip）」：候选的主标题只靠 artist-strip 打平、但某条 `alternateTitles` 与查询原标题精确相等时，后者才是不依赖剥离就成立的证据。**独立证据背书复用决策 65 的常量与窗口**（`kStrippedVariantDurationWindowMs`）：`ScoreBreakdown::titleViaArtistStrip` 标记这类匹配、`passesArtistStripGate` 把关，AND 进 `isAcceptableMatch`，并同在 `chooseMatch` Default 分支的跳过集合里。拒绝原因分为 `artist-strip-duration-threshold` 与 `artist-strip-duration-unknown`，`--explain` 的时长未知提示覆盖全部 `-unknown` 原因（连同决策 70 的候选侧闸门）。`titleVia=` 对应加入 `artist-strip` 分量。**时长门只管「靠剥离才匹配上」的候选，不是「哪个变体胜出就要查时长」**：查询 `Bohemian Rhapsody Queen`（或 `Bohemian Rhapsody (Queen)`）对候选 `Bohemian Rhapsody`/`["Queen"]`，非剥离变体本身已够格，只是剥离变体得分更高，不该因时长未知被拒。因此另有 `ScoreBreakdown::titleWithoutStrip` 并行跟踪「只用非剥离变体能打到的最高分」，`nonStrippedMatchAloneIsAcceptable(score)` 判定它是否独立跨过 `kTitleAcceptanceThreshold` 与 `kTotalAcceptanceThreshold`。**这道逃生口只在时长不可比较时生效**（两道闸门共用，见 `strippedVariantDurationGateOutcome`）：「佐证不可得」与「佐证可得且为负」不是一回事。时长已知时也放行的话，`ARC Raiders (II)` 会在候选池缺正确曲目时选中时长明显不同的纯乐器版 `ARC Raiders`，正是决策 45 的反目标。**在 AMLL 与缺 `[length:]` 的本地 `.lrc` 上，这道逃生口就是整道门**，因为 `durationComparable` 在那里恒为假。**「非剥离变体够格」还要看是否靠 `alternateTitles` 撑起来**：若够格分数来自某条 `alternateTitles`（`ScoreBreakdown::titleWithoutStripViaAlternate` 并行跟踪，与 `titleViaAlternate` 分开记，因为实际胜出的变体可能是主标题的剥离命中）且该候选 `artists < kAliasArtistThreshold`，闸门仍必须要求时长：否则一个艺人完全不对的翻唱可以靠主标题剥离把 `titleViaAlternate` 从真变假，绕开决策 45 的别名艺人闸（`artistStripEscapeHatchDoesNotResurrectAWrongArtistAlternateTitleCover`／`glossEscapeHatchDoesNotResurrectAWrongArtistAlternateTitleCover` 钉住）。**诊断可读性**（决策 46）：`--explain` 的候选行在 `titleVia` 含剥离分量时另打 `plainTitle=`（即 `titleWithoutStrip`）与 `durationGate=`（`within-window`/`outside-window`/`bypassed`/`required` 四态，直接调用 `strippedVariantDurationGateOutcome`，不另写一套推导）。不直接打印 `nonStrippedMatchAloneIsAcceptable`，因为时长已知时它不是决定闸门是否生效的条件，会与实际判定相反。**不做**：不碰 `cleanTitle`/`normalizeSearchText`/`splitTrailingGloss` 的既有行为；不引入编辑距离或 LCS 之外的模糊匹配（本条只认 token 级完整相等）；不动 AMLL 的 `MatchPolicy::PreserveVersions` 分层 |
| 67 | **`players/blacklist`、`filter/musicUrlPrefixes` 与 `filter/platforms` 用伴生布尔键表示「显式设为空」，不靠值本身区分**（`SOURCE_FIXES_PLAN.md` 的 D4 与 Q24）。起因：`QSettings` 的 INI 后端（Qt 6.11.2）把空 `QStringList` 写成字面量 `@Invalid()`，读回时 `contains(key)` 为真但 `value(key)` 是**无效** `QVariant`——「用户存了空列表」与「值损坏/从未真正写入」在 INI 里是同一个字面量，无法靠值区分，默认黑名单 `org.mpris.MediaPlayer2.kdeconnect.*` 因此会被静默清空。**读取**（`core/config/stringlistsetting.{h,cpp}` 的 `StringListSetting{key, explicitEmptyKey}`）：优先级是「`key` 有效值 > marker（`players/blacklistEmpty` / `filter/musicUrlPrefixesEmpty` / `filter/platformsEmpty`）> 内置默认」，不是 marker 优先：人手改了 `key` 却忘了删旧 marker 时，尊重刚打的字面值。读取时丢弃空字符串／纯空白条目：手写的裸 `key=` 解析出一个空字符串元素，而 `mprispolicy.cpp` 用 `startsWith(prefix)` 判断前缀，空前缀会把每一个带 URL 的播放器都判成音乐。表达「空」只认 marker。**写入**（`writeStringListOrEmpty`）：空值一律 `remove(key)` 改设 marker，绝不写 `QStringList()`，因此往返稳定且可手工编辑。**marker 比键本身更黏**：想手工恢复默认，删的必须是 `xxxEmpty` 这一行；只删 `key` 时读取仍是「显式设为空」。**迁移**只处理字面上仍无效的残留 `key`，天然幂等，配置目录只读导致迁移失败时静默无输出，`BackendConfig::load()` 里也调用一次以防设置对话框先于 daemon 重启打开。`players/blacklist` 与 `filter/musicUrlPrefixes` 用 `migrateLegacyInvalidEntry` 迁成「未设置」，内置默认恢复生效；`filter/platforms` 用 `migrateLegacyInvalidEntryToExplicitEmpty` 迁成「明确的空」。依据各自独立：<br>1. **`players/blacklist`**：用户明确要求恢复 kdeconnect 过滤。代价是 kdeconnect 转发的手机内容不再作为候选去搜索。<br>2. **`filter/musicUrlPrefixes`**：这个选择不可观测。内置前缀与 `platformRules()` 里 `netease` 的 `urlPrefixes` 相同，`MprisPolicy::musicRejectReason` 先查 `platformFor`，前缀循环对内置默认值不可达；它只是跟着 Q24 的分组。<br>3. **`filter/platforms`**：`platforms=@Invalid()` 唯一的产生方式是用户主动取消勾选两个平台，是真实用户状态，不是缺陷产物。<br>不以「文本框没有预填默认值、复选框有」区分三个键，因为文本框同样会被 `load()` 预填；不以「`@Invalid()` 会在此后每次保存时自我维持」区分，因为三个键都如此；不以严重程度区分，因为方向相反——已知平台被取消勾选时 `platform-disabled` 是**无条件**返回，该平台全部曲目被判为非音乐。**失效边界**：改名或移除一个已存的 platform id 时，两个复选框会读回「都未勾选」而用户从未碰过它们，第 3 条不再成立，需要重新评估；新增 id 不影响。**`Config::migrateLegacySettings()` 的调用点**紧贴 `config.policy()` 唯一的调用点 `MprisManager manager(config.policy())`，放在 `QLockFile` 抢锁成功之后：`--explain` 的全部出口都在锁之前 `return`，迁移若在锁之前，一个只读诊断命令会写盘且绕开单实例锁，与正在运行的守护进程竞争。两个 daemon 实例因此不会并发迁移；daemon 与设置对话框之间、两个设置对话框之间的竞争仍存在（`BackendConfig` 不持锁），已知、可自愈（迁移幂等）。**`providers/order`／`providers/enabled` 不加 marker**：对这两个键「空」从来不是合法意图，仍是「空即回退内置默认」，但写入侧同样不产生 `@Invalid()`。`providers/order` 为空时直接删键（`writeStringListNoInvalid` 的 `RemoveKey`），代价是 journal 里不再区分「用户清空过 order」与「从未配置过」。`providers/enabled` 改用 `KeepPresentAsBlank` 写成 `enabled=`：该键缺失的语义是「`providers/order` 全部启用」，删键会误入这个分支。**测试方法**：复现残留 `@Invalid()` 必须用 `QFile` 直接写字面量；同一进程内 `setValue(key, QStringList())` 后再读不会得到无效值，因为 Qt 的进程内 `QConfFile` 缓存直接交出序列化前的变体（`daemon/tests/tst_config.cpp` 与 `core/tests/tst_stringlistsetting.cpp` 都按此写法） |
| 70 | **候选侧译名括号，镜像决策 65 但作用在候选标题上**：QQ 会把中译名拼进非中文曲目的候选 `title`（如候选 `惑星ループ (行星循环)` 对查询 `惑星ループ`），决策 65／66 只处理查询侧，候选侧无人处理时会被标题阈值拒绝。新变体在 `considerTitle` 内部对每个候选标题／`alternateTitles` 字符串都尝试 `splitTrailingGloss`（原样复用，不改其谓词与词表），产生的剥离形式与既有查询侧变体做笛卡尔积打分；**只有精确等于 1.0 才参与取最大**，**平手优先**的判据推广为「查询侧与候选侧均未剥离」，`titleWithoutStrip`/`titleWithoutStripViaAlternate` 同样排除候选侧剥离。时长背书复用 `strippedVariantDurationGateOutcome`（同一常数、同一窗口）。闸门 `passesCandidateGlossGate` 与前三道一样进入 `chooseMatch` 的跳过集合：被它拒绝是「跳到下一个候选」，不是「结束整个循环」（决策 65）。拒绝原因的 `-threshold` 后缀同时用于走 `continue` 的闸门拒绝与会 `break` 的阈值失败，分组见 `core/match/matcher.h` 的原因清单注释。`titleVia=` 用 `+` 拼接 `alias`/`gloss`/`artist-strip`/`candidate-gloss` 分量，都没有时为 `title`；`--explain` 的 `plainTitle=`/`durationGate=` 触发条件同样包括 `titleViaCandidateGloss`。**`passesCandidateGlossGate` 另要求 `artists >= kAliasArtistThreshold`**（复用决策 45 别名艺人闸的常量）：候选 `Gunjou (Originally Performed by YOASOBI)`（`artists=["Backing Business"]`）剥离后精确命中查询 `Gunjou`，时长又恰好在窗口内，时长门分辨不出它是另一位艺人的另一份录音。拒绝原因因此三分：先查艺人下限（`candidate-gloss-artist-threshold`），达标后才轮到时长两态（`candidate-gloss-duration-threshold`/`candidate-gloss-duration-unknown`），避免把艺人不符误报成时长问题。**代价**：查询侧或候选侧缺艺人元数据时 `artistSimilarity` 返回 0，这条修复必然失效。**此门槛只加在候选侧、不加在查询侧**：用户播放伴奏带时查询艺人是 `Backing Business`、候选是 `YOASOBI`，给出原曲歌词正是用户想要的；候选侧剥离后艺人不符，则是拿另一位艺人的录音冒充查询请求的那首。**该艺人下限没有决策 66 那样的逃生口，这是有意的**：标题带括号、艺人不对的候选（如 `Bohemian Rhapsody (BR)`／`["Nobody At All"]`）会被拒，去掉括号的同一候选却可能靠标题包含关系通过，这处不对称予以保留。不用 `artists >= kAliasArtistThreshold \|\| nonStrippedMatchAloneIsAcceptable(score)`，因为括号越短 `titleWithoutStrip` 越高，逃生口会优先救活艺人下限本要拦住的那一类；不把下限扩展到不带括号的候选，因为那会改变每个候选在每个来源上的匹配结果，且 `alternateTitle` 路径本就由别名艺人闸单独把关。**残余风险（接受，已钉成显式用例）**：`Karaoke`／`Inst.`／`feat. X` 均非版本标记，会被剥离；平手优先非剥离把风险收窄到「候选池恰好缺失精确曲目」这一种情形，危害上限是同一录音的另一剪辑。QQ 源的纯音乐占位判定 `isInstrumentalPlaceholder`（决策 68）只能部分削减 `(Inst.)` 的危害：它发生在 fetch 阶段，错误的 track id 已写入指纹映射，要等用户手动「重新搜索歌词」才清掉。**不收紧 `splitTrailingGloss`**（§8 同名一行）：它同时被 `searchKeywords` 用来构造发给 provider 的查询串，收紧谓词会改变**哪些候选能被召回**，而差分回放只能对着已录制的固定候选池重放，看不到这个效应；它还被决策 65／66 的查询侧闸门共用。不整批收紧全部残余风险词，因为大概率净退步；日后要收紧，可辩护的子集只有 `Reprise` 和 `翻自`，不含 `feat.`／`ft.`，因为 `X (feat. Y)` 与 `X` 通常就是同一次录音。**性能**：`splitTrailingGloss` 在热路径上对每个候选标题都调用，跑正则前先看去掉尾部空白后的最后一个字符是不是右括号，不是就直接返回；这是正则匹配的必要条件，`QChar::isSpace()` 裁掉的空白也只会比正则的 `\s` 多，所以不改变结果。变体增加的打分组合数是结构性开销，残余很小。**不做**：不碰 `splitTrailingGloss`／`versionEvidence()`／`cleanTitle`／`normalizeSearchText` 的既有行为与词表；不新造时长窗口常数，也不放宽现有窗口；测试全部使用已录制的真实响应 |
| 68 | **QQ音乐是第四个独立歌词源，不是补词层**：自己的 trackId、自己的 `(provider, trackId)` 偏移、走既有匹配器、参与既有串行回退链，默认排在链末尾（`local → netease → amll → qq`），不跨源拼接正文与翻译（决策 4）。已有配置不自动启用它：既有 `providers/order` 里没有 `qq` 时守护进程不装配它；设置页把它追加在源列表末尾：配置里已有 `providers/enabled` 时它显示为未勾选，没有这个键时显示为勾选；两种情况都要在设置页保存并重启服务后，它才写进 `providers/order`、由守护进程按勾选状态装配。沿用决策 23 的源码模块扩展：固定编译，通过运行时配置启停。**搜索的门槛是请求形状，不是 TLS、也不是设备身份**：必须同时满足 Mobile 方法 `DoSearchForQQMusicMobile` + 完整 mobile `comm` 块（`ct`、`cv`、`v`、`uid`、`tmeAppID`、`format`/`inCharset`/`outCharset`）+ 一个**存在且非空**的 `QIMEI36`；三者缺一都只回空结果而非错误。`QIMEI36` 的**值从不被校验**，因此**不实现 QIMEI 设备注册**，用固定占位常量，也**不做任何 TLS 指纹伪装**——普通 `QNetworkAccessManager` 可用，两者都是用户明确排除项。`searchid` **不是自由 nonce**：它是打包的三段字段 `<1..20> * 2^54 + <22 位随机> * 2^32 + <当日毫秒>`，高位段为 0 时服务端直接拒绝，计数器或裸时间戳正好落进这个洞；固定值可接受，服务端不要求每次不同。**失败判别看 `meta.is_filter` 而不是结果数**：`0` 表示请求被接受，此时 `sum=0` 才真的是「没有这首歌」；`-12`（配 `req_code=2001`）是瞬时限流，必须重试；触发限流的间隔没有测出规律，所以退避取观测到的最保守间隔，不编造速率模型；其余任何负值（如 `-2` 请求形状不被接受、`-9` 字段畸形）是基础设施故障，必须**单独记 warning** 并原样上报，否则**钉死的客户端版本被停用时与冷门歌曲完全同形**，故障不可诊断。**QRC 解密必须自行实现**（决策 71），留在 `providers/qq/`；解析器 `QrcParser` 放 `core/lyric/`（纯解析、无网络无密码学）。**QRC 正文不能用 XML 解析器读**：正文在 `LyricContent` 属性里而属性值规范化会把换行全部变成空格（XML 1.0 §3.3.3），整首歌会塌成一行；且整个歌词响应包在 XML **注释**里，符合规范的解析器根本看不到元素。手工取属性再反转义五个预定义实体。**属性值止于其后（可隔空白）紧跟 `/>` 的那个 `"`，而不是第一个 `"`**：QQ 在正文和 `[ti:]`/`[ar:]`/`[al:]` 标签里写未转义的 `"`，止于第一个会截断歌词甚至一行不剩。这条规则依据已录载荷的形态，不是格式保证；单独的 `>` 不算结束。**`(起始,时长)` 只有起始落在本行 `[行起始, 行起始+行时长]` 之内才是字的时间戳**：窗外的同形文字（如 `(1,2)`、`(2020,1)`）留作所在字的文字而不拆字，行末最后一个时间戳之后含这类文字的一段并入最后一个字；窗口不设容差，因为已录载荷里没有起始落在窗外的字。不用「两个括号组相邻」判定，因为真实载荷里有空文字的字（`[6539,1474](7592,421)`）和只含空白的字。整行没有窗内时间戳、或行时长为 0 时，仍把每个括号组都当作时间戳，不因此丢字。`contentts` 是**明文** LRC，`content` 与 `contentroma` **都是**加密 QRC。**罗马音按时间对齐、不能按下标**：`contentroma` 是逐音拍的（`惑` 一个字对 `wa `+`ku ` 两拍），token 数与正文不等；归属规则是取 token **中点**，落到「`startMs` 不大于它的最后一个词」上，中点落进两词之间的空隙时归给**前一个**词。不用 start 对齐，因为两份载荷各自取整差 1 ms 就会让大量 token 归到另一个词上。行对齐用带容差的双指针而非下标配对；翻译对齐同样要容差，因为 LRC 时间戳最细到厘秒而 QRC 到毫秒，`LrcParser::merge` 的精确相等会漏掉大部分行（容差见 `qrcparser.cpp` 的 `kCompanionToleranceMs`、`kTranslationToleranceMs`）。`//` 是 QQ 的「本行无翻译」占位符，必须丢弃。**罗马音存词级也存整行**（用户决定）：`LyricWord::romanization` 与 `LyricLine::romanization`，后者由前者依次拼成，因此二者不可能不一致。两者在 JSON 里**缺省不写键**（不像 `translation` 写显式 null），因为几乎没有源填这个字段，恒定写出会让快照与缓存平白变大；缺键与 null 读回同为未设置。**不需要 schema 迁移**：行以 JSON blob 存在 `lyric` 表的 `origin` 里，旧行只是没有该键。**曲名行与制作人员行是带时间的正文行**：曲名行按文档自带的 `[ti:]`/`[ar:]` 判定而不是形状——它常无冒号；且**不能拿两半去逐字比对标签**，`[ti:]` 常带正文行没有的副标题（`万物有灵 (剑灵八职业同人曲)` 对 `万物有灵 - 洛天依`），因此艺人半必须精确相等、标题半只要求互为前缀。其后的署名行按形状标记，但**只在开头连续段内**，且判据比 `looksLikeCredit()` 宽（QQ 写的是 `Lyrics by：MSR Studio`，头部有空格）；**不放宽那个共享判据**，因为会改变其余每个源的过滤结果。**匹配不得引入包含式判据**：它在该源上只带来错配（`万物有灵` 匹到无关的 `万物有灵人有情`），交给既有匹配器即可。`scroll` 属性只预示 QRC 是否存在，不是保证，**因此判定由正文本身做出**：正文全为十六进制即按加密 QRC 处理，否则按明文 LRC 处理；`scroll` 只在与正文不一致时记一条 debug 日志。单看 `scroll` 会在它出错时丢掉整首歌，其中一个方向还是静默的。退回整行歌词**是常态而非异常**，日志用 debug。纯音乐曲目该源返回一行「此歌曲为没有填词的纯音乐」，必须按「没有歌词」处理，否则它会作为整首歌唯一一行显示出来。曲目 id 用搜索结果的**数字 `id`** 而非 `mid`：歌词接口收到 songmid 会回 `musicid="0"`。**版本停用风险**：请求钉死客户端版本常量（`qqprovider.cpp` 的 `kClientVersion`、`kClientType` 与 UA），腾讯停用该版本时预期表现为 `is_filter` 变成某个负值，上面的判别正是为此而设 |
| 71 | **QRC 解密的实现与验证边界**（使用这套解密的歌词源本身见**决策 68**）。**必须自行实现**：非标准三重 DES（密钥 `!@#)(*$%123ZXC!@!@#)(NHL`，顺序 key3 解 / key2 加 / key1 解）后接 zlib，偏离标准 DES **五处**——`S2[23]=15`（标准 14）、`S4[53]=10`（标准 1）、PC-2 的 D 半区取 `pos-27`（标准 `pos-28`）、密钥按两个**小端**字读入，以及非标准的 IP 与逆 IP 表，任何现成密码学库都做不了。**错表不会安静地产出看似合理的乱码**：密文之下是一个 **zlib 流**，要么解压成功且明文逐位正确，要么在头部校验或 Huffman 码合法性上响亮地失败，不产生任何输出；流提前结束时解压循环返回 `the zlib stream ends mid-payload`，也没有路径会交出部分明文。**测试必须把密钥编排（覆盖小端读入与 PC-2 偏移）与单块密文（覆盖 S-box 与 IP）分开钉死**：端到端只能说明「有一处错了」，分开钉死才知道**是哪一处**。单块向量要挑对 `S2[23]` 敏感的输入，`0x0001020304050607` 不敏感；`tripleDes(全零块)` 是本套测试中唯一能捕获该行的单块向量，删掉它会失去对一处被改 S-box 的单块覆盖。`decryptsRealPayloadsExactly` 是 data-driven 的（每份载荷一行），每一行都能独立捕获全部五处偏离；不能写成循环加 `QVERIFY2`，因为 `QVERIFY2` 失败即从测试函数返回，后面的载荷不会执行。**已知边界**：① 与参考实现逐字节一致，证明的是**移植保真，不是这套表就是腾讯在用的表**——参考实现 `qrc.py` 移植自另一个项目的 Rust 实现，本项目的 C++ 又移植自它，上游共有的错误能同时躲过比对；真实载荷能解出良构、语义连贯的歌词与罗马音，是这套表可用的依据。② 端到端比对钉住的是三把固定密钥产生的**轮密钥**，不是密钥编排表本身：一张不同、但对这三把密钥产生相同编排的 PC-2 与之无法区分，也无害。③ `sBoxIndex`／`applyPBox`／E-box／分块逻辑出错时同样位于 zlib 之前、理应同样响亮地失败，但这一点只有推理，没有逐项验证 |

### 工程结构
| # | 决策 |
|---|---|
| 13 | 内部歌词模型从第一天预留 `words: Option<Vec<Word>>`，逐字渲染由决策 69 实现。"拿不到词级数据"的判定只针对**网易云明文接口**（1.2 节：不返回 `yrc`），在那个范围内依然成立；词级时间轴改由 **QQ 音乐**（`core/lyric/qrcparser.cpp` 解出的 QRC）与 **AMLL 的 TTML**（`core/lyric/ttmlparser.cpp`）提供：是这两个数据源绕开了网易云那道限制，不是限制本身不成立 |
| 16 | 数据契约：推整首 + 时间锚点（见 2.2） |
| 17 | 布局重新设计（见 2.3），不照抄 nethogs |
| 18 | 配置分两份：后端全局一份 + 前端每实例一份；后端配置的编辑界面仍在 plasmoid 设置里，但要视觉上分开并标注"影响所有歌词部件"。**存储落点**：后端那份是 `QSettings` INI（`~/.config/plasma-lyrics/plasma-lyricsd.ini`——`backendconfig.cpp` 的 `settings()` 与 `daemon/src/config.cpp` 的 `Config::Config()` 构造的是同一个路径），前端那份是 kcfg（`<kcfgfile name=""/>`，落在 `plasma-org.kde.plasma.desktop-appletsrc` 里每实例自己的 `[Containments][…][Applets][…][Configuration][General]` 组）；全局偏移另存在 SQLite 的 `setting` 表里（决策 41）。**"每实例一份"是能力，不是缺陷**：同时摆一个桌面部件和一个面板部件是 §2.1 明写支持的用法（"部件实例只读快照、互不冲突，这正好满足『同时摆两个部件』"），此时两者的外观、文本、自动隐藏各自独立。设置对话框的五个分类（桌面外观 / 面板外观 / 文本 / 全局设置 / 歌词服务）里，只有「全局设置」与「歌词服务」两页跨实例共享，它们各带一条 InlineMessage 声明自己影响所有部件；只有这两页说话时，其余几页的沉默会被读成"共享"——设计是对的，界面失语。因此三个前端分类（桌面外观 / 面板外观 / 文本）各加一条 InlineMessage："这些设置只影响当前部件，其余部件不受影响"。「文本」页的键（决策 40、53）是一个实例的桌面与面板两种形态共用的，不是跨实例共享的，`ConfigText.qml` 的顶部注释也这样写，免得它自己变成下一个误解源。**做 form factor 感知**（桌面实例只显示「桌面外观」页，面板实例只显示「面板外观」页）：机制在 `config.qml` 一层——`ConfigModel` 上加 `readonly property bool onDesktop: Plasmoid.formFactor === PlasmaCore.Types.Planar`，两个外观 `ConfigCategory` 各自加 `id`（`desktopAppearance`/`panelAppearance`），`ConfigModel` 的 `Component.onCompleted` 里 `configModel.removeCategory(onDesktop ? panelAppearance : desktopAppearance)` 把不适用的那一个整条移除（判据是「非 Planar」而不是「等于 Horizontal」，垂直面板同样算面板）。**不用 `ConfigCategory.visible`**：`visible` 只过滤设置对话框侧栏的 `Repeater`，两处壳（`org.kde.plasma.desktop` 与 `plasmoidviewershell` 各自的 `AppletConfiguration.qml`）的 `Component.onCompleted` 决定初始显示哪一页时都直接读**未过滤**的 `configDialog.configModel.get(0)`，不检查 `visible`——只用 `visible` 会让面板实例每次打开设置都先落在被隐藏、侧栏无高亮的「桌面外观」页，需要用户自己点一下才能纠正。移除分类后 `get(0)` 在两种形态下天然就是各自对应的外观页：`Desktop appearance` 保持声明顺序第 0 位、`Panel appearance` 第 1 位，桌面落地「桌面外观」，面板落地「面板外观」。判断不放进两个页面文件：`tst_appearance.qml` 与 `tst_fontpicker.qml` 直接实例化的是 `ConfigDesktopAppearance.qml`/`ConfigPanelAppearance.qml` 这两个页面文件本身，从不加载 `config.qml`，两个页面文件因此不得引用 `plasmoid`/`Plasmoid`（`main.qml` 已有同一判据 `onDesktop: Plasmoid.formFactor === PlasmaCore.Types.Planar`，此处是配置目录下的第二处）。**时序依据**：`PlasmaQuick::ConfigView` 在 C++ 里先 `create()` 出 `config.qml` 的 `ConfigModel`（其 `Component.onCompleted` 同步跑完、分类已移除），随后才加载壳的 `AppletConfiguration.qml`，壳读到的 `get(0)` 已经是移除之后的结果；这一结果在 plasmoidviewer 的壳里核对过；`org.kde.plasma.desktop` 的壳决定初始页的代码与它逐字相同，未单独核对。**已接受的残留**：这条分支没有自动化测试覆盖（`config.qml` 引用 `Plasmoid`，QML 测试套件不实例化它）；另外，面板实例无法在设置页编辑 `desktop*` 键、桌面实例无法编辑 `panel*` 键：决策 31 的对称键仍然各自独立保存，只是这些键对该实例本就无效，在当前形态下不可见即不可改，部件在两种形态间移动后，另一形态沿用上次落盘的值。`Plasmoid`/`PlasmaCore` 的静态引用与限定调用 `configModel.removeCategory(...)` 的方法名已由 qmllint 覆盖（拼错方法名会报 `[missing-property]`），但 `desktopAppearance`/`panelAppearance` 这两个 `id` 参数本身不受 qmllint 覆盖（拼错时只在会取到该 id 的那种形态下抛 `ReferenceError`，两个外观页都留在侧栏）。**另一处残留**：`removeCategory` 只在 `Component.onCompleted` 时对 `onDesktop` 采样一次，不是响应式绑定——对话框开着时若形态发生变化，需要关闭重开设置对话框才会生效；同一部件实例的生命周期内 `formFactor` 不会变化，没有已知的用户可见问题。**明确不做跨实例共享外观**：那要把全部外观键搬去全局存储、再补一套变更通知（`BackendConfig` 全无通知路径，现有 UX 靠"改完重启 daemon"生效；跨实例的实时同步只有快照这一条，偏移变化也随快照到达各实例——全局值由 `GlobalConfig` 直写 SQLite 后通知守护进程重发快照，决策 55），换来的却是"两个部件必然长得一样"——而决策 31 的 `desktop*`/`panel*` 对称本来就是为"同一实例在两种形态下各有物理上合适的值"服务的，与跨实例无关；§0 也早把"后端配置全局共享导致多实例互踩"列为 Lyrica 的坑 |
| 21 | 命名：applet `io.github.swim233.plasma-lyrics` / QML URI `io.github.swim233.lyrics` / daemon `plasma-lyricsd` |
| 22 | `core/` 只依赖 QtCore 与 QtSql（SQLite 缓存），**禁 QtNetwork 与 QtDBus**——这条禁令就是"可测"的定义边界 |
| 24 | daemon 用 `systemctl --user enable --now` 启动（不用 D-Bus 自动激活：daemon 需要在没有任何前端时也持续跟踪进度）；**plasmoid 里必须做"服务没跑"的引导界面** |
| 31 | 桌面与面板**各一套完整外观配置**（kcfg 只有一个 `General` 组，两套键用 `desktop`／`panel` 前缀的驼峰键名区分，如 `desktopFontSize`／`panelFontSize`） |

### 外观
| # | 决策 |
|---|---|
| 25/32/36 | 可读性是**两个独立维度**：底板 `plate ∈ {none, ksvg, solid}`（**默认 `ksvg`**）× 描边 `stroke: bool`（**默认 `false`**——默认底板已足够压住壁纸，整行描边要 8 份 Text 副本，不该默认开）。**部件不自绘毛玻璃**（1.3：部件自己画不了；主题带 `blurred-*` 元素时由 shell 画），第三档是纯半透明色块。**`ksvg` 档的底板静止时由 plasmashell 画**（`Plasmoid.backgroundHints: DefaultBackground`）：shell 画的那份严格更好——主题带 `blurred-*` 元素时它带毛玻璃，applet 内部复制不了（决策 40）。其余两档 shell 必须让位（`NoBackground`），由部件自己画。**部件能自绘 `ksvg` 底板**（Plasma 6.7.4 / KSvg 6.29）：shell 画的底板**本身就是**普通 QML 里的 `KSvg.FrameSvgItem { imagePath: "widgets/background" }`（`BasicAppletContainer.qml:86-105`）——不存在什么 shell 特权机制；它随主题切换更新：`framesvgitem.cpp` 构造函数 `connect(m_frameSvg, &FrameSvg::repaintNeeded, this, &FrameSvgItem::doUpdate)`，`componentComplete()` 再接 `ImageSet::imageSetChanged`，`imageset.h:214-225` 把契约写在头文件里，配色方案切换由 `svg.h` 的 `colorsChanged()` 单独覆盖；也不会绕过框的内边距：`margins` 带 `marginsChanged` 信号（现成写法见 `ConfigOverlay.qml:75-92`、`Menu.qml:34-37`），`Menu`/`Popup`/`Dialog`/`DialogBackground` 整个 Plasma 对话框栈都是自绘、无一靠重建跟随主题。「手摆的 `KSvg.FrameSvgItem` 是一次性快照、主题切换后不跟随、会绕过框的内边距」这个说法不成立。桌面档 `ksvg` **仅在自动隐藏开启时**改由 `LyricsView` 自绘、`Plasmoid.backgroundHints` 相应切 `NoBackground`——因为 shell 底板是 applet item 的**兄弟**节点（`itemcontainer.cpp`），`opacity` 无论挂哪都淡不掉它；而 shell 画的那份严格更好，所以只在真需要它淡出时才接管，何时接管见决策 40；**面板档 `ksvg` 什么都不画**（面板容器只画整条面板的 `panel-background`，其 `AppletContainer.qml` 是无边框裸 `Loader`——「Plasma 主题」在面板里本来就名不副实，此处保持存量行为不变） |
| 26 | 副歌词（翻译或罗马音）"等号弱化"：默认同字号，副歌词降透明度（CJK 曲库下缩字号会造成字面大小突变）；副歌词的字族、字号、字重、斜体可以单独设置（决策 78） |
| 27 | 超长歌词三种全做：`fit`（HorizontalFit + 下限 60%）/ `wrap`（≤2 行）/ `marquee`，**默认 `fit`**。跑马灯模式下放得下的行居中，放不下时从左端开始滚动 |
| 28 | 切行动画三种全做：无 / 淡入淡出 / 上移推入，**默认桌面上移推入（`desktopAnimation=slide`）、面板淡入淡出（`panelAnimation=fade`）**。弹簧、时长、缩放都是 `AnimatedLyric.qml` 的常量，不做成设置。**上移推入是一套弹簧编排**，桌面与面板共用：新当前行按决策 73 同一闭式的阻尼弹簧升入当前位。桌面上显示待唱行时，升上来的就是待唱行（决策 80）；没有待唱行时（面板、开关关闭、最后一行之后），新当前行从下方一个行高处按同一弹簧升入并淡入，不带模糊。唱完行随同一弹簧上移一个槽位，缩小、模糊加深（随字号缩放，决策 80）并淡完，不停留，淡完即释放那一块的文字与词。歌词只裁上沿，而且只为不画过曲目信息：显示曲目信息时裁在歌词区顶边，不显示时裁在部件顶边（否则面板上居中的两行歌词会被切掉字顶）；下沿不裁，决策 80 的溢出要看得见；粒子层不裁。**跳转**（新当前行不是原来的待唱行：拖进度条、切歌、改偏移、同一首歌换了一份歌词）不走弹簧，两个位置各自原地交叉淡化。判定：换行前后都在显示歌词（「搜索中」「暂无歌词」这类文字与歌词之间的切换一律算跳转），且新当前行的 `LyricSource.currentLineIndex` 与 `currentText` 都等于上一次记下的待唱行下标与文字，才算顺序换行，其余都算跳转。不能只比下标：手动换源或重新获取时指纹不变，新文档开头若多一行，下标整体错一位，原地换文档会被当成往前走了一行。不比指纹：播放器分几次补齐元数据时指纹会变而歌词不变，缓存命中时 daemon 把「搜索中」与结果两份快照紧挨着写，部件只读到后一份，记下的指纹就一直是旧的，下一次顺序换行会被误判成跳转。换歌后新当前行的下标与文字恰好都等于旧待唱行的情况可以不管，误判的后果只是用弹簧代替交叉淡化。记录在两个信号上都刷新：处理当前行变化时先比较再刷新；只有待唱行变化时（例如从前奏跳进长间奏，当前行一直是 -1）也刷新。不另设第四种模式保留先快后慢的平移，因为「上移推入」在桌面与面板上只应有一个含义 |
| 29 | 制作人员行用**启发式过滤**（详见 §6.1，含已知边界）：自开头连续扫描，符合冒号结构的行视为制作人员行，遇到第一个不命中的行即停止（该行即"首句真歌词"）。**限定在前奏区 + 冒号结构双条件**，不用无底洞式关键词表——正则误伤真歌词是无声的数据损坏 |
| 30 | **字族默认跟随 Plasma 通用字体设置（`Kirigami.Theme.defaultFont.family`），可按部件覆盖**；**字号、字重、颜色是部件自己的配置，不跟随主题**（按 Plasma 外观样式的亮/暗各存一套，决策 76，仍是用户自己配的值，不取主题色）——颜色尤其必须脱钩（歌词压在壁纸上，`Kirigami.Theme.textColor` 在浅色主题下会彻底翻车）。颜色两种编辑方式并列：Plasma 取色器（`org.kde.kquickcontrols.ColorButton`）+ 十六进制输入框，共用同一个 `#RRGGBB` / `#AARRGGBB` 字符串——QML 颜色的 `toString()` 保留 alpha 字节，所以取色器不会把半透明默认值（`#99000000`、`#cc000000`）变成不透明。**字族**：`<form>FontFamily` 管歌词主行，以及未单独设置字体时的副歌词（副歌词可另设 `<form>SecondaryLyricFontFamily`，同样空串 = 跟随 Plasma，决策 78），空串 = 跟随 Plasma；曲目信息另有 `<form>TrackInfoFontSameAsLyrics`（默认 true，跟随歌词的**实际生效**字族）+ `<form>TrackInfoFontFamily`（空串 = 跟随 Plasma）——两个键而非一个带保留值的字符串，与 `<form>SecondaryLyricColorEnabled`／`<form>SecondaryLyricColor` 同构。候选由 `FontCatalog`（`frontend/qmlmodule`）给出：只列可缩放、且覆盖拉丁或中日韩文字的字族（滤掉 `.pcf` 位图字体、只覆盖其他文字的字体、Qt 自造的通用名 `Sans Serif`／`Serif`／`Monospace`（背后没有真实字族，只有一个合成的 400 字面）与没有直立字面的字族（如只有斜体的 `Z003`）；乱码名如 `????®™?-DDC.` 不过滤），字重写进名字的字族（如 `Noto Sans CJK HK Light`）原样保留。Qt 按当前语言环境只列一种名字（plasmashell 在 zh_CN 下列「微软雅黑」，C 下列「Microsoft YaHei」）且无公开别名 API，所以**直接链接 fontconfig** 读出各语言名：设置页的模糊搜索（类 fzf 子序列匹配）对全部名字生效，存储名到列出名的映射也依据它——**不用 `QFontDatabase::hasFamily()`**，因为它在 zh_CN 下对英文名的结果取决于进程里是否已调用过 `families()`。存储的字族未安装时**显式**回退 Plasma 字体（交给 fontconfig 替代会落到 `Noto Sans` 一类，不一定是 Plasma 字体），配置值原样保留、字体装回并重启 plasmashell 后恢复，设置页以「<原名>（未安装）」一项显示。字族列表与名字映射在进程内首次使用时建立、不再刷新，运行中新装的字体要重启 plasmashell 才会列出。**字重**：列表按实际生效字族的非斜体实有字面生成（`QFontDatabase::styles()` + `weight()`，同字重去重），100 的整数倍显示译名，其余显示字体自带样式名（如 Noto Sans CJK SC 的 DemiLight = 316），只有一个字面时禁用。Plasma 字体本身是 Qt 通用名（如 `Sans Serif`）时，`weights()` 为空：字重沿用存储值、不取最近档，设置页列固定的 6 档（存储值不在其中时另列一项）。存储是 Int；显示与渲染都按 CSS Fonts 4 的匹配规则取最近的实有字面，所以请求的字重总是真实字面，fontconfig 不会合成粗体。不能指望 Qt 吸附到最近的实有档位：缺档时 fontconfig 会合成粗体（Noto Sans CJK SC 选 600 时实际是 Medium 加合成粗体；按本条规则取 Bold）。只有设置页里某次编辑改变了某段的实际生效字族时，才把该段字重写回为最近档（换歌词字体且曲目信息「与歌词相同」时两段一起写回）；字体更新、卸载或迁入的配置只在显示与渲染时取最近档，不写回 |
| 14 | 八种非歌词显示情况：① 未播放 → 可自定义文案，默认「当前未在播放」；② 查不到 → 默认「暂无歌词」；③ 间奏 → 空；④ 暂停 → 保留最后一行不动（靠"非 Playing 不推进位置"实现，不特判）；⑤ 搜索中 → 显示「搜索中…」；⑥ 非音乐过滤 → 空；⑦ `no-lyric`（匹配成功但源站无词）→ 默认「纯音乐，请欣赏」；⑧ `network-error` → 默认「网络错误，暂时无法获取」。② 默认非空：空默认的隐含前提是「基本都能查到」，而实际查不到并不少见（主要是 Vocaloid / 独立曲目）。未播放、查不到、源站无词和网络错误四条文案为空时是否显示本地化默认文案，由每实例一个 `emptyTextUseDefault` 开关决定（决策 53），用户仍可显式设为空文案 |
| 39 | **曲目信息行**：歌词区上方一行常驻「标题 — 歌手」，桌面默认开 / 面板默认关（面板 `gridUnit*2` 高度塞不下第三行文字）。不显示专辑：CJK 单曲专辑名常与标题相同，`core/match/matcher.cpp` 的 `searchKeywords` 已经因为这个把同名专辑排除出搜索关键词。不显示封面：全链路未采集 `mpris:artUrl`；远程图要么让每个部件实例各自发网络请求、破坏「前端只是快照只读消费者」，要么给 daemon 加一套下载缓存——那是独立功能。样式独立于歌词（字号/字重/颜色/描边/描边色/溢出/布局各一套 kcfg，桌面面板对称），因为它是另一个语义层；决策 26 的「同字号」先例只管同一条歌词的副歌词。字族是例外：`<form>TrackInfoFontSameAsLyrics`（默认 true）时跟随歌词的实际生效字族，关掉后用 `<form>TrackInfoFontFamily`（空串 = 跟随 Plasma，决策 30）。连同显示开关每形态 10 键；颜色、描边、描边色另有亮色副本，每形态 3 键（决策 76）。唯一硬编码的是两行模式歌手行 alpha ×0.75（排版层级，不是用户会调的东西）。溢出只给 `fit`/`elide`，不给 marquee——曲目一整首歌不变，滚动只抢走歌词的注意力。`trackTitle` 为空时整行不占高度；`searching`/`not-found`/`filtered`/`no-lyric`/`network-error` 时照常显示，这正是常驻的价值（那些状态下歌词区本来不显示实时歌词）。本功能零 daemon 改动、零 schema 改动——快照早就带着 `title`/`artists`，这是决策 16 数据契约的红利 |
| 38 | **前端不轮询，按边界唤醒**：位置是解析式的（锚点 + `CLOCK_MONOTONIC`，见 2.2），换行时刻因此可以精确算出来——`nextBoundaryMs()` 求下一个能改变行号的时刻，单次 `Qt::PreciseTimer` 直接打过去。不用固定间隔轮询，因为绝大多数唤醒都不换行，换行时刻还会被量化在轮询网格上。三条实现约束：① 边界取所有 `startMs`/`endMs` 的**超集**——行尾可能晚于下一行行首，不能只扫到第一个更晚的行首；桌面提前进场（决策 81）时再加上每行的进场时刻，每行最多多醒一次；② 无锚点或 `rate <= 0` 时不武装，位置根本不会自己走，武装只会空转；③ 单次间隔封顶 60s，把畸形时间戳（`[9999999:00.00]`）挡在定时器的 `int` 之外。**逐字扫词（决策 69）的驱动是 QML `FrameAnimation` 逐帧拉取，不是把定时器调回 16ms**——帧驱动在窗口不渲染时会自己停，定时器不会 |
| 40 | **无歌曲时自动隐藏**：独立开关（**默认关**——本功能有一条硬代价见下，默默开给存量用户会变成一堆「壁纸上有块点不动的区域」的 bug 报告），语义是「整个部件不可见」，与底板 `plate` **完全解耦**——不复用「`plate = none`」，那一档只是不画底板、文字照旧渲染（默认还会显示 `idleText`）。判据 = `determined && serviceAvailable && !stale && (无播放器/`Stopped` ‖ (`filtered` ∧ 开了「非音乐媒体也隐藏」，默认勾选))`。**`Paused` 不算无歌曲**（暂停十秒去接水不该把歌词淡掉，且暂停本身意味着还想接着听）；**已知后果**：有的播放器队列放完停在 `Paused`（metadata 仍挂着最后一首）而非 `Stopped`，退场不触发，见本条末。**`!serviceAvailable ‖ stale` 时绝不隐藏，且不可配置**：`LyricsView.qml` 那个 `Loader` 是唯一告知「daemon 挂了、执行 `systemctl --user restart`」的 surface，朴素判据（「`Stopped` 或无标题就隐藏」）会在 daemon 崩溃时把部件永久静默隐藏——用户既看不到歌词也看不到原因。退场有可配置缓冲（默认 5 s，0–120 s，**0 = 立即开始淡出**；关功能是主开关的事，不让 0 兼任第二个开关），缓冲计的是「**判据成立至今多久**」而非「配置变更至今多久」，所以空闲时勾上主开关会立刻淡出；入场无缓冲。`filtered` 走**同一个**缓冲键（视频/音乐边界的穿越比队列放空频繁得多，无缓冲会闪成频闪灯）。**桌面**：`opacity` 1↔0，时长可配（默认 1000 ms，0–3000，步长 50，**0 = 无动画**），双向**共用一个键**（两方向不同时长会让「从当前值反向」失去定义）、`Easing.OutCubic`（KDE 单向减速的事实标准；不用 `OutQuad`，因为偏线性，不用 `OutExpo`，因为尾部像卡住）。配置时长是**绝对值**、不受 `[KDE] AnimationDurationFactor` 缩放（否则 SpinBox 会说谎），但 `Kirigami.Units.longDuration <= 1`（用户全局关了动画）时**整体跳过**动画。**首次判定两个方向都不播动画**（`Behavior { enabled: 已过首次判定 }`）——动画只属于运行期的状态转移，否则每次登录都会淡入一次，daemon 没跑时还会变成「诊断文案淡入」。淡出中来新歌**从当前不透明度反向**（`Behavior` 天然语义，永不跳变）；缓冲期内来新歌只取消定时器、不播任何动画。**面板**：无动画，直接切 `Plasmoid.status = HiddenStatus`（真正把容器从 `GridLayout` 摘掉、邻居重排，见 `LayoutManager.js:14-26`；`opacity: 0` 会留下一段空洞，而 `Layout.preferredWidth: 0` **无效**——面板 `main.qml` 的 `findPositive` 把 0 当「未设置」并替换成面板厚度）。此举对面板自动隐藏/闪避**零影响**（`panelview.cpp:1028` 有专门的 `!= HiddenStatus` 守卫，正因 Hidden 数值最高）；逃生口是 KDE 自带的 `‖ (!Plasmoid.immutable && Plasmoid.userConfiguring) ‖ Containment.corona.editMode`。`Plasmoid.status` **必须命令式重申、不能写成绑定**：`expanded` 可由每个 applet 都有的全局快捷键（`applet.cpp:760-766` + `ConfigurationShortcuts.qml:21`）和键盘 Space/Enter（`CompactApplet.qml:95-104`）驱动，**不需要任何 `MouseArea`**，而 `CompactApplet.qml:230` 会 `Plasmoid.status = RequiresAttentionStatus` 摧毁绑定（`Binding {}` 元素也救不了）→ 在自身条件 handler 与 `onExpandedChanged` 变 false 时各写一次；且 `shouldBeVisible` 为假时**强制 `expanded = false`**，禁止弹出一个锚定在不可见 item 上、内容为空歌词区的弹窗。用 `ActiveStatus` 而非 `PassiveStatus`（`containment_p.cpp:90-110`：Passive 会触发容器状态重算，可能在任意时刻把焦点抢回上一个窗口）。**绝不写自身根上的 `visible`**（`LayoutManager.js:26-28` 已装 shell 的绑定），但可**只读**它得知面板已把我们隐藏。**桌面隐藏期间会隐形拦截左键，这是已接受的代价**：`ItemContainer` 构造函数 `setAcceptedMouseButtons(Qt::LeftButton)` + `setFiltersChildMouseEvents(true)`，吃点击的是容器不是我们，从 applet 内部**无解**——`opacity` 按 Qt 规定不影响输入事件，`visible: false` 被 shell 覆写（`setContentItem()` 的 `item->setVisible(true)`、`CompactApplet.qml:35-43`）且不缩容器几何，`HiddenStatus` 在 Planar 上 **no-op**（desktopcontainment 与 `libcontainmentlayoutmanagerplugin.so` 都不提这个枚举）。右键仍出上下文菜单、长按仍进编辑模式，**不会把部件锁死**。**tooltip 无需任何处理**：面板侧 `HiddenStatus` 已把链路上两个 item 置 `visible: false`（`AppletContainer.qml:24` 的容器 + `LayoutManager.js:26-28` 直接绑我们的 `PlasmoidItem` 根），而 hover 投递跳过不可见子树（`qquickdeliveryagent.cpp:1229-1230`）；桌面侧**根本不存在 tooltip 通路**（`main.qml` 在 Planar 下设 `preferredRepresentation: fullRepresentation` → `appletShouldBeExpanded()` 为真 → 走 full 分支，`CompactApplet.qml`（栈内唯一消费 `toolTipMainText` 处）的 expander 从不创建；`BasicAppletContainer.qml` 也无 `ToolTipArea`）。且抑制本身不可靠：`tooltiparea.cpp:118-120` 用 C++ setter 直塞共享默认 item、绕过 QML 绑定，**弹过一次后 `isValid()` 永久为真**，清空两个文本只会得到空气泡。**状态机在编译型 QML 类** `frontend/qmlmodule/visibilitypolicy.{h,cpp}`（`QML_ELEMENT`，同 `LyricSource`/`BackendConfig`），吃**六个离散输入属性**（`serviceAvailable`/`stale`/`playbackStatus`/`trackTitle`/`lyricState`/`determined`）而非整个 `LyricSource` 对象——这样单测直接 setter 灌值跑真值表，不必构造快照文件，且对 `LyricSource` 零编译期依赖。`main.qml` **单实例挂 `PlasmoidItem` 根**，配置用 `onDesktop ? desktop* : panel*` 三元喂（沿用 `activePlateMode` 先例）；放 representation 内部会因 `Loader` 生死**静默重置正在跑的缓冲计时**（把部件从桌面拖进面板，歌词会莫名重新出现）。缓冲用 C++ `QTimer` 而非 QML `Timer`——后者是 `QPauseAnimationJob` 驱动（无补偿），窗口不渲染时可能不推进；注意 C++ `QTimer` 同样是单调时钟、不补偿休眠，规避的是动画驱动停摆而非抗休眠。`LyricSource::determined`（首次 `reload()` 结束时置真，无论成败）**必须自带 `determinedChanged` 信号**：`setUnavailable()` 的 `const bool changed = m_serviceAvailable ‖ m_stale != staleValue;` 配上初值 `m_serviceAvailable=false, m_stale=false`，在「daemon 没跑的冷启动」这条路径上 `changed == false`、**恰好不发 `statusChanged`**——复用会让绑定永不更新、未定态永久驻留、诊断文案永不出现，即本条钉死要防的那个失败，且只在 daemon 挂了时才显形。之所以需要 `determined`：初始状态与「首次读取失败」后的状态是**完全相同的五个值**（`serviceAvailable=false, stale=false, lyricState="filtered", playbackStatus="Stopped", trackTitle=""`），五输入无法区分「尚未判定」与「已确认不可用」，而两者行为相反。**「未定」态行为等同隐藏**（面板 `HiddenStatus`、桌面 `opacity: 0`，不播动画，尚不能显示诊断文案），只持续**一轮事件循环**（`LyricSource` 构造函数里的 `QTimer::singleShot(0, ..., &LyricSource::reload)`；`m_retryTimer`/`m_healthTimer` 不参与首次判定）——面板做不到「既不显示也不隐藏」的中间态，因为 applet 默认的 `UnknownStatus` 是**可见**的。**但主开关关闭时 `shouldBeVisible` 恒为真，且该判断先于「未定」分支与其余一切判据**——「未定等同隐藏」只服务于「自动隐藏开启时别闪出马上要淡掉的内容」这一个目的，功能关闭时必须与没有本功能时逐字节相同。漏掉这一层会让**每个**面板实例（含从未启用本功能的存量用户）开机瞬间走一次 `HiddenStatus`、邻居重排一次再翻回来，恰好违背本条「默认关 = 存量零观感变化」的初衷；成因是 `Component.onCompleted` 同步执行、早于 `LyricSource` 构造函数里那个 `singleShot(0)` 的首次 `reload()`。**7 个 kcfg 键，故意不对称**（桌面 `desktopAutoHide`/`desktopHideDelaySec`/`desktopHideAnimationMs`/`desktopHideNonMusic`，面板 `panelAutoHide`/`panelHideDelaySec`/`panelHideNonMusic`）：砍掉 `panelHideAnimationMs`，因为面板不做动画，留着就是一个转起来毫无效果的 SpinBox——决策 31 的对称是为了「同一实例在两种 form factor 下都有物理上合适的值」（如字号），而面板压根没有「动画时长」这个概念可言，不是同一个东西缺了一半。设置页因此把外观**拆成「桌面外观」「面板外观」两个 tab**，两种形态共用的文本键（四条文案与 `emptyTextUseDefault`，决策 53）单独放「文本」tab（全部五个分类见决策 18）——不能在两个外观 tab 各放一份（同键两处编辑，用户会以为它们独立），也不能塞进「歌词服务」（那页明说「影响每个实例、改完要重启 daemon」，而文本键是 per-instance 且即时生效）。`AppearanceSection` 不套 `Kirigami.Card`、不设 `title`（tab 名已承担标题职责，留着卡片标题会和 tab 名重复出现），自动隐藏分节放**页面顶层第二个 `FormLayout` + `twinFormLayouts`**（`FormLayout.qml:84`）而非塞进 `AppearanceSection`——两个 tab 的自动隐藏区块内容已经不同（桌面 4 控件 / 面板 3 控件），共用子组件会退化成带 `visible: isDesktop` 条件的错抽象，且顶层可用朴素 `property int cfg_x` 省掉仓库里那套「隐藏控件 + `property alias` + `required property var xControl`」的绕法。子控件用 `visible:` 跟随主开关（与 `AppearanceSection.qml` 里纯色底板颜色行跟随 `plateMode`、`ConfigBackend.qml` 里日志路径行跟随 `fileLoggingEnabled` 同一做法）。拆 tab **无数据迁移**（kcfg `<group name="General">` 与键名全不变）。**测试**：`VisibilityPolicy` 由 C++ 单测覆盖；**不加** QML 端到端（测动画中途的 `opacity` 数值要靠 `qWait` 卡时序，是典型 flaky 来源，而 QML 侧只剩「把 bool 绑到 `Behavior`」一行）。**毛玻璃：自绘只在自动隐藏开启时进行**。不做无条件自绘：`air`/`default`/`oxygen`/`breeze-*` 的底板没有毛玻璃，但用户实际在用的 ChromeOS 主题的 `widgets/background.svg` 带 `blurred-*` 元素。shell 在 `BasicAppletContainer.qml` 判断 `hasElementPrefix("blurred")` 为真时，会把 frame 切到 `prefix: "blurred"` 并叠一个 `MultiEffect` **在 QML 里采样壁纸自行模糊**、用主题的 `blurred-mask` 裁切（不是 KWin：KWin 对桌面窗口 `shouldBlur()` 返回 false，见 1.3 与 §8「毛玻璃底板（部件自绘）」一行）。该效果依赖 `appletContainer.Window.window` 与容器内部结构，**applet 内部无法复制**——无条件自绘会把带毛玻璃的主题底板变成一块实心暗块。**因此底板在动画边界换手**：静止可见时由 shell 持有（毛玻璃完好，也就是用户实际注视它的每一刻）；退场**先**转交自绘再开始淡出（否则文字会在一块不会淡的底板里淡）；隐藏中与淡入中由自绘持有；淡入结束后一个与淡入等长的定时器把它交回 shell。两个消费方（`Plasmoid.backgroundHints` 与 `LyricsView.ownsPlate`）读**同一个属性**，换手因此是一次绑定求值，不会出现两者相差一帧导致底板叠加或消失。「动画实际会不会播、播多久」也一并收敛到 `main.qml` 的 `effectiveFadeMs` 一处——定时器必须与淡入等长，两处各自判断动画状态正是会把底板卡在错误一方的成因。自绘时用 `prefix: "blurred"`（即 shell 会选的同一套帧图元，margins 相同），所以换手不产生任何位移，**唯一可见的差异是透过底板的壁纸从清晰变模糊**——已与用户确认可接受。关闭自动隐藏（默认）时 shell 全程持有。**未被测试覆盖**：换手逻辑在 `main.qml`，而它是 `PlasmoidItem`，QML 测试套件无法实例化；该文件唯一的静态检查是 Qt6 的 qmllint（见 CLAUDE.md——`PATH` 上那个是 Qt5 的，对 Qt6 QML 空转）。**`Paused` 的后果**：Chrome + plasma-browser-integration 暂停与队列放完都停在 `Paused` 且 metadata 完整，所以在该播放器上自动隐藏几乎只有关掉整个 Chrome 才触发。已向用户确认后**维持 `Paused` 不算无歌曲**，不做逃生口。**已知未处理**：面板里「背景 - Plasma 主题」实际什么都不画，观感等同 `none`（决策 25/32/36） |
| 41 | **全局歌词进度调整**：一个独立开关（**默认关**——关闭时逐字节保持 per-track 行为不变），开启后所有歌曲共用一个全局偏移，与每首歌自己的偏移相加（决策 79）。开关与偏移值全局一份、跨所有部件实例共享，符号沿用既有约定（正值 = 歌词延后）。**存储落点选 `LyricStore`（SQLite 的 `setting` 表）而非后端 INI 或前端 kcfg**：INI 那份的契约是「保存后要重启 daemon」（决策 18），kcfg 那份是「每实例各自一份」（同样是决策 18），而这个值必须**立即**跨所有实例生效——per-track 偏移本就在 SQLite 里，全局值放进同一个库，由守护进程读出、算进快照，随快照原子地到达所有实例（决策 55）。**快照 `lyric.offsetMs` 是守护进程算好的生效值**（§2.2）：（全局开 ? 全局值 : 0）+ 本曲值，快照另带本曲值 `lyric.trackOffsetMs`；关闭开关时生效值**原样弹回**本曲值，per-track 数据本身从未被删除或改写。**±10000 ms 截断是存储层的不变量、读写两侧都夹**（全局值与本曲值各自夹，两者之和不再另夹，决策 79）：只在写路径夹会让绕过 setter 的写入（脏改库、未来的迁移脚本、bug）读出界外值，此时前端 SpinBox 的 `from`/`to` 已经用 `LyricStore::maximumOffsetMs()` 钉死了范围，两边必须说同一个数字，因此 QML 里**不重复写字面量** 10000，一律读这个静态方法。全局值只在配置对话框里改，右键菜单只改本曲值（决策 79）。**配置页 `ConfigGlobal.qml` 不像外观与文本页那样用 kcfg 的 `cfg_` 自动绑定**（这个值不落 kcfg），而是走 KDE 官方为非 kcfg 页面准备的钩子：`AppletConfiguration.qml` 的 Apply/OK 路径调用当前页的 `saveConfig()`，并把页面的 `unsavedChanges` 属性接进 Apply 按钮的可用性判断（Plasma 6.7.4 `AppletConfiguration.qml:51-56,104-105,160-161,197-199`）——`ConfigBackend.qml` 那个自制的「保存」按钮是因为它写的是 daemon 的 INI、天然独立于对话框生命周期，而全局偏移必须能被 Apply/OK 一并提交，不能照抄。`ConfigGlobal.qml` 本身不进 QML 测试套件：它直接打开真实的 `LyricStore` 与快照；设置页的偏移行状态与保存编排由 `tst_trackoffset.qml` 用假对象测（决策 79）。**已接受的残留：保存失败的可见反馈只在 Apply 路径成立**——`ConfigGlobal.qml` 的 `saveConfig()` 调 `OffsetSaver.save()`，由 `OffsetSaver` 接住 `GlobalConfig::save()` 的返回值并设置 `saveFailed`，页面据此显示一条 `Kirigami.MessageType.Error` 的 `InlineMessage`，但官方 `unsavedChanges` + `saveConfig()` 钩子本身不含失败回传通道：`AppletConfiguration.qml` 的 OK 按钮（`:454-459`，回车键 `:480` 走同一路径）调用 `applyAction.trigger()` 后**无条件** `close()`；而 `applyAction`（`:462-468`）在 `:467` **无条件**把 `applyButton.enabled` 置 `false`，早于这次 `saveConfig()` 的返回值能被看到，于是 `closing()`（`:42-47`）那条"有未保存改动就不许关"的护栏必然放行——OK/回车路径下用户点下去、对话框已经在关闭，看不见那条错误提示。彻底堵住这条路径需要一条生命周期独立于配置对话框的通知通道（如系统通知），那要新增依赖、`.notifyrc`、一整套文案，而触发前提仅是磁盘满/权限损坏/库损坏这类低概率场景，不做；Apply 路径的错误条保留（零成本、严格优于没有）。 |
| 69 | **逐字渲染「抬升发光」**：颜色**整词切换**（词到自己的 `startMs` 整词换色，词内不插值），**抬升与提亮随包络连续变化**，包络是决策 73 的时间基弹簧（按绝对时间走，并延续到词结束之后）。三档颜色（未唱／正在唱／已唱）+ 副歌词颜色（决策 78）各自独立可配。**数据通路**：`LyricSource` 提供只读的 `currentWords`（`[{startMs,endMs,text}]`）、`currentRomanization` 与 `Q_INVOKABLE lyricPositionMs()`（**已扣掉偏移**，可直接与词的时间比较）；**驱动是 QML `FrameAnimation` 逐帧拉取，不加 16 ms 定时器**（决策 38），帧驱动在窗口不渲染时自停。该动画仅在「（本行有词 ∨ 仍有粒子未熄灭，决策 77）∧ `Playing` ∧（面板 ‖ 未被自动隐藏）」时运行，暂停即冻结在最后一帧。**`m_lines` 内容变化也发 `currentLineChanged`**，不只在**行号**变化时发：切歌后新歌当前行号与旧歌相同时，只看行号就一个信号都不发，QML 绑定继续显示上一首；getter 返回的已是新内容，所以轮询 getter 的测试抓不到它。**提亮不用 `Qt.lighter()`**，因为它抬的是 HSV value，而这些颜色的 value 已是 1.0，开关会毫无变化；而是向不透明白插值，RGB 与 alpha 同时移动，三档颜色的默认值也据此留出余量。**抬升自带行高余量**：`liftHeadroom = ceil(fontSize × liftEm × (1 + liftOvershoot))`（含回弹系数，决策 73），**只看抬升开关（`wrap` 档不进逐字，也不留），不看本曲有没有词**——否则播放在有词源与无词源之间移动时文字基线会上下跳。字体自身内容盒高出行盒的部分是另一回事，与抬升无关，由内层 `clipper` 按字体实测余量承担，`root` 不直接 `clip: true`（决策 73）。行高系数另做可配项（100%–200%，默认 125%），同时也是光晕的活动空间。**桌面下限是 125%，面板是 100%**：100% 行高下原文行的下伸部会伸进第二行的墨迹带，`clipper` 解决不了这件事。只抬控件下限 + 渲染时 clamp，不做配置迁移（用户裁定）。`LyricsView.lineHeightMinPercent`（默认 100）参与 `lineHeightFactor` 的 `Math.max`，`main.qml` 的桌面实例传 125；clamp 写在可实例化的 `LyricsView` 里才可测。控件侧是 `AppearanceSection` 的 `lineHeightMin`，`ConfigDesktopAppearance.qml` 传 125。**两处 125 是两个字面量、各写一条互指注释，不共享常量**，因为 clamp 是执行、SpinBox 的 `from` 只是 UI 挡板：控件一侧漂移时用户立刻看得出数字对不上，clamp 一侧丢失时新配置也选不到 125 以下，只影响存量低值；为一个整数引入共享脚本不相称。**存量配置不会自愈，所以不得移除渲染期 clamp**：`cfg_desktopLineHeight` 是普通属性，只有用户真正交互触发 `SpinBox.onValueModified` 才会写回；QQC2 把越界值钳到 125 只影响显示，`saveConfig()` 照样原样写回旧值。移除 clamp 会让从未碰过这个控件的用户重新遇到行间重叠。桌面与面板不对称是有意的：面板的高度不归部件管，抬下限是在向外长，而面板本就不抬升。**未被任何测试覆盖**：`main.qml` 里传 `lineHeightMinPercent: 125` 的那一行——属性名拼错会被 qmllint 抓到，整行被删掉则 `ctest` 与 CI 都不会报。**面板强制不抬升且不设面板键**（同决策 40 砍掉 `panelHideAnimationMs`：面板高度不归部件管，留着就是一个毫无效果的开关），面板外观页那一行显示为**禁用并写明原因**。**`wrap` 不进逐字**：词是一条横排，positioner 叠两排复现不了 `Text.WordWrap` 那个居中两行块，该档退回整行——与「无词级数据退回整行」同一形状。**`fit`／`elide` 在「怎么缩都放不下」时退回整行**（用户裁定）：`wordPixelSize` 以 `minimumPixelSize` 为下限，整行在最小字号下仍比部件宽时，`clip` 会切掉尾巴——正在唱的词就没了，既没有省略号也没有滚动把它带回来；`fit` 的契约是缩小、`elide` 的契约是截断，都没承诺「会动」。**代价**：长行在这两档下失去逐字，主要影响面板；`marquee` 是想在长行上要逐字的人的出路。判据写成只读 `metrics.width × minimumPixelSize / fontSize <= width`，**刻意只用「任何 delegate 存在之前就已经有值」的量**——写成 `wordRow.width > root.width` 会死循环，因为 Repeater 的 model 依赖这个属性。**`marqueeRunning` 拆成 `marqueeWanted && visible`**：`visible` 是祖先合并的，在 QML 测试套件里恒为 false，含它的条件在那里不可观测；可测的部分收进 `marqueeWanted` 由测试断言，`visible` 另用一个真正 show 出来的 `Window` 覆盖。**`fit` 用 `TextMetrics` 整行测量后算统一 pixelSize**，不用每词各自 `Text.HorizontalFit`，因为那是每词按自己的宽度缩，且 `Text` 不提供读回整行实际字号的接口。**描边分两套实现**：整行是 8 份偏移副本（决策 25/32/36），**逐字用 `Text` 自带的 `style: Text.Outline`**，不用每词 8 副本，因为换行那一帧要重建全部副本，尖峰恰好落在眼睛正看着的那一帧。代价是逐字描边比 8 副本略细，同屏的副歌词（整行路径）仍是 8 副本。**跑马灯在逐字模式下跟随当前词**：`wordScrollOffset`（绑定 + `Behavior`），与 `marqueeOffset`（动画写、`x` 绑定读）**分开两个属性**——一个属性不能既被绑定又被动画拥有。`activeWordItem` 必须依赖 **`Repeater.count`** 而非 `words.length`：`itemAt()` 是普通函数，只随同读的属性重算，依赖 `words.length` 时若首次求值早于 delegate 创建就永远停在 `null`。**`MultiEffect` 的事实**（模糊光晕，默认关，UI 上写明开销）：① 它**隐藏 source**，所以清晰字形要另画一份；② `autoPaddingEnabled` 与 `paddingRect` 都是把 source **缩放进自身几何**而不是扩大采样区，字形会被缩小；正确做法是让 **source 自己带 padding**、effect 与之同尺寸且 `autoPaddingEnabled: false`；③ 每个高亮词一个实例，开销明显（光晕随包络存活、并发无上限，决策 73）。`QT_QPA_PLATFORM=offscreen` 走**软件后端**，着色器根本不跑，光晕这类效果只能在有 GL 上下文的环境（如 `xvfb-run`）验证。**逐字设一个总开关，每形态一个键，默认开**：`wordClockRunning` 以 `effectiveWords.length > 0` 为前提，**没有词级时间轴的曲目上这个时钟根本不武装**，默认开的成本只落在有词级数据的曲目上。关掉它**清空词 Repeater 的 model，同时停掉逐帧 `FrameAnimation`**，不是「看不见但还在跑」。需要这个开关的理由是**唤醒次数**：`FrameAnimation` 跟着显示器刷新率走，高刷屏上远高于决策 38 压下来的唤醒曲线，而既有的开关一个都替代不了它——把抬升、提亮关掉并把三档颜色设成同色，时钟照跑。**副歌词三选一用一个键** `<form>SecondaryLyricSource ∈ {translation, romanization, none}`（决策 78）。**选了罗马音而该行没有，副歌词即为空，不回落翻译**，因为绝大多数源不提供罗马音，回落会让同一个设置在不同曲目上含义不同 |
| 73 | **逐字抬升是时间基弹簧，不用以词内进度为变量的 `sin(p·π)` 包络**：逐字歌词里短词占多数、相邻词多半没有空隙，进度基曲线两端对称、词中最高，短词刚升起就落下，字从不「到位停住」——抽动感来自短词而非长词，所以只改进度基曲线的形状治不了病。**包络是二阶阻尼弹簧的阶跃响应，以绝对毫秒为变量**：自 `startMs` 起向 `liftEm` 升起，`liftArriveMs` 时到首个峰值（超出 `liftOvershoot`），到位后**保持**至 `endMs`；自 `endMs` 起从当时高度以同一阻尼比回落，`liftReleaseMs` 时到最低点，`liftSettleMs` 后**硬置为 0**——不置零则每个已唱词每帧都带一个亚像素 y 变化，整行永远在重绘。回落**不延续上升段的速度**：是「放下时高度 × (1 − 阶跃响应)」而非两个阶跃响应叠加，短词才不会被跑得比上升还快的回落压到基线以下。**短词接受部分上升**：不设阈值、不延长，因为延长会让极短的词动得与歌声脱节。三个常量 `liftArriveMs`／`liftOvershoot`／`liftReleaseMs` 是 `LyricLine` 的属性、写死默认值、**不做成配置项**：外观页的逐字分组已经有不少项，而这组值是用户调过并认可的；若反馈只争回弹，再加一个滑块。**仍是 `positionMs` 的纯函数**：闭式解由决策 69 的 `FrameAnimation` 逐帧拉取，暂停即冻结、拖动即时正确、唤醒条件不变；**不用 QML `SpringAnimation`**，因为它带自己的定时器与状态，三条全失守。**余量**：顶部为 `ceil(fontSize × liftEm × (1 + liftOvershoot))`（只看抬升开关与 `wrap` 档、不看本曲有无词，决策 69），否则峰值被 `clip` 削平。**底部不为回落下压单独预留**（用户裁定，非推荐项），因为它相对 `glyphSpill` 可忽略。真正决定底部是否被裁的是字体自身内容盒（ascent + descent + leading）比行盒高出的部分：`AlignVCenter` 把差额平分到行盒上下，下方是实打实的字形墨迹，125% 行高下这份自然余量同样是负的，关掉抬升也一样会被裁。**裁剪因此不放在 `root` 上**：`LyricLine.qml` 的内层 `Item { id: clipper }` 承担裁剪，其上下各撑出 `glyphSpill`——按字体实测的 `FontMetrics.height` 推导，不依赖某个假设的行高系数；横向裁剪范围不变，marquee/fit/elide 依赖的像素级裁剪不受影响。**代价：光晕随 clipper 放宽一并渗出**到第二行上方的空白带。接受，因为渗出的是渐隐的辉光而非字形墨迹；不把光晕层搬出 `wordRow` 另起一套裁剪，因为为一个默认关闭的装饰性开关不相称；不回到 `root` 直接裁剪，因为光晕会被一条硬边切断。桌面行高下限 125%（决策 69）下这条代价基本自消，**面板维持 100% 下限且有独立的 `panelWordBlurGlow` 开关，照旧成立**。`glyphSpill` 按满字号推导，`fit` 档把字压小时会比实际需要的更宽，方向上安全（不会裁字），不做修正。**提亮取同一包络截到 0–1**：峰值不过亮、下压不变暗；面板不抬升，跟随包络的是提亮（开启时还有光晕）——亮着直到词结束再暗回，而不是一闪而过。**光晕随包络存活，但窗口比字形短**：`Loader` 的存活条件是「起唱后至 `endMs + liftReleaseMs`」（`haloAlive`），按**时间窗**而非包络阈值判断，因为回落会多次过零，按值判断会在每次过零处拆掉再重建 `MultiEffect`；窗口取 `liftReleaseMs` 而非 `liftSettleMs`，因为回落首次过零之后光晕已看不见。**并发没有上限**，字越密同时存在的实例越多，默认关；是否加上限（按 `startMs` 取最近 N 个）留待反馈，其代价是词掉出前 N 时一次确定性的拆建。零长 token 包络恒为 0，被排除在 `inFlight` 之外，否则会白养一个 opacity 为 0 的实例。**回落也回弹是用户裁定的非推荐项**（推荐是临界阻尼、不压过基线）。**颜色在 `endMs` 整词切换**（决策 69），所以已唱色的字还在回落，与下一词的升起重叠——这是设计意图。**否决的方案**：不用进度基非对称包络，因为极短的词照样抽动；不用时间基上升、锚定词尾回落，因为短词被回落压成小鼓包，而那正是问题所在的一段；不用击发后自由衰减，因为长词唱到一半字已静止。**未被测试覆盖**：减动画路径（`envelopesAnimate` 为假时包络置平、光晕不创建）——该属性可写（决策 77），但关掉它的用例只断言不生成粒子 |
| 74 | **模拟逐字**：歌词源整篇不提供词级时间轴时，可选把每行按字符切成 token、按字符权重均分该行时长，合成与真逐字同形的 `LyricWord` 数组，走决策 69/73 的完整渲染链（不做扫光遮罩、不做短语级切分）。桌面与面板各一个 Bool 开关（`desktopWordByWordSynthetic`／`panelWordByWordSynthetic`，默认关），不把既有 `*WordByWord` 改成三态。**判定是文档级，不是行级**：真实数据里没有「部分行带词、部分行不带」的混合文档；`LyricSource` 在快照应用后缓存 `m_documentHasWords`（= 是否存在任意一行带非空 `words`），文档里有一行带真词，其余行就永远不合成，即使那一行自己没有词（纯配乐间奏行）。**行时长直接用 `endMs - startMs`，不做每字上限**，因为超长行被 `finalizeEndTimes` 封顶后，每字时长很少慢到需要另设封顶。**分词**：CJK（`QChar::script()` 归为 Han／Hiragana／Katakana／Hangul／Bopomofo）逐字自成一个 token；其余非空白字符（拉丁、数字、标点）累积成一个 token，遇空白或 CJK 收口；空白永不单独成 token，整段并入前一个 token 的尾部（行首空白防御性地并入下一个 token 头部）。**权重全部为 1，空白也算**：现有的抬升/提亮/光晕本就不看字宽，只挑空白说它窄是双标；空白按 `QChar::isSpace()` 判，覆盖全角空格与 NBSP。**前缀和取整分配时长**（`startMs + llround(total × 累计权重 / 总权重)`），保证最后一个 token 的 `endMs` 精确等于行 `endMs`、相邻 token 首尾相接，不做逐词累加，因为误差会累积。**不特判** credit 行，因为有词文档里的这类行本就带真词；也不特判 lift/brightness/halo 三个既有开关，因为合成词与真词形态相同。**实现落点**：core 的纯函数 `PlasmaLyrics::synthesizeWords(const LyricLine &)`（`core/lyric/wordsynthesis.{h,cpp}`）；`LyricSource` 加**第二个只读属性** `currentSyntheticWords`，**不能做成 LyricSource 上的可写属性**，因为 `main.qml` 的 `LyricSource` 是单例、被桌面与面板两个 representation 共用，存不下两份开关状态，开关只能留在各自的 `LyricsView` 里。`LyricsView.effectiveWords` 只在 `syntheticWordByWord` 开启且 `currentWords` 为空时才读合成属性，开关关闭时不会产生任何唤醒成本。**接受功耗代价**：整篇无词的曲目开启后会像真逐字一样武装逐帧 `FrameAnimation`（决策 69），抬高决策 38 的唤醒曲线。设置页不单独提示耗电，因为开销与默认开启的真逐字相同，说明只讲准确性会下降。**已知未处理**：分词逐 `QChar` 而非逐 code point 扫描，连续的 astral 平面表意文字会合并成一个 token，且每个字符权重算成 2；不会拆出半个代理对。遇到真实命中的歌词行时再改成逐 code point 扫描。Hangul 归入 CJK 集合没有韩文样本验证，只是按常规外延纳入 |
| 76 | **亮/暗两套外观**：每个部件的外观按 Plasma 外观样式（desktoptheme）的亮/暗各存一套，随样式切换，也可固定用其中一套。**判定**：跟随的是 **Plasma 外观样式**，不是配色方案——`ksvg` 底板与面板都由它绘制，文字压在它上面。两者可以不一致：Plasma 自带的全局主题 Breeze Twilight 是 BreezeLight 配色 + breeze-dark 样式。部件里的 `Kirigami.Theme.backgroundColor` 报样式的颜色，`Application.styleHints.colorScheme` 报配色方案；默认 Breeze（`default` 样式没有 `colors` 文件，跟随配色方案）下两者一致，Plasma 的日/夜自动切换换全局主题时样式随之切换。不按配色方案判定：那样 Twilight 下新装与迁移后保留亮色默认的部件是近黑字压深色底板，升级前的白字反而看得清。部件内：`main.qml` 在 PlasmoidItem 上取 `Kirigami.Theme.backgroundColor`，经 `ThemePolicy.isDarkBackground()` 判定，随样式实时更新。设置页：配置对话框是普通窗口，其中的 `Kirigami.Theme` 报的是配色方案，所以由 `frontend/qmlmodule` 的 `PlasmaStyle.isDark()` 按 libplasma 的方式读出样式：`plasmarc` 的 `[Theme] name` 按 KConfig 的规则跨目录叠加——`XDG_CONFIG_HOME` 优先，其后是 `XDG_CONFIG_DIRS` 各目录（Plasma 把 `~/.config/kdedefaults` 排在最前；在系统设置里应用全局主题时，样式名写进那里的 `plasmarc`，用户自己那份里的同名条目被还原），低优先级文件里标了 `[$i]` 的条目不被覆盖，都没有时为 `default`；该样式自带的 `colors` 文件的 `[Colors:Window] BackgroundNormal`，样式没有 `colors` 文件时取应用调色板（即配色方案）的窗口色；对话框打开时读一次。两处都用 plasma-integration 6.7.5 `KHintsSettings::determineColorScheme()` 与 xdg-desktop-portal-kde `readFdoColorScheme()` 对窗口背景用的规则：`qGray < 192` 为暗。不监听 portal 的 `SettingChanged`：它给的是配色方案，且要 C++、QtDBus 与异步首读（1.4）。**模式**：`<form>ThemeMode ∈ {auto, light, dark}`，默认 `auto`，按部件存（决策 18）。**范围**：`ThemePolicy.js` 的 `darkDefaults` 表列出的键各有两份（面板没有抬升与待唱行（决策 80）两组；含粒子（决策 77）与副歌词（决策 78）），即歌词区与逐字区的全部设置，加曲目信息的文字色、描边开关、描边色。不带 `Light` 的键 `<form><Suffix>` 是暗色一套，`<form>Light<Suffix>` 是亮色一套。其余键两套共用：曲目信息的显示开关、布局、字体、字号、字重、溢出，自动隐藏，待唱行提前（决策 81），面板宽度（宽度随主题变会让整条面板重排）。曲目信息字体「与歌词相同」跟随生效那一套的歌词字体；曲目信息字重只存一份，渲染时按实际字族吸附（决策 30）；设置页只在新字族正是曲目信息实际渲染的字族时把它写回最近档：换歌词字体（曲目信息「与歌词相同」时）和选「与歌词相同」，都只在编辑的是生效那一套时写回，选具体字族或「跟随系统字体」照旧写回。**迁移**（`themeConfigVersion` 0→1，`ThemePolicy.migrateConfiguration()`，`main.qml` 的 `Component.onCompleted` 调用）：某形态的暗色一套只要有一项不等于默认值，就**整套**复制成亮色一套，升级前调过的样子在两种配色下都不变；一项都没改过的保留亮色默认。后一种与新装无法区分——kcfg 只存非默认值，`KConfigPropertyMap` 不提供 `isDefault()`——所以没改过的老部件在亮色样式下也换成深色字：按样式判定，只有样式画的是浅色底板时才会用到亮色一套，原来的白字压在上面本就看不清。不逐项复制：自定义色挨着邻项的亮色默认，是谁都没选过的组合。不用 `textConfigVersion` 判定「加载过」：v0.1.0–v0.2.2 建立、之后没被新版本加载过的实例会被误判。**亮色默认**：暖近黑按暗色一套的 alpha 着色，纯色底板与描边用半透明白；提亮默认关——提亮是向不透明白色渐变，深色字上会让正在唱的词成为全行最浅的一个。**设置页**（桌面、面板两页相同）：「主题模式」在「仅影响本部件」提示下方；`[亮色 \| 暗色]` 标签框只包分主题的行（歌词、逐字、「曲目信息颜色」小节的三行），同步按钮在框底右侧；框下的曲目信息（其余各行）、面板宽度、自动隐藏（桌面页上连同待唱行提前一起叫「行为」小节，决策 81）保持原样，不加「共用」标注。生效的一套在标签上标「（当前）」，打开设置时选中它，两者都按对话框里尚未保存的模式计算；不生效的标签页顶部有提示。框内外各 FormLayout 的单双栏跟随框内那个（它窄两倍 Frame 内边距）一起切换。同步按钮在亮色页显示「从暗色主题同步」、暗色页反之，二次确认后把另一套的全部项复制进对话框尚未保存的值，应用或确定后才写盘。**渲染**：`AppearanceTheme.qml` 每形态一个，`value(suffix)` 读生效那一套。颜色只在生效的一套**切换**时渐变：`dark` 由 `wantDark` 命令式赋值而不是绑定，先置 `transitioning` 再赋值，依赖 `dark` 的颜色重算时 Behavior 的 `enabled` 已经为真；`transitionMs` 取 `Kirigami.Units.veryLongDuration`，不超过 1 ms（动画已关闭）时直接切换。挂载不算切换：根项挂进容器之前 `Kirigami.Theme.backgroundColor` 报 `#000000`，面板容器还会先有父项、样式色随后才到，所以 `AppearanceTheme.holdStill()` 在创建时与根项每次换父项时（`main.qml` 的 `onParentChanged`）让 `dark` 直接跟随一轮、不置 `transitioning`，下一轮（`Qt.callLater`）起才按切换渐变，根项没有父项期间（`mounted: root.parent !== null` 为假）一直不开始；改生效那一套的颜色后点应用，仍立即生效。只渐变颜色，Behavior 放在 `LyricsView` 的颜色属性上，不放在每个字上；底板模式、描边开关、字体等非颜色差异立即切换，`ksvg` 底板由 plasmashell 随 Plasma 外观样式立即重绘（决策 40 注释）。按键名拼接读取的键不在 `tst_configschema` 的字面扫描范围内，所以该测试另行核对 `darkDefaults` 表与 `main.xml` 的键、默认值与类型 |
| 77 | **逐字粒子**：逐字模式下每个词起唱时，从字上飘起几颗粒子，上浮约 2 秒后熄灭：桌面形态是带十字光芒的星芒，面板是小光点。两套按部件的表示分（`LyricsView.panelMode`）：面板上的紧凑表示用光点，完整表示——桌面部件，以及面板部件点开的弹窗——用星芒；不按亮暗外观分。**触发**：只在 `LyricLine.wordMode` 为真的行上生成——真逐字与决策 74 的模拟逐字同等对待，`wrap` 档与决策 69 退回整行的行没有粒子；副歌词不生成；`envelopesAnimate` 为假（系统关闭动画）时不生成。每个 `endMs > startMs` 的词在起唱时生成一到几颗、等概率，出生时刻散布在起唱后的短窗内（`kBirthSpreadMs`）；零长 token 不生成；所在行被切走之后才起唱的词不生成（见「切行」）。**随机数按（行 `startMs`，词序号）确定性播种**：同一行每次播放、回退重播都得到同一组粒子，粒子因此是 `positionMs` 的纯函数。用自己的整数生成器（splitmix64）并自己映射到 [0, 1)，**不用 `std::uniform_real_distribution` 这类标准库分布**，因为它们的算法由各标准库自定，同一种子得到不同的粒子，测试钉不住。**不设同时存在的数量上限**（用户裁定，不用推荐的总数封顶加短词限一颗）：正常唱段的存活数不大，只有署名／版权信息块（每字几毫秒）会冲高，而 `filterLeadingCredits` 只看前奏区，挡不住曲尾那一块。**外形与运动**（常量与公式以 `frontend/qmlmodule/wordparticles.{h,cpp}` 为准）：长度以 34 px 字号为基准、按 x = `fontSize` / 34 缩放，不跟 `fit` 缩小后的 `wordPixelSize`；上浮与摆动乘 x，大小另乘 g(x)（`sizeScale()`），34 px 以上涨得越来越慢，字很大时粒子才不会变成一团。出生位置在该词字形宽度的中段、字顶附近，按字形实际画出的位置量取，不缩放。大小按对数均匀取，小的多、大的少，小的更暗、动得更慢。上升先快后慢，贯穿整个寿命；横向是「共同气流」加各自的游走，出生时刻都为 0，所以粒子离开字面时只往上走，相邻粒子会一起往同一边飘——单一正弦不够自然。颜色取 `wordParticleColorEnabled ? wordParticleColor : wordActiveColor`，alpha 一律置 1（亮度已由包络控制），主题切换时走 `colorTransitionMs` 过渡。**亮度剖面**：高斯核加光晕，在中心和边缘处斜率都为 0，所以没有台阶，也没有看得见的边；高斯核的宽度有设备像素下限，否则小粒子移动时时有时无（字号很小时最外圈会留下可忽略的台阶）。**光点**画成一个中心顶点加若干圈同心圆环，由顶点颜色线性插值。**桌面的星芒**核心更小、光晕更弱，另有横竖两条缓慢旋转的光芒，少数星芒在空中闪一次（`kTwinkleOdds`），出生时不闪；出生高度整体上移（`kStarBirthLift`），按字高等比，换字体、换字号都成立。光芒的横截面是边缘为 0 的脊而不是实心菱形，因为场景图不给三角形边缘抗锯齿，细菱形移动时边缘会闪。**混合按颜色亮度选**：亮色用相加，暗色用普通混合——亮色主题的深色粒子、用户自选的深色都要能看见，相加在浅底上等于看不见。**范围**：粒子层覆盖整个 `LyricsView` 的内容区，裁到它的边界（面板里就是小部件自己的边界）；**不经过 `LyricLine` 的 `clipper`**（决策 73），那里字顶以上空间太小。**换行后留在原处飘完**：粒子层自己保存最近各行的「词几何 + 时间」快照，不借唱完行那一块的词，因为那一块退场结束就清空。**快照的保留条件**是「该行已开始且最后一颗尚未熄灭」；按（行 `startMs`，文本）去重，回到一行时当前行的快照替换旧的。拖动进度条不另做跳变检测：不在寿命内的粒子自然不可见，未来的快照被保留条件剔除；代价是跳过去的行从未抓取过快照、已熄灭的行已被剔除，跳转之后它们本应还在空中的粒子不会出现。**纵向跟随**：一行是 `current` 时，其粒子随该块的 `slideOffset` 与 `opacity` 走；成为唱完行（或被跳转淡掉的行）起**脱离**，位置冻结在切行那一刻，不随旧块上滑淡出。跑马灯同理：当前行随 `wordScrollOffset` 横移，脱离后冻结——`wordScrollOffset` 带 `Behavior`，出生时刻的值无法由纯函数复原。暂停时随 `positionMs` 冻结在空中。`panelMode` 变化时清空快照（两种表示里它都是字面量，运行中不变，这一条只是防御）。**逐帧时钟延长**：决策 69 的 `wordClockRunning` 是 `(effectiveWords.length > 0 ∨ positionMs < particlesAliveUntilMs) ∧ Playing ∧ (panelMode ∨ shouldBeVisible)`，`particlesAliveUntilMs` 是所有保留快照熄灭时刻的最大值——否则一行唱完换到无词行，`positionMs` 不再更新，粒子停在半空直到下一句。代价是每次换到无词行多醒约一个粒子寿命，决策 38 的唤醒曲线在有粒子的曲目上相应抬高。**渲染：C++ 场景图元素 `WordParticleLayer`，一个 `QSGGeometryNode`**（用户裁定），材质用 Qt 自带的 `QSGVertexColorMaterial`，**不引入 `qt_add_shaders`／ShaderTools**；每帧按 `positionMs` 重建顶点，几百颗也只一次绘制，开销随同时存活数增长，只有署名块那样的极端情况才明显。**相加靠预乘 alpha**：场景图渲染器固定用 `One, OneMinusSrcAlpha` 混合（Qt 6.8 `qsgbatchrenderer.cpp`：「factors never change, always set for premultiplied alpha based blending」），顶点写 `(c·b, α = 0)` 即得相加、写 `(c·b, α = b)` 即得普通混合，同一节点里两种都能画。**已知限制：Qt Quick 软件后端完全不画自定义几何节点**，所以 offscreen 的 QML 测试**看不到粒子**：粒子的数学放在只依赖 QtCore 的 `wordparticles.{h,cpp}` 里单测，QML 测试只测接线与状态，像素级验证用 `xvfb-run`；用户若强制软件后端，粒子不可见、不崩溃。**没有可见粒子时不留节点**（`delete oldNode; return nullptr;`）：批渲染器建批时跳过 0 顶点的元素，该元素之后重新有了顶点、只发 `DirtyGeometry` 不触发重建，这个节点就再也画不出来。不用常驻几颗全透明的退化三角形，因为新增节点是结构变化、渲染器一定重建，空闲时也没有绘制调用。必须自己 `delete`，因为 Qt（6.8 `qquickwindow.cpp` 的 `updateDirtyNode`）不删除被替换的节点。**配置**：四种外观各三项——`desktopWordParticles`／`desktopWordParticleColorEnabled`／`desktopWordParticleColor`，`desktopLight*`、`panel*`、`panelLight*` 同名。**默认**：桌面暗色、面板暗色开（用户裁定，推荐是只开桌面），两种亮色关（深色粒子在浅底上不是「光」，与亮色下「提亮」默认关同一条理由）；`*ParticleColorEnabled` 关；`*ParticleColor` 的默认值等于开关打开前跟随的颜色。只开放开关与颜色，其余参数都是常量，与决策 73 的弹簧参数一样不做成配置项。设置页在「逐字」分组的「光晕」之后，关掉逐字时整组隐藏，关掉「粒子」时颜色两行也隐藏，颜色框不提供透明度。灰色说明的宽度上限是 26 个 gridUnit：Plasma 的设置对话框宽度固定、不随内容变宽，说明再宽整页就从双栏切成单栏，再窄中文说明会折行。打开描边时粒子不描边；与光晕、抬升、提亮互不影响。**否决的方案**：<br>不用每颗粒子一个 QML 元素，因为只能普通混合，署名块时同时几百个元素、每帧重算绑定；<br>不用 `QtQuick.Particles`，因为它自带时钟，暂停要另外处理、回退后粒子对不上，软件后端同样不渲染，还多一个 QML 模块依赖；<br>不用自定义着色器，因为要新增 Qt ShaderTools 构建依赖，画出来肉眼无差别；<br>不按设备像素为每颗选段数与圈数，因为省下的开销只在极端情况有意义；<br>不用实心核心加线性光晕，因为核心边缘有亮度台阶，粒子大时像一枚硬币贴在一团雾上；不用只留线性光晕，因为终点处的拐点看起来是一道圈；<br>不对大小设硬上限，因为大小随机在上端消失；上浮与摆动不乘 g(x)，因为粒子不再按比例升过字顶；<br>大小越小不一次出越多颗，因为小粒子会成簇；不用固定大小、每词固定一颗，因为用户选了随机；<br>桌面不用面板的光点，因为像失焦的光斑，用户反馈太大、太亮；也不用微尘、火星、萤火、亮片等样式，因为用户在演示里选定星芒；面板不换成星芒（用户选只换桌面）；<br>星芒不在出生时闪，因为会在字上留下「唱到就闪」的节拍，太耀眼；不闪时不只留核心，因为多数粒子一生不闪，看不出是星芒；<br>出生位置不用固定像素上移，因为字越小上移占字高越多；不把样式做成设置项，因为本条只开放开关与颜色。<br>**行的身份取首词的 `startMs`**：`LyricSource` 交给渲染端的只有词，行自己的时间戳不在任何 QML 可读的属性上；两者只在首词之前的空隙里不同，而那段时间里没有粒子出生。**粒子层放在 `AnimatedLyric` 里**，由 `LyricsView` 传入 `particleArea`；不追加成 `LyricsView` 的最后一个子项，因为 `tst_appearance.qml` 按 `children[children.length - 1]` 取 KSvg 底板。**升行时**粒子层按 `lineScale`／`lineScaleOrigin` 重新捕获缩放后的字形位置，出生的粒子落在缩放后画出的字上；已切走的行保留切走时的缩放。**切行**：`switchLine()` 在确认当前行变了之后、改写当前行的记录与移动任何一块之前调用 `detach()`，冻结的是旧当前块此刻的偏移与不透明度；只换了副歌词的切行会落回同一行，冻结的副本随后去掉，不会同一组粒子画两遍。**冻结的副本只留切走时已起唱的词**：相邻两行可以重叠（AMLL 的对唱与和声、部分 QRC），一行的最后几个词可能在它被切走之后才起唱；副本若带着这些词，它们的粒子会飘在当时显示的别的行上方，时钟也会多跑很久。不按出生时刻划界，因为会误伤切行前刚起唱的词——它们往往是行末拖长的最后一个音，粒子最显眼的地方。代价：一行被切走时还没起唱的词没有粒子。**换歌**：`fingerprint` 变化时丢弃空中的全部粒子，正在唱的那一行之后才起唱的词照常生成。不把正在唱的行整行丢弃，因为缓存命中时可能根本不切行，这一行后面的每个词就都不再生成。代价：新曲目若恰在相近位置，旧行在丢弃之后才出生的粒子可能在新曲目上方飘完一个寿命。**歌词区不显示歌词时全部丢弃**（`LyricsView.showingLyrics` 为假）；暂停仍是歌词，粒子原地冻结；关掉「粒子」或「逐字」时立刻清空。**行数据的求值时机**：不让 `LyricLine.particleLine` 直接读每个 delegate 的 `x`，因为 Row 排版时逐个设置 `x`，整个绑定会随词数平方级重算。所以：① `particlesWanted` 只设在当前块的原文行上，且是绑定里第一个读的量，关着时其余一概不求值；② 绑定只经 `wordRepeater.itemAt(i)` 把 delegate 本身交给层，层在收到行数据时自己读位置；③ Row 的 `positioningComplete` 递增 `particleLayoutRevision`，词摆好后再取一次，保证位置是最终的；④ 不含滚动的行横坐标单独成属性 `particleRowX`，直接写在绑定里会让绑定随跑马灯滚动逐帧重算；⑤ `setLine` 对未变的行直接返回，先 `toVariant()` 再比较，因为两个 `QJSValue` 只在是同一个对象时才相等。**出生高度按词取**：每个词是各自垂直居中的 `Text`，回退到 CJK 字体的词与拉丁词基线不同，字顶因此按该词 delegate 的 `baselineOffset` 与该行字号下「国」的字形顶算。**气流的相位用未滚动的横坐标**，滚动作为跟随偏移另加，否则滚动途中相位会跟着变。`LyricLine.envelopesAnimate` 是可写属性，只为测试能把它关掉；`WordParticleLayer` 的 `describeSnapshots()`、`describeLine()` 与 `updateRequests()` 只给测试用。**未被自动测试覆盖**：`updatePaintNode` 里的 `markDirty(DirtyGeometry)`（不用 GL 测不到，私有头文件 Debian CI 也不装）与 `delete oldNode`（只有 LSan 看得出，CI 不跑）；`particleLine` 的求值次数（测试数的是 `lineChanged`）；真实 GL 下画出来的像素；`main.qml` 把三项配置接到 `LyricsView` 的那几行（只有 qmllint 能挡住属性名拼错） |
| 78 | **副歌词**：主歌词下方的翻译或罗马音，界面上叫「副歌词」（英文 `Secondary lyrics`），配置键与前端 QML 命名用 `SecondaryLyric` / `secondaryLyric*`；C++ 与快照里的 `translation`／`romanization` 是数据种类，不改名。**可单独设置的范围**：字族、字号（像素）、字重、斜体；描边、行高、过长歌词处理仍跟随主歌词，逐字与粒子仍只作用于主歌词，主歌词不加斜体。**键**（桌面、面板各一套，亮/暗各一份，全部进 `ThemePolicy.darkDefaults`）：`<form>SecondaryLyricSource ∈ {translation, romanization, none}`，合并原 `<form>ShowTranslation` 与 `<form>SecondLineSource`，默认桌面 `translation`、面板 `none`，与两旧键的默认组合一致；`<form>SecondaryLyricColorEnabled`／`<form>SecondaryLyricColor` 即原 `SecondLineColorEnabled`／`SecondLineColor`，默认值不变；另有 `<form>SecondaryLyricFontEnabled`（默认 false）、`…FontFamily`（默认空串，规则同决策 30 的 `<form>FontFamily`）、`…FontSize`／`…FontWeight`（默认等于该形态主歌词的默认值）、`…FontItalic`（默认 false）。`FontEnabled` 关时副歌词用主歌词实际生效的字族、字号、字重，不斜体；开时四个值都用副歌词自己的，字号是绝对像素，改主歌词字号不带动它。**斜体与字重**：字族有斜体字面时，勾上斜体后字重只在斜体字面里吸附，设置页的字重列表也换成斜体字面实际有的档位；字族没有斜体字面（中日韩字体基本如此）时由 Qt 合成倾斜，字重仍按直立字面吸附。任何组合都只请求字体真正有的字面，不合成粗体（决策 30）。`FontCatalog` 为此提供按斜体取字面的接口，`FontPolicy` 的吸附考虑斜体。**迁移**：旧四键 × 桌面/面板 × 亮/暗共 16 项留在 `main.xml` 只供读取。`ThemePolicy.migrateConfiguration` 升到版本 2，仍用 `themeConfigVersion`；版本 < 2 时对四套各执行一次：`SecondaryLyricSource = ShowTranslation ? SecondLineSource : "none"`（`ShowTranslation` 为 false 时不看 `SecondLineSource`），颜色两键原样拷贝。这一步排在版本 1 的亮色整套拷贝**之前**：版本 0 的实例先把暗色旧键迁到新键名，版本 1 那一步再按新的后缀表判断是否改过、整套拷到亮色，亮色副本因此也落在新键名上。**设置页**（桌面、面板共用 `AppearanceSection`）：新开「副歌词」分节，「过长歌词」「切行动画」移到分节标题之上；分节内依次为「副歌词：」（翻译／罗马音／不显示）、「副歌词颜色：」勾选框「与主歌词颜色分开设置」+「颜色：」、「副歌词字体：」勾选框「与主歌词分开设置」+「字体：」「字号：」「字重：」「斜体：」四行；选「不显示」时其余行全部隐藏。**打开开关时的取值**：字体开关打开时，若字族、字号、字重、斜体四个值都还等于各自键的默认值，就把主歌词当前的字族（存储值）、字号、字重拷过来，预览不跳；否则保留上次的值，关掉再打开原样恢复。颜色开关同理：颜色仍等于键的默认值时拷贝「文字色 + `0xad` 透明度」，改过则保留；亮色一套按亮色键自己的默认值判断。**实现细节**：下拉框第三项用独立的 msgctxt 译为「不显示」，背景、切行动画的「无」是另一条；`SecondaryLyricSource` 取值无法识别时按翻译处理，与旧 `SecondLineSource` 一致；行高百分比按副歌词自己的字号计算，底边距与粒子仍按主歌词字号；切换斜体只在显示与渲染时吸附字重、不写回，只有换字族才写回吸附后的字重（决策 30），打开字体开关时拷贝的是主歌词存储的字重；拿来比较的默认值取自 Plasma 传给配置页的 `cfg_<key>Default`。迁移的一个直接结果：版本 0 的面板若 `ShowTranslation=false` 而 `SecondLineSource=romanization`，折成 `none` 后等于默认值，不算改过，不会整套拷到亮色。英文界面、Plasma 默认字体下，外观分节在副歌词各行显示时已接近单栏阈值，英文标签不宜再加长。 |
| 79 | **全局模式下的本曲偏移**：全局偏移开启时，生效偏移 = 全局值 + 本曲值；关闭时只用本曲值（决策 41）。本曲值与单曲模式共用 `offset` 表，一首歌只有一个值；升级前已开全局、又调过单曲值的歌会在全局值上叠加旧值，这一点归入 CHANGELOG 里该功能的 Added 条目。**范围**：本曲值也纳入 ±10000 ms 的存储层不变量，读写两侧都夹（决策 41 的理由同样适用；库里超出的旧值读出即按截断后的值生效）；两者相加最多 ±20000，不再另夹。两个 SpinBox 共用 `LyricStore::maximumOffsetMs()`；`LyricStore` 不提供全局值的增量调整接口（全局值只在配置对话框里改）。**快照**：`lyric.offsetMs` 是守护进程算好的生效值（全局开 ? 全局值 : 0）+ 本曲值；`lyric.trackOffsetMs` 是本曲值（没有歌词引用时为 0）。`LyricSource` 有对应属性，并暴露当前歌词引用供设置页钉住。**右键菜单**永远只改本曲值，两种模式文案相同：「歌词提前 0.5 秒」「歌词延后 0.5 秒」「重置本曲偏移（%1 毫秒）」，%1 为本曲值；没有当前歌曲或没有歌词引用时三项禁用，本曲值为 0 时重置项禁用。`AdjustOffset`/`ResetOffset` 因此只写本曲表，任何模式都要求有歌词引用（决策 55）；全局值只在配置对话框里改（`GlobalConfig` 直写 SQLite + `RefreshGlobalOffset`）。**全局设置页**：全局值那一行叫「全局偏移：」；全局模式下在开关下显示说明「每首歌的实际偏移 = 全局偏移 + 本曲偏移；右键菜单只调整本曲偏移。」；另有「当前歌曲：标题 — 歌手」与「本曲偏移：」两行，两种模式都显示，范围共用 `maximumOffsetMs()`、步长 100；没有当前歌曲时禁用并写「没有正在播放的歌曲」，当前歌曲没有歌词引用时写「当前歌曲没有歌词」；全局模式下再显示「实际生效：±N 毫秒」，取全局与本曲两个输入框的值相加，有未应用的改动时加「（应用后）」。**本曲偏移随「应用」提交**：未改动时这一行实时跟随快照，换歌、菜单调整立即反映；一旦改动，就钉在当时那首歌的歌词引用 `(provider, trackId)` 及其标题上，其后换歌则标题照旧并标「（已切歌）」，菜单对这首歌的调整也不再改输入框；应用时经控制方法 `SetOffsetForTrack(provider, trackId, offsetMs)` 按引用写入绝对值，覆盖期间菜单的调整。该方法不校验当前指纹（引用本身指明了是哪首歌，不会写错），只校验 provider 属于守护进程支持的源、trackId 非空，值同样截断；写的若是当前歌曲则立即重发快照。成功后这一行恢复跟随当前歌曲。全局值与本曲值分开保存、分开报错，一个失败不回滚另一个，失败的那项仍算未保存、「应用」保持可用。**实现细节**：`SetOffsetForTrack` 除守护进程支持的源外也接受 `waylyrics`——决策 9 导入的歌词以 `waylyrics/<id>` 作为当前引用发布，菜单本就能调它们；错误码 `provider-unsupported`、`track-id-empty`，写入失败为 `offset-save-failed`。`LyricSource.setOffsetForTrack()` 不走带指纹校验的控制通路，结果经 `offsetForTrackFinished(provider, trackId, offsetMs, errorCode, error)` 返回。设置页的状态在 `TrackOffsetEditor.qml`，保存编排在 `OffsetSaver.qml`，两者用假对象在 `tst_trackoffset.qml` 里测试；`ConfigGlobal.qml` 的 `unsavedChanges` 必须是指向 `OffsetSaver` 的 alias：全局保存失败时 `OffsetSaver` 在值不变的情况下于下一轮事件循环重发 `unsavedChangesChanged`，只有 alias 能把它传到 `AppletConfiguration.qml`，「应用」因此保持可用。歌词搜索期间（`lyricState` 为 `searching`）不显示「当前歌曲没有歌词」，SpinBox 仍禁用；本曲写入失败且错误码为 `offset-save-failed` 时错误条只显示固定句，其它错误再加一行原因。「（已切歌）」比较的是歌词引用，所以编辑后同一首歌换了歌词源也会标出，应用写回的是原来那个引用。「实际生效」的正数带 `+`。**已接受的残留**（与决策 41 同类，范围更大）：本曲值异步保存，点「确定」或回车、shell「有未保存改动」提示框里点「应用」、点「应用」后回复未到就取消／Esc 或切换分类时，页面已经关闭，看不到本曲保存失败的提示，值本身仍会写入。`tools/import-waylyrics` 经 `setOffset` 导入的偏移同样截断到 ±10000。 |
| 80 | **待唱行**：桌面形态在当前行（连同其副歌词）下方显示下一行歌词，界面上叫「待唱行」，英文原文用 next line；不用 upcoming，因为逐字颜色「未唱：」的原文是 `Upcoming words:`。**哪一行**：`LyricSource.nextText`（`nextLineChanged` 通知）取调整偏移后的播放位置之后最早进场的那一行——不提前时一行在开始时进场，桌面的提前进场见决策 81；同一开始时间有多行时取最后一行，与 `currentLineIndex()` 对同一开始时间的取法一致。找行的函数放在 `core/lyric/timeline.cpp`。第一行进场之前，以及一行开始 10 s 后下一行仍未进场的长间奏里（`finalizeEndTimes()` 把行尾截在 10 s），当前位空着，待唱行照样显示；最后一行进场之后为空。只在显示歌词时出现，条件与粒子的 `showingLyrics` 相同：搜索中、未找到、出错、停止播放时没有待唱行，暂停时保留。**样子**：0.75×，用 `scale` 变换而不改字号。歌词的 `Text` 用曲线渲染（决策 82），Qt 6.6 上是 Qt 默认的距离场渲染，两种渲染缩放都不发虚。颜色取 `<form>WordUnsungColor`、不透明度乘 0.6，开了描边时描边色的不透明度同样乘 0.6，不新增颜色项，层次上依次是当前行、副歌词（68%）、待唱行。不带副歌词，升为当前行时副歌词再淡入；不逐字、不抬升，没有光晕和粒子。过长时不论「过长歌词」选哪一档都只按 `fit` 缩小，缩到下限仍放不下就在末尾省略，不滚动也不折行：折行会让待唱行的高度在一行和两行之间跳，滚动会让模糊每帧重新生成。**一直模糊到升为当前行**，所有切行动画模式下都模糊，因为它是待唱行静止时的样子，不是动画。强度 `desktopNextLineBlur` 取 0–100%，每档 5，默认 25；0 只关掉常驻模糊，浮现与退场的过渡模糊是动画，照样生效，所以 0% 时待唱行仍从模糊浮现到清晰；超出 0–100 的配置值（手改配置文件）取边界值；强度按字号等比缩放。用 `MultiEffect` 实现。它不是高斯模糊，而是 3–5 级逐级减半的缩小图按 `blur × blurMax` 非线性混合（qtdeclarative v6.11.2 `src/effects/qquickmultieffect.cpp:1610-1631`、`:1723-1733`），参数与像素没有对应关系，按截图观感校准。**开销**（qtdeclarative v6.11.2）：各级模糊纹理只在源内容变化时重画（`src/quick/scenegraph/qsgrhilayer.cpp:71-73`），静止时就是每换一行一次，其余帧只多一次合成绘制；切行过程中有两段例外：升行块在常驻模糊消退期间颜色逐帧变化，唱完行在退场期间最后一个词的抬升可能还在回落，这两段时间里源纹理和各级模糊纹理每帧都重画。待唱行的 `scale`、`opacity` 动画只影响合成（缩放经 `setMatrix`，`src/quick/items/qquickwindow.cpp:2203-2225`；不透明度经 `setOpacity`，`:2372-2397`），`blur` 数值变化只改混合权重（`qquickmultieffect.cpp:1137-1148`），都不重画纹理。`autoPaddingEnabled` 关着（`qquickmultieffect.cpp:1806-1840` 因此不加内边距），模糊需要的内边距做在源里，即 `AnimatedLyric.blurPadding`；显存随部件宽度与模糊强度增长。**编排**（上移推入，决策 28；时长与位移是 `AnimatedLyric.qml` 的常量）：待唱行的位置按弹簧升入当前位；大小与颜色平滑过渡，不跟弹簧冲过头；常驻模糊很快消退，因为当前行第一个字可能在换行那一刻就开唱——不提前进场时总是如此，提前时上一行唱到本行开始（LRC 的连续行）或与本行重叠的行也是（决策 81）；副歌词稍后淡入。新待唱行在换行后略等片刻再浮现：淡入、上浮、放大到静止大小，模糊从更强落到常驻强度。上浮距离与过渡模糊和常驻模糊一样随字号等比缩放；副歌词与所在行作为一整块一起模糊，所以唱完行的副歌词随它一起模糊。「淡入淡出」时两个位置各自原地交叉淡化；「无」与系统关闭动画（`Kirigami.Units.longDuration <= 1`，同决策 40：Plasma 里把动画速度调到最快时这个值是 1，不是 0）时直接切换。**设置**：`desktopShowNextLine`（Bool，默认 true）与 `desktopNextLineBlur`（Int，默认 25），亮暗各一份（`desktopLight…`），进 `ThemePolicy.darkDefaults`（决策 76）。桌面外观页「切行动画」下面一行「待唱行：」勾选框「显示待唱行」（`Next line:`／`Show the next line`），勾选时再显示「模糊强度：」百分比数值框（`Next line blur:`），不加说明文字。中文标签不用「待唱行模糊强度：」：它比页面上其他中文标签都长，随勾选框显示和隐藏时整列标签会宽窄变化。面板没有这两项，也不显示待唱行（决策 39：面板放不下第三行文字）；面板里按空格、回车或全局快捷键弹出的是桌面那份 `fullRepresentation`，它和抬升等其他外观项一样按桌面的键显示，所以弹窗里有待唱行；但弹窗里的待唱行不提前进场，提前量跟部件的形态走，不跟表示走（决策 81）。弹窗的默认高度取 `fullRepresentation` 的 `implicitHeight`（plasma-desktop 6.7.5 `CompactApplet.qml:271-280`，是个绑定，弹窗开着时会跟着变），所以开着待唱行时，非面板形态的 `implicitHeight` 取 gridUnit×7.5 与「曲目信息 + 整组 + 上下边距」名义高度中较大的一个；整组按设置算（副歌词来源不是 none 就算上副歌词一行），不按每一行算，免得开着的弹窗逐行改尺寸。关掉待唱行时保持 gridUnit×7.5。桌面部件只看 `Layout.*`，不受影响。**高度**：不改 `Layout.*` 尺寸提示，也不在放不下时自动隐藏，显示与否只由开关决定。Plasma 6.7.5 的桌面布局只看容器的 `Layout.minimum*`／`preferred*`，调高任何一个，已放好的部件都会在下次登录时长高（plasma-workspace v6.7.5 `components/containmentlayoutmanager/gridlayoutmanager.cpp:268-300`），并写回保存的几何信息（`abstractlayoutmanager.cpp:111-114`），不会再缩回。放不下的部分画到底板外，容器链不裁切。**摆放**（桌面）：整组（当前行块加待唱行）放得下时在歌词区内垂直居中；放不下时当前行块贴歌词区上沿、只往下溢出，所以不会被决策 28 的上沿裁切裁掉，也不压到曲目信息上。面板照旧居中：面板的高度由面板决定，画出面板窗口的部分本来就看不见，居中才让歌词压在面板的中线上；贴上沿会让开了副歌词的两行整体往下掉出面板。关掉待唱行时，当前行块单独按同一规则摆放，太矮的部件因此只往下溢出，不会上下一起溢出。不让当前行在开关待唱行时保持原位：那样部件够高时整组会偏上 |
| 81 | **待唱行提前**：桌面形态上待唱行不等开唱，最多提前一段时间升入当前位；设置页上叫「待唱行提前」，英文原文 `Next line lead:`。记提前量为 L（`desktopLeadInMs`），下文的时间都是扣除偏移后的歌词时间（`positionMs − offsetMs`，与 `currentLineIndex()` 相同）。**进场时刻**：对第 i 行，记 p 为开始时间严格早于它的最后一行（行已按开始时间稳定排序，p 就是前一组的最后一行）；没有 p（第一组）时 `entry = startMs − L`，有 p 时 `entry = min(startMs, max(p.endMs, startMs − L))`。含义：上一行结束到本行开始的空档短于 L 时，上一行一结束本行就进场；空档长于 L 时在开唱前 L 进场；上一行结束晚于本行开始（重叠的行）时按本行开始进场，不推迟；LRC 的连续行（`endMs` 等于下一行的开始）没有空档，换行时刻不变；第一行开始早于 L 时，播放一开始它就在当前位。同一开始时间的一组共用进场时刻。p 结束晚于它自己的开始，而它的开始不早于前面任何一组的进场时刻，所以跨组的进场时刻严格递增。**下标**：当前行是进场时刻不晚于位置的最后一行，位置已到它的 `endMs` 时为 -1，同组取最后一行；待唱行是进场时刻晚于位置的第一行，同一开始时间有多行时取最后一行（决策 80）。实现是 `core/lyric/timeline.cpp` 的 `lineEntryMs()`，`currentLineIndex()`、`nextLineIndex()`、`nextBoundaryMs()` 各带一个默认为 0 的 `leadMs` 参数，负值按 0 处理。L = 0 时 `entry = startMs`，三个函数与不带提前量时逐位相同（`tst_timeline` 对照钉住）。**唤醒**（决策 38）：L > 0 时 `nextBoundaryMs()` 的候选再加上每行的进场时刻，L = 0 时候选集合不变；提前进场的行，开始时刻仍是候选，到时只空算一次。**显示**：进场后就是当前行——大小、颜色、副歌词、逐字都按当前行，字保持未唱色，到各自的开始时间才逐字点亮；升位动画、粒子与唱完行的退场时机都不变，不加倒计时或别的提示。提前进场时 `currentLineChanged` 照样先于 `nextLineChanged` 发出，新当前行的下标与文字等于上一次记下的待唱行，所以决策 28 把它判作顺序换行、按弹簧升位，不会退成交叉淡化。拖动进度或跳转落进某行的提前窗口按跳转处理，交叉淡化到该行；暂停时位置不动，状态保持（决策 14 ④）；行结束早于它最后一个字（部分 QQ 行如此）时仍按行的 `endMs` 算。**作用范围**：只有桌面部件（`root.onDesktop`）。`main.qml` 给根上唯一的 `LyricSource` 设 `leadInMs: root.onDesktop ? Math.max(0, Math.min(5000, root.appletConfig.desktopLeadInMs)) : 0`，面板部件的单行和它的弹出窗口因此都是 0，不建第二个实例。`LyricSource.leadInMs` 是可写属性，负值按 0 处理；当前行与待唱行的全部属性（`currentLineIndex`、`currentText`、`currentTranslation`、`currentRomanization`、`currentWords`、`currentSyntheticWords`、`nextLineIndex`、`nextText`）都按它算，值改变时立即在同一位置重算、发出相应的行信号并重新武装定时器；服务不可用时帧定时器停着、行不动，等服务回来的那次重载再按新值计算。**配置**：`desktopLeadInMs`，Int，默认 2000，`main.xml` 里声明 `<min>` 0、`<max>` 5000，但部件加载时读到的值不经夹取（KConfig 6.30.0 / libplasma 6.7.5：构造 KConfigLoader 后没有调用 `load()` 或 `read()`，要等配置变化才夹）。所以由 `main.qml` 夹值，写成 `Math.max(0, Math.min(5000, …))`，手改配置文件得到的越界值按最近的一端算，与决策 80 的模糊强度在 `LyricsView.qml` 里的夹法相同。设置页的数值框显示夹过的值（`SpinBox` 把 `value` 限在 `from`–`to` 之内），`cfg_desktopLeadInMs` 保留原值，直到用户动了数值框才写回范围内的值。两套外观共用，不进 `ThemePolicy.darkDefaults`，没有 `desktopLight…` 副本：提前量是时间行为，不随外观变，与 `desktopHideAnimationMs` 一样（决策 76）。**设置页**：桌面外观页主题标签框下方的「行为」小节（`Behavior`）第一行是「待唱行提前：」数值框（0–5000，每档 100，显示为「%1 毫秒」），不随自动隐藏开关显隐，下附一段说明：「待唱行最多提前这么久升为当前歌词；两句间隔更短时，上一句唱完就升上来。设为 0 毫秒则开唱时才换行。」（英文原文 `The next line becomes the current line up to this long before it is sung. If the gap between lines is shorter, it moves up as soon as the previous line ends. At 0 ms it moves up when it starts.`），样式与外观页其他说明相同；其后是自动隐藏的四行。面板外观页的对应小节仍叫「自动隐藏」。不用字面规则（每行都在 `startMs − L` 进场），因为歌词一密就错行，前几行从没在自己开唱时待在当前位。不截短上一行（`max(上一行开始 + 1 s, startMs − L)`），因为上一行没唱完就被换走。不作用于面板部件的弹出窗口，因为它只能用键盘焦点加空格、回车或全局快捷键打开（plasma-desktop 6.7.5 `CompactApplet.qml:95-104`），为它多建一个 `LyricSource` 实例、多一个设置行不划算。不分亮暗两份，因为提前量是时间行为，不是外观。不写死常量，因为合适的提前量和字号、阅读速度、是否显示逐字有关，设为 0 还能退回开唱时才换行。**已知代价**：逐字时钟（`wordClockRunning`，决策 69）在每个提前窗口里最多多跑 L；L > 0 时每行多一次进场唤醒（进场时刻与上一行的结束或本行的开始重合时不多）。**测试**：`tst_timeline`、`tst_lyricsource`、`tst_nextline.qml`、`tst_leadinsetting.qml`，以及 `tst_configschema` 对键的类型、默认值、范围与 `main.qml` 夹值绑定的核对 |
| 82 | **歌词与曲目信息的文字渲染**。`LyricLine.qml` 的 `LyricText` 统一用 `Text.CurveRendering` 绘制整行、描边副本、逐字正文和发光源。Qt 6.6 没有该枚举，沿用 `Text.QtRendering`。曲线渲染可避免连续出现新汉字时距离场字形纹理大幅扩张，并保留待唱行的缩放动画。小字号的笔画边缘可能略有变化。只在部件内选择渲染方式，给整个 `plasmashell` 限制纹理尺寸会影响其他部件。 |

### 质量与发布
| # | 决策 |
|---|---|
| 33 | 诊断四件套：**① journal**——daemon 是 systemd user service，消息处理器无条件安装并写 stderr，由 systemd 收进 journal（`journalctl --user -u plasma-lyricsd -f`），输出形态按 stderr 的实际去向三分，见决策 64。不能指望「直通 journal、零实现成本」：Qt6 若带 journald 支持（Arch 的 qt6-base 是，Debian 13 的 `libqt6core6t64` 6.8.2 不是），其默认消息处理器在进程没有控制终端、stderr 也不是 tty 时走 `sd_journal_send()` 而非 stderr（systemd user service 正是这种情况；从终端运行时照样写 stderr，`QT_FORCE_STDERR_LOGGING=1` 强制写 stderr），且 journald 只按 syslog 优先级着色、不认应用自己打的级别文字，因此原生着色与去重都需要显式实现；**② 可配置日志文件**——`logging/fileEnabled` 默认 `false`，路径 `logging/filePath` 默认 `~/.local/share/plasma-lyrics/plasma-lyricsd.log`，开启后与 journal 并行写；**③ `plasma-lyricsd --explain "<标题>" "<歌手>"`**——离线打印匹配全过程，调匹配逻辑时的主力工具；**④ 分类日志与调试开关**——七个 `QLoggingCategory`（`plasmalyrics.daemon`/`.resolver`/`.mpris`/`.provider.netease`/`.provider.amll`/`.provider.local`/`.provider.qq`），默认 info；`logging/debug` 打开对应 debug 级输出；三层过滤规则叠加、优先级依次升高——kdebugsettings 写入的 `qtlogging.ini` < 该开关调用的 `QLoggingCategory::setFilterRules` < `QT_LOGGING_RULES` 环境变量，因此开关开启时在 kdebugsettings 里单独关闭某个分类不生效（仅指 debug 开关；kdebugsettings 设的 info/warning 阈值仍生效）。`daemon/plasma-lyricsd.categories` 随 `BUILD_PLASMOID=ON` 安装，这七个分类因此在 kdebugsettings 中可见；部件自己的 `plasmalyrics.config`（决策 75）也在同一个文件里，所以 kdebugsettings 中实际可见的是八个分类，但 `logging/debug` 只管这七个，不管 `plasmalyrics.config`。**不做设置里的日志面板**（实现要两天、半年用两次，`--explain` 覆盖同一需求且离线可重复）|
| 75 | **设置变更日志**：四类改动全部记录——①「歌词服务」页保存 daemon INI（`BackendConfig::save`，`~/.config/plasma-lyrics/plasma-lyricsd.ini`）；②「全局设置」页保存全局偏移进 `LyricStore` 的 SQLite `setting` 表（`GlobalConfig::save`，键 `globalOffsetEnabled`/`globalOffsetMs`）；③桌面外观/面板外观/文本三页的每个 per-instance kcfg 键，前端经 `Plasmoid.configuration` 的 `valueChanged` 信号观察，因此程序化写入（如应用启动时的文本设置迁移）与用户手改**不加区分地**一并记录——挂钩只有这一处，用户明确要求两者都记；④「保存并重启服务」的重启请求与结果各记一行。**机制**：保存时先读一次当前存储值，与将写入的值比较，写入成功后按变化的键各记一行，归到新 `QLoggingCategory` `plasmalyrics.config`（info 级，默认严重级别 info，不产生 debug 输出，且不受 `logging/debug` 开关影响——该开关只管 daemon）。前端跑在 plasmashell 进程里，这些行落进 plasmashell 自己的 journal：`journalctl --user QT_CATEGORY=plasmalyrics.config`；不加 `-u` 会与 daemon 的行混在一起。**转发**：同时经 D-Bus `io.github.swim233.PlasmaLyrics.Control` 接口的四个只管记日志、不改变任何状态的方法转发给 daemon——`NoteConfigChange(store, applet, form, key, oldValue, newValue)`/`NoteSaveFailed(store, reason)`/`NoteRestartRequested()`/`NoteRestartFinished(success, error)`；daemon 收到后在 `plasmalyrics.daemon` 分类记同一行，因此也会出现在 `journalctl --user -u plasma-lyricsd` 与可选日志文件里。两侧渲染这行文本的代码只有一份——共享 formatter `core/log/configlog.h`，双方都 include，保证两份记录逐字节相同。**转发是尽力而为**（`QDBus::NoBlock`，不等回复、不处理错误，用户决定）：daemon 未运行、或是不带这四个方法的旧版本时，只有前端那份存在；「保存并重启服务」的请求通知与重启发出的 SIGTERM 存在竞态，通知几乎总是先到但不保证。**daemon 信任调用方**：不做鉴权或校验，伪造行是否值得为此设计一套 D-Bus 认证机制，用户已判定不值得。**行格式**（沿用决策 61 的 `key=value` 风格）：`store` 取 `ini`/`db`/`applet`；`applet` 行额外带 `applet=<Plasmoid.id> form=desktop\|panel`；`key` 是存储键原名（如 `providers/enabled`、`globalOffsetMs`、`desktopFontSize`）；`old`/`new` **一律经 `quoted()` 加引号**，数字与布尔值也不例外（`true`/`false`，列表用逗号拼接），使两个字段不论键的类型是什么都以同一种方式解析。级别上保存失败与重启失败为 warning，变更、重启请求与重启成功为 info。示例：`config changed store=ini key=providers/enabled old="local,netease" new="local,netease,qq"`；`config changed store=db key=globalOffsetMs old="0" new="-300"`；`config changed store=applet applet=12 form=desktop key=desktopFontSize old="34" new="36"`；`config save failed store=ini reason="proxy-url-invalid"`；`config restart requested`；`config restart finished result=ok`。保存失败的 `reason` 取 `proxy-url-invalid`/`ini-access-error`/`ini-format-error`/`db-open-failed`/`db-write-failed` 之一，且失败时不产生任何变更行（没有真正落盘任何东西）。`network/proxyUrl` 可能带凭据：**是否变化的判定用存储原文（含凭据）比较**，只有写进日志的 `old`/`new` 两个值经过脱敏——能解析成 `scheme://host:port` 时按此渲染（`ProxySpec::display()`），解析不出时走 `ProxySpec::redactedForLog()`，两者都不安全时渲染成 `redacted(length=N)`。因此**只改凭据、host/port 不变**时仍会记一行，只是 `old`/`new` 渲染出来完全相同（如 `old="socks5://h.test:1080" new="socks5://h.test:1080"`）——这是有意的：这行只证明「值变了」，不泄露变成了什么。其余键一律原样记录，判定与渲染用同一个值，不存在这种脱敏后撞车的情形。**不覆盖**手改 INI 文件或 appletsrc 文件（没有任何观察点可挂）；daemon 重启后的 `started …` 行仍会显示重启后的生效配置。新分类 `plasmalyrics.config` 加进 `daemon/plasma-lyricsd.categories`，随 kdebugsettings 可见|
| 34 | 测试必须项见第 6 节 |
| 35 | i18n 第一天就做；正式分发渠道是 AUR 与随 GitHub Release 发布的 Debian 13 `.deb`（第 7 节）；**不上 KDE Store** |
| 72 | **`-Werror` 闸门与具名初始化——保护强度分三档，不能压成一句话**：CI 的 **Arch job** 跑 `-Wall -Wextra -Wpedantic -Werror` 的构建与 `ctest`；**Debian 13 job 未接入**；项目的**默认构建仍然不设任何警告选项**。测试目标单独加了 `-Wno-missing-field-initializers`，生产目标没有；生产代码里接入时触发警告的聚合初始化已改为具名形式，仍有位置构造点（见残留风险）。三档保护：**① 始终生效**——具名初始化的 designator 必须按声明顺序书写，否则是 C++20 语言规则层面的硬编译错误，与警告开关无关；**② 仅在 `-Werror` 构建里生效**——少写一个成员会报错，默认构建（也就是实际打包发布的那个）不受益；**③ 完全没有保护**——designator 都写对、只把两个同类型成员的**值**互换，在满警告下也零诊断。所以具名初始化挡住的是「按位置错位赋值」，挡不住「换位赋值」。`-Wmissing-field-initializers` **只取决于被省略的成员有没有类内默认初值，与位置初始化/具名初始化无关**，成员类型自带默认构造函数（如 `std::optional`、`QString`）**不**豁免。`matcher.cpp` 里那两个 `switch` 的穷尽性由 **`-Wswitch`** 强制：给 `StrippedVariantDurationGateOutcome` 加值而漏改 switch 时，默认构建静默通过，`-Werror` 构建失败。**强类型化（单字段 wrapper）明确不做**：它是唯一能让「换位赋值」变成编译期错误的办法，但要动 QML `Q_PROPERTY`、JSON 序列化、`Q_DECLARE_METATYPE` 三条边界，属独立立项。**残留风险**：存在相邻同型成员、又有纯位置构造点的聚合结构体不止一个（如决策 67 的 `StringListSetting`）；`matcher.cpp` 的 `QueryTitleVariant`（两个相邻 bool）编译器看不见，但有 `tst_matcher` 用例钉住 |

---

## 4. 缓存 schema

存 `~/.local/share/plasma-lyrics/lyrics.db`——**不是 `~/.cache`**，因为库内含 `offset` 这类
不可再生数据（waylyrics 把 per-track offset 放在 `~/.cache` 里，有被系统清理的隐患）。

```sql
-- 歌词正文（可再生）
CREATE TABLE lyric (
  provider    TEXT    NOT NULL,          -- 'local' | 'netease' | 'amll' | 'qq' | 'waylyrics'
  track_id    TEXT    NOT NULL,          -- provider 内稳定引用
  fetched_at  INTEGER NOT NULL,
  origin      TEXT,                      -- 规范化后的行数组 JSON
  translation TEXT,
  has_words   INTEGER NOT NULL DEFAULT 0,
  metadata    TEXT,                      -- 来源、作者、内容版本等 JSON
  PRIMARY KEY (provider, track_id)
);

-- 指纹 → 当前实际采用的 TrackRef；保留旧表供兼容
CREATE TABLE fingerprint (
  fingerprint TEXT    PRIMARY KEY,
  provider    TEXT    NOT NULL,
  track_id    TEXT    NOT NULL,
  matched_at  INTEGER NOT NULL,
  score       REAL                       -- 当时的匹配得分，便于事后复盘
);

-- 同一指纹可保留每个 provider 各自的成功映射
CREATE TABLE provider_fingerprint (
  fingerprint TEXT NOT NULL,
  provider    TEXT NOT NULL,
  track_id    TEXT NOT NULL,
  matched_at  INTEGER NOT NULL,
  score       REAL,
  PRIMARY KEY (fingerprint, provider)
);

-- 用户明确指定的单曲首选；不存在即按全局顺序自动选择
CREATE TABLE track_preference (
  fingerprint TEXT PRIMARY KEY,
  provider     TEXT NOT NULL,
  updated_at   INTEGER NOT NULL
);

-- provider 级负缓存；网络 5 分钟，其他失败默认 7 天
CREATE TABLE provider_miss (
  fingerprint   TEXT NOT NULL,
  provider      TEXT NOT NULL,
  tried_at      INTEGER NOT NULL,
  reason        TEXT NOT NULL,
  cache_version TEXT NOT NULL DEFAULT '',
  PRIMARY KEY (fingerprint, provider)
);

-- 旧全局负缓存仅为迁移兼容保留；新解析流程不读取它
CREATE TABLE miss (
  fingerprint TEXT    PRIMARY KEY,
  tried_at    INTEGER NOT NULL,
  reason      TEXT                       -- 'no-candidate' | 'network' | 'not-music'
);

-- 用户手工偏移（不可再生）
CREATE TABLE offset (
  provider  TEXT    NOT NULL,
  track_id  TEXT    NOT NULL,
  offset_ms INTEGER NOT NULL,
  PRIMARY KEY (provider, track_id)
);

-- 全局偏移（不可再生）与一次性迁移标记
CREATE TABLE setting (
  name  TEXT PRIMARY KEY,                -- 'globalOffsetEnabled' | 'globalOffsetMs' | 'migration/…'
  value TEXT NOT NULL
);
```

**按 provider 的负缓存是必需的**，不是优化：不做它，每看一个 B 站视频都会向所有在线源
重复搜索；若继续使用旧全局 miss，又会让升级前的网易云失败错误抑制新加入的 AMLL。

**解析器修正后的一次性清理用 `setting` 表里的标记行，不用 `user_version`**：成功的歌词行永不过期，
旧版解析存下的残缺正文不清掉就会一直显示。`LyricStore::purgeWordLevelLyricsOnce` 在同一个
`BEGIN IMMEDIATE` 事务里读标记、删除该源 `has_words=1` 的 `lyric` 行、删除该源 `reason='empty'`
的负缓存以及经 `provider_fingerprint`/`fingerprint` 指向被删曲目的指纹上的该源负缓存、写入标记，
要么全部生效，要么全不生效；`fingerprint`、`provider_fingerprint`、`offset`、`track_preference`
与其他源的行不动——映射指向缺失的 `lyric` 行时 Resolver 本就退回联网搜索，偏移按
`(provider, trackId)` 保存，重新匹配到同一曲目时照常生效。门槛不能是 `user_version`：v0.3.0
起每个已发布版本打开库时都无条件写回 2，包括升级后仍在运行旧模块的 plasmashell，版本门槛会被
改回去、清理会重跑。只在 daemon 打开库成功后执行，不放进 `executeSchema`：plasmashell 也会打开
同一个库，而那时旧 daemon 可能仍在按旧解析写入，写在标记之后的行永远不会被清；daemon 持有单实例锁，
执行时不可能有别的 daemon 在写。失败只记 warning，事务回滚，下次启动再试。现有标记：
`migration/qq-qrc-reparse-1`，对应决策 68 的两处 QRC 解析修正：正文在未转义的 `"` 处截断，
以及字里形如 `(1,2)` 的文字被当作时间戳拆开。

**手工改歌词不改数据库**，走 `~/.local/share/plasma-lyrics/overrides/<provider>:<id>.lrc`：
指纹已映射到某个歌词引用时，Resolver 在读缓存正文之前经 `core/store/` 的覆盖读取器（`LyricOverrideStore`）读取它（决策 59）。
这样缓存保持"纯粹可再生"的语义，覆盖目录是"你的数据"，备份时只需备份后者。

---

## 5. Provider 接口

```cpp
struct TrackQuery { QString title; QStringList artists; QString album; qint64 lengthMs;
                    QHash<QString, QStringList> platformIds; QString mediaSrc; };
struct Candidate  { QString trackId; QString title; QStringList artists;
                    QString album; qint64 lengthMs; QStringList alternateTitles;
                    QString contentId; QHash<QString, QStringList> platformIds;
                    QStringList authors; };
struct LyricDocument { LyricLines lines; int offsetMs; bool hasWords; QJsonObject metadata; };

struct ProviderSearchResult { QList<Candidate> candidates; QString error; bool transportFailed;
                              QString cacheVersion; bool cacheableMiss; };
struct ProviderFetchResult  { std::optional<LyricDocument> document; QString error; bool transportFailed; };

class Provider {
public:
    using SearchCallback = std::function<void(ProviderSearchResult)>;
    using FetchCallback = std::function<void(ProviderFetchResult)>;
    virtual ~Provider() = default;
    virtual QString id() const = 0;                          // "netease"
    virtual bool    isConfigured() const = 0;                // 未配置则跳过
    virtual bool    supportsSearch() const;                  // 默认 true；为假则不进解析链
    virtual MatchPolicy matchPolicy() const;                 // AMLL 保留版本后缀
    virtual QString cacheVersion() const;                    // 负缓存失效键
    virtual QString knownCacheVersion() const;               // 已持有的版本，不触发索引刷新
    virtual void search(const TrackQuery &, SearchCallback) = 0;
    virtual void searchPrepared(const TrackQuery &, const QString &cacheVersion,
                                SearchCallback);             // 默认转发给 search()
    virtual void fetch(const QString &trackId, FetchCallback) = 0;
};
```

Resolver 读过 `cacheVersion()` 查负缓存之后调用的是 `searchPrepared()`：本地源借此复用那次读取建好的目录索引，
不重复扫描；异步获取失败后，Resolver 用 `knownCacheVersion()` 判断源是否在获取期间换了版本（决策 58）。

`isConfigured()` 不是多余的：waylyrics 的 QQ音乐 provider 并非直连，而是要用户自行运行一个
`QQMusicApi` 桥接服务（`api_base_url = "http://127.0.0.1:3300"` + cookie 字符串）。所以接口
从第一天就不能假设"provider 都是无状态直连"，每个 provider 需要自己的配置块
（base URL / cookie / timeout）。这些配置块由 `daemon/src/config.cpp` 从 `providers/<id>/…` 读出、
经各 provider 的构造函数传入（如 `providers/netease/timeoutMs`、`providers/local/directory`）；
本项目自己的 QQ音乐源是直连的（决策 68），不需要桥接服务。

---

## 6. 测试清单

**必须有：**

1. **LRC 解析** — JSON 制作信息行、三位毫秒 `[00:29.638]`、一行多时间戳、`[offset:]` 标签
2. **「给定 position 求当前行」的边界** — 第一行之前、最后一行之后、间奏、同时间戳多行；带提前量时的前奏、长短空档与重叠行，以及提前量为 0 时与不提前逐位相同（决策 81）
3. **匹配打分** — 用真实候选（`魔法厨娘` 的三个同名不同版本）验证时长容差选对了
4. **缓存** — 指纹→TrackRef 映射、负缓存 TTL 过期
5. **假 MPRIS 重放真实脏数据** — trackid 恒定、永不发 `Seeked`、标签页标题当歌名、
   B站/网易云在同一服务内互切、Position 跳变。**这是本项目最独特的测试资产**：
   第 1.1 节那些行为三个月后不会记得，只有写进测试才不会在某次重构里悄悄回归
7. **快照契约** — `seq` 单调、rename 后监听不丢、stale 判定
9. **播放器发现**（`tst_mprisdiscovery`）— 在 `dbus-run-session` 起的私有总线上，先建 `MprisManager`、
   **后**注册假播放器，断言它被发现；再断言它离开总线后不会把最后一句歌词留在屏幕上。
   必须是真总线上的集成测试：决策 37 那个洞就长在 D-Bus 接线里，纯函数测试看不见它
10. **播放器生命周期**（`tst_mprisplayer_lifecycle`）— 同样在私有总线上：让 `changed` 的处理链
    在嵌套事件循环里销毁 MprisPlayer，断言 `apply()` 与 `pollPosition()` 发出信号之后不再解引用
    `this`。`apply()` 那条必须用**只改 `PlaybackStatus`** 的 `PropertiesChanged`、且经真总线投递：
    换成 `Metadata` 变更会短路掉那次成员读，剩下的野指针解引用落在 libQt6Core 里，而 ASan 只插桩
    本项目自己的编译单元，测试会在坏代码上照样全绿
11. **AMLL 匹配与 TTML** — 版本正常/单边/冲突三层、别名后缀、平台 ID、历史修订去重；
    行/词时间、空白、行内与关联翻译、多语言优先级、背景声隔离、重叠与非法时间轴
12. **多 provider 编排** — 首选与回退、空/全制作信息歌词继续、按源冷却及版本失效、旧全局
    miss 不抑制新源、强制重搜、缓存先显示、换曲/换源/重复重搜的旧回调隔离
13. **控制与快照** — 私有会话总线验证指纹不符拒绝和偏好落库；快照与前端往返验证首选、
    实际来源、临时回退、翻译、词时间和来源元数据

**其他：** 第 6 项"时间锚点推进（含休眠唤醒后 monotonic 的行为）"通过**可注入时钟**的接口来测
（否则要真的休眠一次）；第 8 项构建期检查见 §2.3 末段（CI 实际运行的检查）。

`providers/tests/fixtures/` 存录制的真实 API 响应，必须包含：空 `yrc`、恒空 `klyric`、
开头的 JSON 制作信息行、同名不同版本的候选列表。

### 6.1 制作人员行启发式：格式与已知边界

**过滤分两条路径，结构优先于形状：**

1. **provider 标记**（权威）。v1 端点的结构化制作人员条目在解析时就被打上
   `LyricLine::credit`，过滤时无条件信任，不做任何形状猜测。
2. **形状启发式**（兜底），用于带时间轴的制作人员行：先把冒号周围的留白折叠
   （`\s*([：:])\s*` → `\1`），再套 `^[^\s：:]{1,12}[：:]\s*.+$`。自歌词开头连续扫描，
   **遇到第一个不命中的行即停止**，并以 30 秒为前奏区上限。

**会被过滤的格式：**
- 带时间轴的制作人员行：`编曲/伴奏混音：闹闹丶`、`PV/封面设计：Ansa`、`歌姬：洛天依`
- 老端点返回的 `作词 : 爆音常安`（**折叠留白后**才命中）
- 结构化条目：不论文本形状一律过滤（如 `Mix&Mastering by Foo Bar`）

> ⚠️ **形态对不上时，后果是一行都不过滤。** 同一条制作人员，v1 端点写成全角冒号、无留白，老端点写成
> `作词 : 爆音常安`——冒号前有空格，不折叠留白就会被 `[^\s：:]` 的头部拒绝。再叠上"遇第一个不命中即停止"，
> **一行格式不符 = 整首一条都不过滤**，桌面上会挂出整份制作人员名单。改动这段过滤时守住两条：
> - **fixture 必须来自实现真正调用的那个端点。** 只用 v1 形状的 fixture 时，测试全绿也看不出
>   老端点的响应整首漏过滤；`providers/tests/fixtures/netease-lyric-old-endpoint.json`
>   保留老端点的真实响应作为回归防线。
> - **"遇第一个不命中即停止"让窄失配变成灾难性失败。** 这是启发式本身的脆弱点：
>   它不会少过滤一行，而是一行都不过滤。若将来再遇到新的制作人员形态，优先加结构化信号
>   （路径 1），而不是继续放宽正则。

**已知漏判**（不会被过滤，会显示在桌面上）：
- 冒号前超过 12 个字符，例如 `Mix&Mastering: Foo Bar`
- 冒号前含空格且**没有** provider 标记，例如老端点未来若返回 `Vocal 调整：某某`
  （折叠只处理冒号紧邻的留白，不处理头部内部的空格）

这两种写法在同人音乐里可能出现，但本机曲库尚未抓到实例。收到实例后优先走路径 1；
放宽正则头部会同时提高误判真歌词的概率。

**已知误判风险**：形如 `我说：你听` 的真歌词会命中路径 2。风险由"仅扫描前奏区 + 遇第一个
不命中即停止"约束——只有当这类句子恰好出现在**第一句真歌词之前**时才会被吞掉。接受此风险；
替代方案（关键词白名单）的失效模式更糟：它会在歌曲中段任意位置吞掉歌词，且无声。

## 7. 打包与发布

- **正式渠道是 AUR 与 Debian 13 `.deb`**：AUR 有 `plasma-lyrics`（本地编译发布版源码）、`plasma-lyrics-bin`
  （预编译）与 `plasma-lyrics-git`（编译 git HEAD）三个包：`-git` 的 PKGBUILD 在 `packaging/aur` 手工维护，
  另两个由同目录的 `generate.sh` 生成；`.deb` 由 CPack 生成，
  与预编译包一起随 GitHub Release 发布（流程见 `docs/RELEASE.md`）。
- **默认启用 user service**：装
  `/usr/lib/systemd/user-preset/90-plasma-lyricsd.preset`，内容 `enable plasma-lyricsd.service`
  （Arch 打包不允许在 `.install` 里直接 `systemctl enable`，preset 是官方认可做法）。
  ⚠️ preset 只对新用户或执行 `preset-all` 时生效，**不追溯已有用户**——所以 plasmoid 里
  "服务没跑"的引导界面仍然必须做。
- **不上 KDE Store**：Store 分发纯 plasmoid 包（zip 解到 `~/.local/share/plasma/plasmoids/`），
  而本部件依赖装在 `/usr` 的系统级 QML 模块 + 一个 user service，从 Store 装上去会直接报
  `module is not installed`。这是分发模型的错配，硬上只会收到"装了没反应"的差评。
- **i18n 从第一天做**：所有字符串走 `i18n()`，`frontend/plasmoid/translations/` + build 脚本。

### 7.1 首次使用会遇到的事

本设计的目标是**替代** waylyrics（#1），而现有的缓存要靠 `tools/import-waylyrics/`
（默认构建，安装为 `/usr/bin/plasma-lyrics-import-waylyrics`）一次性导入。导入之前，第一次使用是
**冷缓存对着一个非官方、会限流的接口**：每首新歌都要现搜现抓，偶发失败会比稳定期明显得多。
这不是设计缺陷，但足以让第一次试用感觉"这东西不好使"。所以先跑一次导入，
或至少在第一次运行时不要同时评判匹配质量。

---

## 8. 明确不做 / 做不到

| 项 | 原因 |
|---|---|
| 毛玻璃底板（部件自绘） | **做不到**。KWin `shouldBlur()` 里 `if (w->isDesktop()) return false;`；桌面部件与壁纸共享最底层窗口。主题带 `blurred-*` 元素时 shell 自己在 QML 里画毛玻璃，这依赖容器内部结构，applet 内部无法复制（1.3），所以部件静止时把 `ksvg` 底板交给 shell 画（决策 40） |
| 播放控制 | 范围外（决策 6）。本机已有 4 个音乐 plasmoid 在做 |
| KDE Store 上架 | 分发模型与架构不兼容（见第 7 节） |
| 运行时 provider 插件（.so） | 过度设计。稳定 ABI、版本协商、加载失败处理的代价换不到收益；接口定好了将来要改也不必推翻 |
| 读 waylyrics 的运行时缓存 | 耦合他人私有格式且要求 waylyrics 常驻；只做一次性导入 |
| 设置里的"最近匹配记录"面板 | 实现要两天、半年用两次。`--explain` 子命令覆盖同一需求且离线可重复 |
| 日志文件的轮转 | 有意不做。日志文件以 append 打开，**没有大小上限、不会自动轮转**——它是为"排查一次问题"准备的开关（默认关闭），不是常开设施。日常诊断走 journal，那边由 systemd 负责限额与轮转。若哪天需要长期开着，再补一个按大小截断的处理，而不是现在预先造 |
| `LyricLine.qml` 的 `marqueeWanted` 里 `Kirigami.Units.longDuration > 0` 从句无测试覆盖 | 不修。`Kirigami.Units` 在 QML 测试套件里是不可变更的全局，恒为非零，这条从句永远不是任何断言通过或失败的原因；要补它需要让整个测试套件在 animation-factor 为 0 的 `XDG_CONFIG_HOME` 下再跑一遍，等于新增一条常驻的第二遍全量运行，为一个从句不值得。`marqueeWanted` 上方的代码注释写明了未覆盖、原因与补法。解除条件是接受这个双跑代价 |
| 逐字字形可读性无自动化证据 | 测试只能证明字符串到达与布局几何（宽度、位置、颜色属性值），证明不了"看起来对"。已目视检查过渲染图，**截图不入库**——本仓库没有图像比对 CI，入库的截图会随渲染栈（字体、Qt 版本、GPU 驱动）变化静默过时，钉住一张会过时的截图不比没有更可靠 |
| `splitTrailingGloss` 收紧 | 可辩护的子集只有 `Reprise` 与 `翻自`，不含 `feat.`/`ft.`，因为剥它们通常是对的；整批收紧大概率净退步。**主要阻碍**：该谓词同时驱动 `searchKeywords` 构造发给 provider 的查询串，收紧会改变**召回本身**，而这对差分回放在构造上不可见——回放只能对着已录制的固定候选池重放，看不到新查询串会召回什么。**解除条件**：差分回放能覆盖召回变化（详见决策 70 的记录） |
