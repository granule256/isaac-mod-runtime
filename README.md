# isaac-mod-runtime

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/P8P729Q77R)

[简体中文](#中文) | [English](#english)

<a id="中文"></a>

面向 NX 版《以撒的结合：忏悔》的 PC Lua 模组兼容层，提供模组菜单、游戏 API、回调、资源加载与配置持久化，尽可能保留原模组的调用方式和行为。

当前正式版为 **v2.1.2**，目标游戏版本为 **1.7.9b** 的指定构建。兼容层免费，核心源码已开源，赞赏自愿且不影响使用。为防止倒卖，公告部分的代码未开源。

## 功能

- 适配 `Isaac`、`Game`、`Level`、`Room`、实体、道具配置、输入和音频等接口。
- 支持精灵、字体、图层、自定义着色器适配及多语言标题说明。
- 提供模组自动发现、游戏内开关和配置持久化。
- 完整安装包包含核心、配套资源及兼容层自身全部补丁，无需单独安装补丁。

| 补丁目录（`atmosphere/nro_patches/` 下） | 用途 |
| --- | --- |
| `isaac-repentance-lifecycle-relay/` | 运行时生命周期转接 |
| `isaac-repentance-static-callbacks/` | 原生回调挂接 |
| `isaac-repentance-native-heap-budget/` | 与核心配套的内存预算 |
| `isaac-repentance-loop-time-carry/` | 修复卡顿补偿后的持续逻辑超速 |

时序修复不代表所有场景的绘制帧率提升。作者模组的覆盖补丁归对应模组。

## 下载与安装

下载中文包 [isaac-runtime-v2.1.2-zh-CN.zip](https://github.com/granule256/isaac-mod-runtime/releases/download/v2.1.2/isaac-runtime-v2.1.2-zh-CN.zip) 或英文包 [isaac-runtime-v2.1.2-en.zip](https://github.com/granule256/isaac-mod-runtime/releases/download/v2.1.2/isaac-runtime-v2.1.2-en.zip)。每个包内仅附对应语言的 `INSTALL.txt`，不包含游戏、Atmosphère 或第三方模组。版本更新记录见 [Releases](https://github.com/granule256/isaac-mod-runtime/releases)。

1. 准备已配置大气层的设备和受支持的游戏构建，备份存档并完全关闭游戏。
2. 解压安装包，将整个 `atmosphere/` 文件夹复制到 SD 卡根目录，合并目录并覆盖同名文件。核心、资源和补丁一起安装，避免混用版本。
3. 启动游戏，确认兼容层说明显示 `v2.1.2`。
4. 将模组的完整文件夹或单个模组的 ZIP 直接放入以下目录：

   ```text
   SD:/atmosphere/contents/010021C000B6A000/romfs/isaac_mods/mods/
   ```

   两种格式可混用。ZIP 需为未加密的存储或 Deflate 格式，每包只放一个模组。同名模组文件夹优先，更新 ZIP 时请先移走旧的同名文件夹。

   安装或更换模组前先完全关闭游戏，再重新启动并通过游戏内模组菜单管理开关。

包内 `atmosphere/contents/010021C000B6A000/exefs/isaac_runtime_sha256.md` 记录核心 `subsdk9` 的版本、构建号、大小与 SHA-256，可用于核对安装文件。

## 游戏内说明

在标题画面右上角的「兼容层设置」中，可分别切换三重缓冲和自动补帧。首次使用时三重缓冲默认开启，自动补帧默认关闭。更改后完全退出并重启游戏。自动补帧为实验性功能，不提高游戏逻辑帧率。

左右方向、摇杆或 L/R 翻页。首次启动或版本更新后，读完全部页面，再长按 B 关闭；同版本后续启动默认收起。在标题画面右下角选择“兼容层说明”并按 A 可重新打开，手动打开后可在任意页点按 B 关闭。

## 兼容性与已知问题

已有部分功能验证记录的模组包括 EID、Mod Config Menu、MinimapAPI、StageAPI、GoodTrip、Planetarium Chance、MusicModCallback、TimeMachine 和 Watch out, laser!，不代表其全部功能、版本或组合均已通过。

- 部分 API 行为、回调时机、自定义角色和多模组组合仍需进一步验证。
- 重负载场景可能出现长帧，不保证所有场景稳定满帧。

加载成功或零报错不代表模组完整兼容。反馈问题时请提供发行版本、模组版本、触发步骤、预期与实际行为，以及清除私人信息后的日志。

## 源码与构建

| 路径 | 内容 |
| --- | --- |
| [`runtime/`](runtime/) | 运行时实现与相关测试 |
| [`runtime/game_patches/`](runtime/game_patches/) | 兼容层补丁生成与校验 |
| [`tools/`](tools/) | 构建、打包和验证工具 |
| [`tests/`](tests/) | 工具及跨模块测试 |

从当前源码构建的运行时支持直接读写 SD 卡；须一并安装生成的 `main.npdm`，以提供 SD 权限。显示设置保存在 `SD:/switch/isaac-runtime/display.txt`，MCM 等模组配置写入 `SD:/switch/isaac-runtime/users/<账号标识>/`，保留存档槽隔离；首次读取时迁移缺少的旧配置，原存档文件保留。

模组和可选的 `manifest.json` 清单只从游戏的 `romfs/isaac_mods/` 目录读取。若此前将 `isaac_mods` 放在 SD 卡根目录，请在游戏关闭时将其内容合并到该目录。

构建需要 Python、Docker、相应 C++ 交叉工具链及自行准备的受支持游戏原件输入。参数与构建目标见 [`runtime/Makefile`](runtime/Makefile)。完整运行时还需要与源码和公告资源匹配的 `NOTICE_GUARD_ARCHIVE`；该模块的内部实现未包含在本仓库中。Lua 宿主集成测试需要匹配宿主平台的 `NOTICE_GUARD_HOST_ARCHIVE`。

此仓库包含联机客户端，不包含联机服务端或预配置的服务地址。仅使用公开源码构建时，不能直接连接项目的联机服务。

## 许可与致谢

本仓库公开源码按 [GPL-2.0](LICENSE) 发布。原创部分版权署名为 **Copyright (C) 2026 granule256**；第三方文件保留原始版权和许可证。

本项目使用或参考了 [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere)、libnx（ISC）、[exlaunch](https://github.com/shadowninja108/exlaunch) 和 [Lua 5.3.3](https://www.lua.org/)。各组件的许可范围以其源码声明为准。

本项目为非官方社区项目，与游戏开发商、发行商及模组作者无隶属关系。

## 联系

QQ群：**1124953430** · [Discord](https://discord.gg/JMQc2jMsve)。也可通过 ToMod 的以撒页面及 GBAtemp 发布帖获取下载信息。

---

<a id="english"></a>

# isaac-mod-runtime — English

[简体中文](#中文) | [English](#english)

A community runtime for running PC Lua mods in **The Binding of Isaac: Repentance on NX**. It provides a mod menu, game APIs, callbacks, resource loading and configuration persistence while aiming to preserve original mod calls and behavior.

The current stable version is **v2.1.2**, targeting the supported **1.7.9b** game build. The layer is free and its core source is public; donations are optional and do not affect access. To prevent resale, the notice-related code is not open source.

## Features

- Adaptations for `Isaac`, `Game`, `Level`, `Room`, entities, item configuration, input and audio.
- Support for sprites, fonts, layers, custom shader adaptations and multilingual title notices.
- Automatic mod discovery, in-game mod toggles and configuration persistence.
- One complete installation containing the core, supporting resources and all compatibility-layer patches.

| Patch directory under `atmosphere/nro_patches/` | Purpose |
| --- | --- |
| `isaac-repentance-lifecycle-relay/` | Runtime lifecycle relay |
| `isaac-repentance-static-callbacks/` | Native callback hooks |
| `isaac-repentance-native-heap-budget/` | Memory budget paired with the core |
| `isaac-repentance-loop-time-carry/` | Fix sustained simulation speedup after catch-up updates |

The timing fix does not imply a general rendering frame-rate improvement. Patches to third-party mods belong to those mods.

## Download and install

Download the [Chinese package](https://github.com/granule256/isaac-mod-runtime/releases/download/v2.1.2/isaac-runtime-v2.1.2-zh-CN.zip) or the [English package](https://github.com/granule256/isaac-mod-runtime/releases/download/v2.1.2/isaac-runtime-v2.1.2-en.zip). Each package includes only the matching `INSTALL.txt`; the game, Atmosphère and third-party mods are not bundled. See [Releases](https://github.com/granule256/isaac-mod-runtime/releases) for version changes.

1. Use an NX device configured for Atmosphère and the supported game build. Back up your saves and fully close the game.
2. Extract the package and copy its entire `atmosphere/` folder to the SD card root. Merge folders and overwrite matching files. Install the core, resources and patches together and avoid mixing versions.
3. Launch the game and check that the runtime notice displays `v2.1.2`.
4. Place each complete mod folder or single-mod ZIP directly in the following directory:

   ```text
   SD:/atmosphere/contents/010021C000B6A000/romfs/isaac_mods/mods/
   ```

   Folders and ZIPs can coexist. Use one mod per unencrypted ZIP with stored or Deflate entries. A folder with the same mod name takes priority, so move the old folder out before switching to a ZIP.

   Fully close the game before installing or changing mods, then restart it and manage mod toggles from the in-game menu.

The package includes `atmosphere/contents/010021C000B6A000/exefs/isaac_runtime_sha256.md`, recording the version, build, size and SHA-256 of `subsdk9` for file verification.

## In-game notice

Open Runtime Settings at the top right of the title screen to toggle triple buffering and frame generation independently. Triple buffering defaults to on and frame generation to off. Fully close and restart the game after changing either setting. Frame generation is experimental and does not increase the game logic rate.

Use left/right, the stick or L/R to turn pages. On first launch or after an update, read every page and hold B to close it. Later launches of the same version leave it closed by default. Select the notice entry at the bottom right of the title screen and press A to reopen it; when opened manually, press B on any page to close it.

## Compatibility and known issues

Partial validation records exist for EID, Mod Config Menu, MinimapAPI, StageAPI, GoodTrip, Planetarium Chance, MusicModCallback, TimeMachine and Watch out, laser! These records do not certify every feature, version or combination.

- Some API behavior, callback timing, custom characters and mod combinations need further testing.
- Heavy workloads may produce long frames; stable full frame rate is not guaranteed in every scene.

Successful loading or zero logged errors does not prove full compatibility. For bug reports, include the release version, mod version, reproduction steps, expected and actual behavior, and logs with private information removed.

## Source and building

| Path | Contents |
| --- | --- |
| [`runtime/`](runtime/) | Runtime implementation and related tests |
| [`runtime/game_patches/`](runtime/game_patches/) | Runtime patch generation and verification |
| [`tools/`](tools/) | Build, packaging and verification tools |
| [`tests/`](tests/) | Tool and cross-module tests |

Runtime builds from the current source support direct SD access. Install the generated `main.npdm` alongside the core to grant SD permission. Display settings are saved in `SD:/switch/isaac-runtime/display.txt`. Mod settings, including MCM, are stored under `SD:/switch/isaac-runtime/users/<account-id>/`, preserving save-slot isolation. Missing configuration is migrated on first read; original save files are retained.

Mods and the optional `manifest.json` are read only from the game's `romfs/isaac_mods/` directory. If you previously kept `isaac_mods` at the SD card root, close the game and merge its contents into that directory.

Building requires Python, Docker, the C++ cross toolchain and your own supported original game inputs. See [`runtime/Makefile`](runtime/Makefile) for arguments and targets. A complete runtime build also requires a `NOTICE_GUARD_ARCHIVE` matching the source and notice resources; its internal implementation is not included in this repository. Host Lua integration tests require a matching `NOTICE_GUARD_HOST_ARCHIVE` for the host platform.

### Performance capture

With the game running and an existing NXC host connection, use the ELF paired with the installed runtime:

```sh
python3 tools/runtime_perf_capture.py --elf runtime.elf --seconds 8 --output sample.json
```

If NXC is not on Python's module path, pass `--nxc-package` with its zipapp or package directory. The tool verifies the runtime before requesting game-thread snapshots; it does not change clocks or mod settings. The default reports totals and GC counters without per-callback attribution overhead. Add `--callback-details` for callback owners, rates, coverage and overflow; this enables a bounded profiling window and restores the default afterward, with automatic expiry if the tool exits unexpectedly. Its instrumented FPS is not an uninstrumented benchmark. Nested timings are inclusive, not additive CPU usage. Full API-handler timings require a build with `PERF_API_WRAPPER=1`; production defaults retain only explicitly instrumented subpaths. Presentation FPS is included when the SaltyNX counter is available.

This repository includes the online client, but not the server or its configured endpoints. Builds from the public source alone cannot connect to the project’s online services out of the box.

## License and credits

The source code published in this repository is licensed under [GPL-2.0](LICENSE). Original code is **Copyright (C) 2026 granule256**. Third-party files retain their own copyrights and licenses.

The project uses or references [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere), libnx (ISC), [exlaunch](https://github.com/shadowninja108/exlaunch) and [Lua 5.3.3](https://www.lua.org/). Each component's source notices define its license scope.

This is an unofficial community project, unaffiliated with the game developers, publishers or mod authors.

## Contact

QQ group: **1124953430** · [Discord](https://discord.gg/JMQc2jMsve). Downloads are also available through the Isaac page on ToMod and the GBAtemp release thread.
