# Web Games — 网页小游戏合集

一组可直接用浏览器打开的单文件 HTML 小游戏与实用工具，另附一个可执行的「小游戏合集.exe」。

## 最新版下载（按编程语言分类）

下表为本仓库各产品的最新版下载直链。每个发布页都保留了历史版本，点击「发布页」可下载旧版。

### C++（内嵌 MiniBlink 内核）

| 工具 | 最新版 | 下载 | 发布页 |
|---|---|---|---|
| 小游戏合集 v1.0.0 | v1.0.0 | [minigame_suite_v1.0.0.exe](https://github.com/xuanhhx/web-games/releases/download/v1.0.0/minigame_suite_v1.0.0.exe) | [releases](https://github.com/xuanhhx/web-games/releases) |
| 网页小游戏合集（离线网页版） | html-v1.0.0 | [minigame_html_v1.0.0.zip](https://github.com/xuanhhx/web-games/releases/download/html-v1.0.0/minigame_html_v1.0.0.zip) | [releases](https://github.com/xuanhhx/web-games/releases) |

> 全仓库、全语言的最新版汇总见 [weo 仓库 README](https://github.com/xuanhhx/weo#最新版下载按编程语言分类)。

## 游戏列表（29 项）

| 文件 | 名称 | 分类 |
|---|---|---|
| `game/games/2048.html` | 2048 | 益智 |
| `game/games/五子琪.html` | 五子棋 | 棋类 |
| `game/games/亲戚称呼大挑战.html` | 亲戚称呼大挑战 | 知识 |
| `game/games/俄罗斯方块.html` | 俄罗斯方块 | 经典 |
| `game/games/切水果大作战.html` | 切水果大作战 | 动作 |
| `game/games/吃金币大冒险.html` | 吃金币大冒险 | 冒险 |
| `game/games/吃金币大冒险优化版.html` | 吃金币大冒险（优化版） | 冒险 |
| `game/games/吃金币大冒险改版.html` | 吃金币大冒险（改版） | 冒险 |
| `game/games/堆木头.html` | 堆木头 | 休闲 |
| `game/games/恐龙快跑.html` | 恐龙快跑 | 动作 |
| `game/games/扫雷.html` | 扫雷 | 益智 |
| `game/games/找小鸡大作战.html` | 找小鸡大作战 | 休闲 |
| `game/games/抛硬币.html` | 抛硬币 | 休闲 |
| `game/games/接水果.html` | 接水果 | 动作 |
| `game/games/推箱子.html` | 推箱子 | 益智 |
| `game/games/摇色子.html` | 摇色子 | 休闲 |
| `game/games/数字英文拼写挑战.html` | 数字英文拼写挑战 | 知识 |
| `game/games/星际战机.html` | 星际战机 | 射击 |
| `game/games/每日运势.html` | 每日运势 | 趣味 |
| `game/games/猜数字游戏.html` | 猜数字游戏 | 益智 |
| `game/games/疯狂的鸽子小游戏.html` | 疯狂的鸽子 | 休闲 |
| `game/games/石头剪刀布.html` | 石头剪刀布 | 休闲 |
| `game/games/祝福语大挑战.html` | 祝福语大挑战 | 知识 |
| `game/games/繁体字辨别小游戏.html` | 繁体字辨别 | 知识 |
| `game/games/贪吃蛇小游戏.html` | 贪吃蛇 | 经典 |
| `game/games/跳房子游戏.html` | 跳房子 | 休闲 |
| `game/games/迷宫大冒险.html` | 迷宫大冒险 | 益智 |
| `game/games/生辰钟.html` | 生辰钟 | 工具 |
| `game/games/闹钟.html` | 闹钟 | 工具 |

## 使用方式

- **网页版**：双击 `game/index.html` 打开游戏合集主页，搜索框可按名称/分类筛选；
  点击卡片进入游戏，右上角「← 返回菜单」可返回主页（游戏内按 ESC 亦可）。
- **桌面版（推荐）**：双击 `小游戏合集/小游戏合集.exe` 运行。
  - 内置 **MiniBlink(Blink) 渲染内核**（`mb132_x64.dll`）与全部网页资源，**单文件约 68 MB**，
    **不依赖系统浏览器 / Edge / WebView2**，也**不需要任何运行环境**（无 Python、无 Node、无 VC++ Redistributable）。
    若程序目录旁另放 `mb132_x64.dll`，会优先复用它。
  - 原生 Win32 窗口 + 原生菜单（返回游戏列表 / 导入网页文件 / 导入网页文件夹 / 重新加载 / 全屏 / 关于），
    `Ctrl+Home` 返回主页，`Ctrl+O` 导入网页文件，`F11` 全屏。
  - 支持导入本地 **HTML 文件**（含中文路径）或**网页文件夹**（自动运行 `index.html`，并复制同目录资源）；
    也可直接把文件或文件夹拖入窗口。导入内容保存在 `%LOCALAPPDATA%\MiniGameSuite\imported`，不会修改内置游戏。
  - 支持 Windows 10 / Windows 11（x64），已嵌入 supportedOS 与 Per-Monitor V2 DPI 感知清单。

## 目录结构

```
game/
├── index.html          游戏合集主页（搜索 + 宫格卡片）
├── games/              29 个单文件游戏/工具
├── assets/
│   ├── fonts/          7 个字体文件（已按实际用字子集化并合并）
│   ├── noto-zcool.css  Noto Serif SC / ZCOOL KuaiLe 字体定义
│   ├── press-start-2p.css
│   ├── fontawesome.min.css  FA 基础样式（精简）
│   ├── fa-subset.js    FA 图标子集（22 个，内联 SVG）
│   └── confetti.min.js 彩带特效
└── 小游戏合集/         桌面版（原生 C++ Win32 + 内嵌 MiniBlink 内核，68 MB）
    ├── 小游戏合集.exe      单文件主程序（约 68 MB，内嵌内核与全部网页资源）
    └── mb132_x64.dll       MiniBlink 渲染内核副本（可选，存在时优先复用）
```

## 离线与体积优化

全部资源均为本地引用，**运行期间不发起任何网络请求**，断网可正常游玩。

相对原始 asar 资源（8.9 MB）已优化至 **1.2 MB**：

| 项目 | 优化前 | 优化后 | 手段 |
|---|---|---|---|
| 字体 | 16 MB / 199 文件 | 776 KB / 7 文件 | fontTools 按实际用字子集化 + 分片合并为单文件 |
| Font Awesome | 1.5 MB JS + 56 KB CSS | 14 KB JS + 2.5 KB CSS | 提取实际使用的 22 个图标，改为内联 SVG |
| Tailwind | 398 KB 运行时 | 40 KB（内联进 9 个页面） | Tailwind v4 CLI 扫描生成静态 CSS |
| 其他 | — | 精简 | confetti 保留，删除冗余规则 |

> 字体子集化基于当前页面实际使用的 1397 个字符。若后续新增大量新汉字，
> 可能需要重新执行子集化或补回完整字体文件。
