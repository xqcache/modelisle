# ModelIsle 终端手册

命令为 `modelisle`。后台程序为 `modelisled`。CLI 支持无桌面构建，无需 QML。目标平台为 Ubuntu x64、Windows x64 和 Apple Silicon macOS。

## 从源码构建

需要 CMake 3.24+、C++20、Qt 6 的 Core、Network、Concurrent、Sql 和 SQLite 插件。构建后台生图功能需要 Qt Gui 的图像编解码器，识别 PDF 还需要 Qt PDF 和 JPEG 插件。两项均可在无显示器环境使用。缺少这些模块时仍可识别 PNG 和 JPEG。测试及工具安装器使用 Python 3。保持 Qt 工具链和库路径与本机一致。可向 CMake 传入 `-DCMAKE_PREFIX_PATH=...`。

```sh
cmake -S . -B build-cli -DSTUDIO_BUILD_GUI=OFF -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-cli --config Release --parallel
ctest --test-dir build-cli -C Release --output-on-failure
cmake --install build-cli --config Release --prefix ./stage
./stage/bin/modelisle --help
```

Windows 使用同目录的 `modelisle.exe`。上述安装复用当前 Qt 运行环境。部署到另一台机器还需 Qt 动态库和插件。不要单独移动客户端，后台程序按同目录查找。

macOS 桌面包内的命令在 `/Applications/ModelIsle.app/Contents/Helpers/modelisle`。Windows 桌面便携版使用 `bin\modelisle.exe`。旧脚本请把 `llms` 或 `llm-studio` 替换为 `modelisle`，把 `llmsd` 替换为 `modelisled`。原有工作空间和后台通信地址保持不变。

`modelisle list` 的 `author` 列显示模型仓库的作者或组织 ID。缺少来源时展示 `-`，JSON 中返回空字符串。`id` 仍是本地模型 ID。

`modelisle list` 的 `size` 列按 KiB、MiB、GiB 等单位显示主权重大小，不含视觉投影和草稿模型。旧登记缺少总大小时，按权重分片汇总。大小无法确定时显示 `-`。`modelisle list --json` 保留整数 `bytes`，便于脚本计算。

## 查看帮助

`modelisle --help` 按用途列出命令。用 `modelisle run -h` 或 `modelisle engine install --help` 查看具体选项，也可以写成 `modelisle help engine install`。直接输入命令组（如 `modelisle gateway`）也会显示完整帮助。缺少必填参数时返回退出码 2 并显示对应命令的帮助，JSON 错误对象包含 `help` 字段。帮助支持中文和英文，无需启动后台服务。

## 交互式终端面板

运行 `modelisle tui` 打开终端，默认进入本地模型。用方向键或 J/K 选择条目，按 Tab 或数字键切换页面。推荐 120 列、30 行。总览在 98 列、40 行时，左侧上下显示生成速度和整机功率，右侧显示设备资源和运行任务，底部列出本机服务。按 `T` 切换两张图的时间范围。今日用电和输出来自本地统计，缺失的读数以 `—` 表示。96 列起并排显示列表与详情，窄屏改为上下排列。最小可用尺寸为 48 列、12 行，小窗口只显示主要信息。

[运行总览](../screenshots/tui/overview.png) · [本地模型](../screenshots/tui/models.png) · [发现与量化](../screenshots/tui/variants.png) · [下载队列](../screenshots/tui/downloads.png) · [80 列总览](../screenshots/tui/narrow.png)

截图由 macOS 上 ModelIsle 0.3.0 的实际终端输出渲染，模型、仓库、任务和推理数据为模拟示例。

使用 SSH 时可以先登录再运行，或直接执行 `ssh -t HOST modelisle tui`。使用 UTF-8 终端和等宽字体。面板按变化的行刷新，支持真彩色、256 色和基础 ANSI 色。设置 `NO_COLOR=1` 可关闭配色。终端不支持框线时，在设置页切换为 ASCII 边框。

| 页面 | 操作 |
| --- | --- |
| 0 总览 | 查看生成速度、整机功率、设备资源和服务。单个服务按 X 停止，多个服务按 X 进入实例页选择。按 T 切换 1 分钟、5 分钟和 1 小时窗口。曲线从打开面板开始采样，缺少读数时留空 |
| 1 模型 | 查看语言模型、别名、量化、体积和建议内存预算。未运行时按 E 选引擎，S 核对后启动。已启动时按 X 停止，Enter 或 S 定位运行实例。停止前按 Enter 确认或 Esc 取消 |
| 2 实例 | 查看端口、上下文、进程常驻内存与速度。C 对话，L 查看日志，F 筛选日志，X 停止实例 |
| 3 下载 | 查看进度、速度、路由和剩余时间。P 暂停或继续，X 取消 |
| 4 生图 | 查看队列和当前后台最近完成的任务、分辨率及耗时。P 将等待任务排到下一张，X 取消 |
| 5 发现 | 按 / 输入关键词，回车搜索。I 切换语言模型与图片生成。选中仓库后回车查看版本，A 选择推荐项，V 循环切换，D 核对下载计划。语言版本用 P 轮换视觉投影，生图版本用 C 在主模型和组件间切换。长清单用 PgUp / PgDn 浏览 |
| 6 工具 | U 检查当前平台的工具。回车查看或确认安装、更新，B 回退。外部管理的工具不会被替换 |
| 7 会话 | 预览最近的本地会话。回车在匹配的就绪实例上继续文字对话。X 删除选中会话，Z 清空整个工作区内的会话，包含列表外的历史。两者都需要确认 |
| 8 设置 | 回车修改选项。模型路由沿用工作区配置，面板的工具路由、主题、边框和刷新间隔保存在 `config/tui.json`。工作目录只读，可在启动前设置 `MODELISLE_HOME` |

在下载确认框里按 `P` 可为本次任务指定 `system`、`direct`、`http://主机:端口` 或 `socks5://主机:端口`。按 `Enter` 保存到待确认的计划，再按 `Enter` 才提交。按 `Esc` 可退回。地址不能包含凭据。单独选择文本编码器或 VAE 时，只下载所选组件。

默认每 2 秒刷新，也可选择 5 秒或手动刷新。浏览本地模型不会启动后台。查看图片版本、检查工具等操作可能启动后台并获取元数据，只有确认下载后才传输权重。图片功能需要带图像支持的后台。图片下载支持单文件权重和自动匹配的完整目录，复杂分片或未知依赖请在桌面端核对。不同类型的安装操作可能需要等待工作区写锁释放。

更改运行状态时，先核对操作和 ID。在确认框中按 `Enter` 确认，按 `Esc` 取消。进入对话后沿用本地对话历史，输入 `/clear` 重置上下文或 `/exit` 回到面板。查看日志时按 Esc 返回。

启动时，如果权重合计超过建议预算，面板会显示权重、预算和物理内存（GiB），再询问一次。按 `Enter` 继续，按 `Esc` 取消。请给系统、上下文缓存和其他程序留出空间。权重合计超过物理内存时无法强制启动。

按 R 立即刷新，按 ? 查看按键说明。在面板中按 Q 或 Ctrl+C 退出，已启动的后台实例和任务继续运行。

以下命令只输出一次快照。标准输入或输出被重定向时也自动使用快照模式，不会等待按键。

```sh
modelisle tui --once
modelisle tui --table
modelisle tui --json
```

## 输出格式

列表默认按列对齐，长名称在窄终端中续行。`--table` 显示带边框的表格，单条记录按字段和值分列。`--json` 输出供脚本读取的 JSON。两个选项互斥，均可放在命令前或命令后。

```sh
modelisle search demo
modelisle search demo --table
modelisle search demo --json
```

`run` 默认逐字输出，使用 `--table` 或 `--json` 时会等本次回答完成后一起输出。

单次 `run --json` 成功时包含 `complete: true` 和 `finishReason: "stop"`。输出达到限制、服务报错或连接提前结束时退出码非零，错误对象包含 `complete: false`、`finishReason` 和已经收到的 `partial`。失败回复不写入会话历史。

## 已接入的命令

| 用途 | 命令 |
| --- | --- |
| 检查工作目录和内存 | `version`、`doctor`、`doctor --fix`（创建缺少的目录） |
| 配置 | `config list`、`config get KEY`、`config set models.proxy true或false`、`config set language zh-CN`（也支持 en-US 和 auto） |
| 模型更新 | `check MODEL`、`check --all`、`check MODEL --draft`、`update MODEL [--draft] [--dry-run] [--yes]` |
| 本地模型 | `list`、`inspect MODEL`、`rm MODEL [--dry-run] [--yes]` |
| 模型别名 | `alias set ID NAME`、`alias reset ID` |
| 发现与选择 | `search TEXT [--author NAME] [--size 4B]`、`versions REPO`、`match REPO [--quant Q] [--id ID]` |
| 下载 | `pull REPO [--quant Q] [--id ID [--projector FILE]] [--direct或--proxy] [--dry-run或--yes] [-d]` |
| 任务 | `downloads`、`download status ID`（另有 pause、resume、retry、cancel） |
| 工具 | `engine list`、`engine check ID`、`engine check --all`、`engine install ID`、`engine update ID`、`engine rollback ID` |
| 对话 | `run MODEL [PROMPT] [--ctx 4K] [--offline] [--temporary]`、`chat list`、`chat show ID`、`chat rm ID`、`chat clear` |
| 实例 | `serve MODEL [-d] [--port PORT] [--ctx 4K]`、`ps`、`logs ID`、`stop ID`、`stop --all` |
| 后台进程 | `daemon start`、`daemon status`、`daemon restart`、`daemon stop` |
| 本机推理入口 | `gateway start [--port 11435]`、`gateway status`、`gateway stop` |

REPO 表示作者/仓库。MODEL 优先使用本地模型 ID，也可输入唯一别名、仓库或 GGUF 文件路径。使用 `run MODEL --dry-run` 可先查看模型文件、上下文与是否需要安装引擎，不启动服务或下载权重。首次 `run` 可通过关键词检索并在确认后部署，支持 `--quant`、`--direct`、`--proxy`、`--yes`。离线运行请用 `run --offline`，缺少模型或引擎时直接返回。元数据命令可用 `--offline` 只读缓存。工具安装、更新和回退在自动化时需要明确传入 `--yes`。建议先运行 `engine check` 和 `pull --dry-run` 查看来源、文件和路由。

交互模式支持 `/clear` 和 `/exit`。完成的问答写入当前工作目录的 `data/studio.db`。使用 `--temporary` 关闭保存。单次提问、管道与 JSON 输出不记入聊天历史。历史列表展示最近 100 条会话。所有命令可加 `--json`。工作空间与单次代理见[配置](configuration.md)。详见[退出码](design.md)和[示例](examples.md)。

用 `modelisle versions REPO --json` 查看具体版本、精确 ID 和 `projectors` 候选路径。量化名相同时用 `--id` 区分。同一仓库中无法判定视觉投影归属时会返回 `confirmProjector`，此时可以用 `modelisle pull REPO --id ID --projector FILE --dry-run` 核对所选文件。`FILE` 必须是该版本列出的仓库内相对路径。

## 管理和更新本地模型

模型操作直接使用顶层命令，推理工具由 `engine` 管理。

```sh
modelisle list --table
modelisle inspect ID
modelisle verify ID --table
modelisle verify ID --engine llama --sha256
modelisle repair ID --direct --dry-run
modelisle repair ID --file FILE --from /path/to/copy --dry-run
modelisle update ID --file FILE --direct --dry-run
modelisle check ID --direct
modelisle update ID --direct --dry-run
modelisle update ID --direct
```

把 `ID` 换成本地模型 ID，也可以用 `--alias my-model`。示例中的 `--direct` 同时让本次检查和权重下载直连。省略时沿用模型下载设置。

- `verify` 按启动配置检查权重、视觉投影、草稿模型及工具。加 `--sha256` 读取文件进行校验，文件变化后原结果失效。必需项异常时返回 4，`--json` 的报告仍写入标准输出。
- `repair` 按已登记的版本、文件大小和哈希修复异常权重或视觉投影。`FILE` 是仓库内的文件路径。加 `--from` 校验本地副本，匹配后才替换。TUI 模型页按 `F` 查看文件，`V` 校验，`R` 修复，`U` 检查更新，`Enter` 更新所选文件，`A` 更新全部有变化的模型文件。
- `check` 刷新仓库元数据，对比本地清单和上游的 SHA-256、文件大小。只改说明或新增其他量化不会提示更新。此检查不会重新计算本地大文件的哈希。
- 选择一个权重分片更新时，同组其他有变化的分片会一起列出。确认前请核对文件名和合计大小。哈希和大小未变的分片可以复用，视觉投影可独立更新。共享文件只在所有引用的期望内容一致且文件未被占用时允许修复。
- `update` 会重新检查，列出改动的文件和下载大小，确认后只下载变化的部分。`--dry-run` 仅预览，脚本中用 `--yes` 明确确认。`check --offline` 和 `update --offline --dry-run` 只看缓存，可能滞后。
- 支持有可验证仓库来源的本地 GGUF 模型。保留原来的模型 ID、量化、已选视觉投影、别名和配置。上游文件改名或分片布局不匹配时会停止，请用 `modelisle versions 作者/仓库` 核对。更新前先停止使用该模型的实例。也可在桌面「本地模型」中检查更新并选择「更新分片」。
- 下载文件通过校验后才会切换，上一版保存在工作空间的 `run/backups/models/ID`。备份只包含本地仍存在的文件，需要文件系统支持同盘硬链接。

前台下载或更新完成后列出实际模型目录和主权重路径。使用 `-d` 在后台执行时，可用 `modelisle download status ID` 查询结果。随时可用 `modelisle inspect ID --json` 查看 `directory`、`weightPath` 和全部已登记且存在的文件路径 `filePaths`。多分片主权重的 `weightPath` 指向首个分片。

## Studiofile 与离线迁移

使用 `modelisle list` 选择已登记、有固定仓库修订号和完整哈希的 GGUF 模型。导出到一个尚不存在的目录。只需要清单时加 `--manifest-only`，随后用 `verify 目录 --local` 对照本机模型文件。

```sh
modelisle studiofile export ID ./bundle
modelisle studiofile verify ./bundle
# 将整个 bundle 目录复制到另一台机器后执行
modelisle studiofile import ./bundle --dry-run
modelisle studiofile import ./bundle --yes
```

可用 `--alias NAME` 替代 ID，或用 `作者/仓库 --quant Q8_0` 筛选本地版本。多项匹配时需选择具体 ID，脚本返回退出码 3。清单锁定仓库、修订号、具体文件、角色、大小和 SHA-256，包含已关联的视觉投影、Splash 草稿和 llama.cpp 独立 GGUF 草稿。包含逐文件修订号或独立 GGUF 草稿时导出 `modelisle/v2`，其他清单仍使用 `modelisle/v1`。同组权重须来自同一修订号，独立投影可锁定在原版本。所有步骤均可断网执行。

只导入可信来源的离线包。校验可以发现文件与清单不一致，无法证明清单的发布者身份。导入会重新生成本地登记信息，复用相同文件，拒绝覆盖冲突文件和已有模型。离线包不含推理工具、机器配置、别名、凭据或会话。生图配置和缺少来源信息的手动导入模型暂不支持。

## 批量检查与 DFlash2

在桌面端的「本地模型」选中主模型，「文件更新」列出各文件的更新和下载量。「DFlash2 绑定」按推理工具列出关联，可选择本地组件、更换、解除绑定或搜索其他来源。解除绑定保留共享文件。绑定只影响当前模型和对应工具，下次启动生效。

在 TUI 模型页按 `D` 查看本地绑定，`E` 切换工具，`/` 搜索，`L` 返回本地列表，`X` 解除绑定。方向键选择，`Enter` 核对并确认，`Esc` 取消。

```sh
modelisle draft bindings ID --table
modelisle draft bind ID --engine llama --folder _shared/DFlash2/FOLDER --dry-run
modelisle draft unlink ID --engine llama --dry-run
modelisle draft search ID --engine llama --table
modelisle draft search ID --engine splash --query assistant --json
modelisle draft link ID --engine llama --repo AUTHOR/REPO --file draft-Q8_0.gguf --dry-run
modelisle draft link ID --engine llama --repo AUTHOR/REPO --file draft-Q8_0.gguf --direct
modelisle check ID --draft --engine llama
modelisle update ID --draft --engine llama --dry-run
```

`llama` 需要支持 `draft-dflash2` 的 llama.cpp 和 GGUF 草稿文件。`splash` 在 macOS 使用配置与 Safetensors。名称、架构与标签只能提供候选，尤其要确认工具能读取上游的打包量化格式。指定 `--quant` 后如果仍有多个文件，命令返回退出码 3，需用 `--file` 指定完整相对路径。

`draft search` 只查元数据，`--offline` 只用缓存和本地清单。搜索优先列出主模型同仓库的草稿文件，包括文件名带独立 `dflash-` 标记的 GGUF。JSON 的 `sourceCount` 按仓库统计，`versionCount` 按仓库和文件路径统计，`partial` 表示结果可能不完整。`engineVersion` 是当前安装的工具版本，`compatibilityReason` 给出判断依据。`compatibility` 的取值如下。

- `verified` 表示当前版本、主模型与草稿文件有草稿 token 被采纳的记录。
- `supported` 表示该版本支持相应格式，实际搭配仍需验证。`check-local-group-size` 表示摘要缺少量化分组大小，绑定前还会检查本地配置。
- `incompatible` 表示架构或量化等条件明确不满足。保留搜索结果和原绑定，禁止下载关联及更新，可解除绑定。
- `candidate` 表示仅有名称、架构或标签提示匹配，`unknown` 表示信息不足。未知工具版本不会套用其他版本的规则。

`ruleSource` 按优先级给出实际采用的规则来源。

1. `manifest` 读取与当前工具、版本和格式匹配的能力声明。
2. `probe` 只读分析本机工具。Splash 读取校验函数的量化条件，llama.cpp 识别编译产物中的 DFlash2 枚举。不会执行外部脚本或启动推理。工具更换后自动重新探测。未知的校验代码结构会继续查规则。
3. `signed` 使用当前工作区内已通过签名验证的 GitHub 规则。三端共享 24 小时检查间隔。桌面端在启动后及运行期间后台检查，命令行和 TUI 在联网搜索草稿时检查。命令行的草稿更新和批量检查也会触发检查。`--offline` 和 `HF_HUB_OFFLINE=1` 禁止该次查询联网。请求只包含固定的公开规则文件地址，不带模型名或本地路径。失败时保留上一次有效缓存。
4. `builtin` 使用随程序提供的版本规则。没有匹配项时返回 `unknown`，保留手动选择。

维护者可用 `python3 scripts/sign-draft-rules.py --key /secure/path/key.pem` 签署 `resources/draft-capabilities.json`。签名文件为 `resources/draft-capabilities.signed.json`，发布到仓库 main 分支后生效。使用 RSA-3072 和 SHA-256，程序内置 `resources/draft-rules-public.b64` 公钥。私钥应单独备份，切勿放入仓库。更新文件的签名序号取自 Unix 秒数，必须比已缓存文件新。Linux 构建需要 OpenSSL 开发库。

内置规则见 `resources/draft-capabilities.json`。安装器可以在工具的版本清单中提供同结构的 `draftCapabilities` 对象，用单个 `version` 代替版本列表，只有工具标识、版本和格式都相符时才优先采用。Splash 的规则依据对应版本的 [components.py](https://github.com/incoai/splash/blob/1.9.2/install/components.py)，llama.cpp 依据 [draft-dflash2 支持](https://github.com/ggml-org/llama.cpp/blob/b13368/common/speculative.cpp)。

关联前显示当前来源、目标文件和下载量。新文件校验成功后才会修改所选模型与工具的关联，保留原组件及其他模型的关联。一个模型关联多种工具时，`update ID --draft` 需要指定 `--engine`。


```sh
modelisle check --all --direct --table
modelisle engine check --all --table
modelisle check ID --draft --direct
modelisle check --all --draft --direct
modelisle update ID --draft --direct --dry-run
modelisle update ID --draft --direct
modelisle update --alias my-model --draft --direct -d
```

- `check --all` 检查当前工作空间中 CLI 管理的语言模型和 DFlash2。相同仓库只请求一次元数据，共享的 DFlash2 只列一行。加 `--offline` 可仅依赖本地缓存。
- `check ID --draft` 单独检查该模型关联的 DFlash2，也支持 `--alias NAME`。`check --all --draft` 只查草稿组件，包含未关联的组件。检查会比对已关联的具体 GGUF 文件或 `config.json` 和 `model.safetensors`，缺少来源清单时显示「无法判断」。
- `update ID --draft` 只更新这个主模型已关联的 DFlash2。命令先显示来源、变化文件和下载大小，确认后下载。可以用 `--dry-run` 预览，用 `--yes` 跳过确认。加 `--direct` 让查询和下载都直连。使用 `-d` 后可用 `modelisle download status ID` 查看进度。
- 更新只下载有变化的文件。未变化的文件从本地复制，已有完整新版时直接校验复用。两个文件都通过校验后才切换关联，并输出组件目录。主模型权重、旧版组件和其他模型的关联保持不变。请先停止使用该模型的实例。没有关联或缺少可验证来源时会停止，不会自动猜测仓库。
- `engine check --all` 并行检查当前平台已登记安装的推理工具，默认遵循系统代理。仅桌面端管理的图片生成模型和工具不在这两条批量命令的范围内。
- 检查只获取版本和文件清单，不下载权重或安装包。`--all` 不能与单个 ID、别名或更新操作合用。加 `--json` 时，`items` 中的 `status` 为 `current`、`update`、`unknown` 或 `error`。部分检查失败仍会输出全部结果，并返回退出码 1。

## 下载进度与安装路径

模型下载和修复有各自的 `operationId`。同一模型重试后，原命令仍跟踪原任务。后台在当前进程内保留最近 128 条结束记录。生图权重暂停或失败会释放工作区写锁，重启后台后任务保持暂停，手动续传会重新检查文件和下载清单。

执行 `engine install`、`engine update` 或前台 `pull` 时，终端会在同一行刷新下载进度。已知总大小时显示进度条和百分比，采样到速度后显示速率和预计剩余时间。总大小未知时只显示已下载量和可用的速率。下载完成后仍需等待校验和安装。

工具安装、更新或回退成功后，命令会列出版本和实际安装目录。进度写入标准错误，重定向时降低输出频率。`--json` 不输出进度，安装目录见 `directory` 字段。

## 使用模型别名

`modelisle list` 的 `alias` 列显示自动生成的短名称或自定义名称。默认优先使用模型名和参数规模（如 `demo:8b`），没有规模信息时尝试使用量化（如 `reader:bf16`）。JSON 输出用 `cliAlias` 表示命令行别名，原有的 `alias` 仍为推理 API 名称。自定义值按模型 ID 单独保存在工作空间的配置目录中，同一 ID 重装后仍保留。

```sh
modelisle alias set ID writer
modelisle inspect --alias writer
modelisle run --alias writer "Hello"
modelisle serve --alias writer -d
modelisle rm --alias writer --dry-run
modelisle alias reset ID
```

把 ID 替换为列表中的完整模型 ID。自定义别名支持中文、字母、数字及 `.`、`_`、`:`、`-`，首字符需要是文字或数字，最长 64 个字符。匹配时忽略大小写。`--alias` 仅查询本地登记，未命中直接报错。直接传入名称时本地模型 ID 优先。多个模型同名时，输入序号选择，直接回车取消。`--yes` 不代替序号选择。非交互和 JSON 模式遇到歧义时返回退出码 3 并列出候选 ID，请改用完整 ID。

## 删除已保存的会话

```sh
modelisle chat list
modelisle chat rm ID
modelisle chat clear --dry-run
modelisle chat clear
```

`chat rm` 使用完整会话 ID。`chat clear` 会永久删除当前工作空间中桌面端和命令行保存的所有会话及其消息，包括最近 100 条以外的历史。模型、图片库、能耗和 Token 统计保留。两条命令都可用 `--dry-run` 预览，默认需要确认。自动化执行删除时必须显式提供 `--yes`。交互对话中的 `/clear` 只重置当前上下文。删除不会中断正在生成的回复，迟到的回复也不会恢复已删除的会话。要继续保存新对话，请输入 `/clear` 或在桌面端新建会话。

## 图片生成与文档识别

### 用本地配置生图

先用 `image list` 查看当前工作目录里的生图配置。命令只复用已有的工具、权重和组件，不会自动下载。默认使用当前选中的配置，也可以用 `--model` 指定配置 ID 或唯一名称。

```sh
modelisle image list --table
modelisle image generate "雨后的山间小路" --size 1024x1024 --seed 42 --output scene.png
modelisle image generate "清晨的薄雾" --model PROFILE --init scene.png --strength 0.6 -d
modelisle image jobs --table
modelisle image status JOB_ID --json
modelisle image promote JOB_ID
modelisle image cancel JOB_ID
```

将 PROFILE 和 JOB_ID 换成实际配置和任务 ID。前台完成后打印图片路径，按 Ctrl+C 会请求取消本次任务。`-d` 立即返回任务 ID，不能和 `--output` 同用。每张 PNG 都保存到工作目录的 `outputs/images/`，`--output` 另存一份，不覆盖现有文件。可用 `--steps`、`--cfg`、`--negative`、`--lora` 和 `--scale` 调整参数，效果取决于引擎和模型。

只用终端时，可在空工作目录的 `config/pictures.json`（Windows 为 `config/windows/pictures.json`）登记已有配置。以下单文件示例需要本地已安装对应工具。已有配置应保留，避免覆盖原文件。

```json
{"selected":"local","profiles":[{"id":"local","name":"Local","engine":"sd","kind":"checkpoint","model":"models/images/example.safetensors","steps":25,"cfg":6}]}
```

桌面与终端共用后台生成队列，关闭窗口后继续处理。重启后台不会恢复未完成的队列。最近 128 个任务的结束状态保留在后台内存，已保存的图片可在重启后凭 ID 查询。`image release` 释放空闲的生图模型。`image start --port 8091` 在本机开启 `/v1/images/generations`，用 `image stop` 关闭接口。直接生成无需开启这个接口。

### 识别图片或 PDF

```sh
modelisle ps
modelisle ocr page.png --output page.md
modelisle ocr document.pdf --page 2 --instance INSTANCE_ID
modelisle ocr page.jpg --model MODEL --engine llama --json
```

默认使用唯一就绪的视觉实例。多个实例可用时，用 `--instance` 指定 `ps` 中的 ID。没有实例时，用 `--model` 指定已登记且配好视觉投影的本地模型，按需启动的临时实例空闲 5 分钟后退出。可用 `--prompt` 自定义识别要求。

单页 PNG 或 JPEG 最多 16 MiB。支持 PDF 的构建默认按页顺序识别全文，`--page` 从 1 开始。输出默认为 Markdown 文本，`--output` 写入新文件。识别内容不进入聊天历史。更新程序后，若后台仍为旧版，请等任务完成并停止已启动的服务，再运行 `modelisle daemon restart`。

## 移除本地模型

先运行 `modelisle list`，把下面的 MODEL 替换为已登记的本地 GGUF 模型 ID 或唯一名称。命令也可写成 `modelisle remove` 或 `modelisle delete`。不接受任意文件路径。

```sh
modelisle rm MODEL --dry-run
modelisle rm MODEL
```

第一条列出将移除的文件、大小和保留的共享组件。第二条在确认后移除登记，并将独占文件移到系统废纸篓或回收站。直接回车会取消。脚本和 `--json` 模式需要显式传入 `--yes` 才能执行删除。若系统回收站不可用，命令会返回文件暂存位置（JSON 字段 `retainedPath`）。

移除操作保留对话历史和其他模型引用的文件。遇到同名模型可按序号选择或使用完整 ID。模型被占用时请先停止对应实例。桌面应用打开时仍可从命令行删除，桌面模型库会自动刷新。若有未完成的下载，请先完成或取消任务。

## 当前范围

- 使用本地 llama.cpp 或 macOS 上的 Splash 时，点击「运行总览 → 语言模型」右上角的「启动服务」，即可用同一工作目录下的 `modelisle ps` 查看实例。外部 API、其他工具与不包含后台程序的桌面构建沿用原有连接方式。
- `modelisle serve MODEL -d` 默认使用 llama.cpp。macOS 上可用 `modelisle serve MODEL --engine splash -d` 启动已登记的模型。后台读取该模型已保存的启动参数，包括视觉投影和适用的草稿组件。`--ctx 8K` 和 `--port 8090` 只对本次生效。另一实例已占用配置端口时，后台自动分配空闲端口。显式指定的端口被占用时会报错。修改已运行实例的启动配置后，停止并重新启动该实例即可生效。
- 工作台自动连接当前模型的就绪实例。「共享实例」中可以指定其他实例对话、复制 API 地址、查看日志、启停网关或停止单个实例。终端使用 `modelisle logs ID` 和 `modelisle stop ID`，ID 取自 `modelisle ps`。也可用 `modelisle stop 模型ID` 或 `modelisle stop --alias 别名`。匹配到多个实例时需指定实例 ID。关闭窗口后常驻实例继续运行，临时实例保留原有空闲超时。
- `run`、`serve` 和 `ocr --model` 新建实例时共用内存检查。权重超出建议预算或无法读取物理内存时，交互终端会询问是否继续。`--json` 或非交互调用返回退出码 5。评估风险后可用 `--allow-over-budget` 仅确认这次启动，`--yes` 不会代替内存确认。复用同配置实例无需重新确认。
- 常驻内存指进程驻留的物理内存，不包含独立显存。系统无法提供读数时仅显示权重大小。多个语言模型实例并行时，只累计能分摊到进程的能耗，避免把同一份整机或 GPU 用电重复记到每个实例。缺少读数时不提供估算。
- 「偏好设置 → 登录时启动后台服务」默认关闭。打开后，下次登录只启动当前用户的 `modelisled`，不自动加载模型或开启网关。切换工作目录前请先结束相关任务。
- 桌面安装包包含 `modelisled` 时，语言模型、视觉投影和 DFlash2 的下载由后台服务管理。可在「下载管理」或用 `modelisle downloads` 查看同一队列，通过 `modelisle download pause ID`、`resume ID`、`cancel ID` 控制任务。一次下载使用提交时选定的连接方式。应用重新打开时会恢复任务列表，已暂停的下载需手动继续。无后台程序的独立桌面构建仍使用本地下载。生图模型下载和推理工具安装继续由各自模块管理。
- 网关默认关闭，只提供已启动实例的文本推理，不下载或自动唤醒模型。仅在可信本机使用，不要将端口转发到公网。
- [后续阶段](../development/roadmap.md)包含生图离线部署和扩展工具。
