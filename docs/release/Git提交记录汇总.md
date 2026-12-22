# Git 提交记录汇总

## 1. 分支与标签

| 引用 | 提交哈希 | 说明 |
| --- | --- | --- |
| `main-baseline` | `a40a2c0ca08f3ab7cb289caa50e9b92b1c157df0` | 题目工程基线（原生 Lab3 起始代码与原课程实验材料） |
| `dev-mfq-scheduler`（`v1.1` 标签） | 标签 `v1.1` → `459c03ac902e97b10093550df08bcd001940f1d8`；本汇总基准提交 `0cd5756cd32adf3e0180ae88fca657113b89a616` | 参考答案工程按 `v1.1` 提交；源码冻结 `5fe96b9`，交付修订 `ab12478`；`459c03a` 之后提交仅涉及文档、指导书与测试日志，补充实跑日志、最终运行验收、AI 辅助使用记录、文档规范整理与交付收口，不修改内核、用户程序与链接脚本 |
| `v1.1` 前置提交 | `601e45836b41085ed4d6a0d1a18544b5e749d965` | 五轮正式实验分析与交付一致性核对完成；截至该提交共 80 个提交（领先 `main-baseline` 79 个） |
| `v1.0-stable`（附注标签） | 标签对象 `5380aa47e61a43460e31733ac46f0cd8818150aa` → 提交 `eb733613cbd391b13e167616954cab18280df8f6` | 历史稳定版本 |

线上远端：比赛平台 GitLab 仓库地址见 README；最终交付分支与 `v1.1` 标签随交付提交同步推送。

## 2. 关键里程碑

| 阶段 | 代表提交 | 内容 |
| --- | --- | --- |
| 基线梳理 | `a40a2c0`、`0d47e5c`、`08511d4` | 原生 Lab3 基线入库，RR 基线验证与 MFQ 初始参数 |
| MFQ 基础能力 | `0c98296`、`04b003d`、`08bc635` | 四级 FIFO、时间片降级、阻塞唤醒晋升、Aging、Nice 映射 |
| 调度抽象层 | `a057f54`、`9a4b62b`、`bb75a20` | `sched_ops` 统一接口，RR/MFQ 编译期切换 |
| 统计与基准 | `e51d535`、`62fa65f`、`cab600e`、`7ef7dba` | `sched_stat`、`statcollect`、`schedbench`、日志解析与指标脚本 |
| v1.0 冻结 | `eb73361`、`1600a05`、`ae50d3d` | v1.0-stable、正式三轮实验与归档报告 |
| 权重 Nice 与 `vruntime` | `e408007`、`23dedff`、`6c973db`、`49da056` | 权重 Nice、跨级保留 `vruntime`、睡眠信用限制 |
| 防让出操控与自检 | `21a9b1c`、`c5b0ef3`、`33b87c9`、`16eda4a`、`3d3a13f` | `leave` 钩子、主动让出预算记账、`MFQ_CHECK`、`SYS_yield` |
| 专项复核与交付材料 | `a4a5767`、`d47514c`、`b64200f`、`41df683`、`5fe96b9` | 赛题实验指导书、防让出操控/压力专项复核、双工程交付说明 |
| v1.1 交付冻结 | `ab12478`、`6ca39f6`、`389bc3f`、`50a706f`、`517a294`、`5377433`、`8386305`、`601e458` | `Makefile` 修复、算法创新/局限定稿、AI 辅助使用记录、五轮正式实验（55 项/615 worker）、复算图表与交付一致性核对 |
| v1.1 最终交付 | `459c03a`（标签 `v1.1`）；后续 `9151b51`、`3f26ffe`、`a70fbc2`、`20f0fc6` | README 定稿、版本号与标签统一、`make fs`/`CPUS=2` 自检日志归档、测试验收组最终运行验收材料与分角色 AI 辅助使用记录归档 |
| 交付文档收口 | `47b1c0b`、`6e57e44`、`41377e9`、`1c9ff7d` | 指导书与题目工程对齐、文档职能表述与文件命名规范、三份 AI 记录合并为队伍 AI 辅助使用记录、README 小组分工与双工程交付包刷新 |
| 最终交付整理 | `bcaddf3`、`f0280a0`、`a70d016`、`0cd5756` | 更新最终交付说明与提交汇总、验收报告去日期命名、指导书纳入参考包、两套交付压缩包纳入仓库 |

## 3. dev-mfq-scheduler 完整提交记录

按提交先后顺序（`main-baseline..0cd5756`；截至 `0cd5756` 共 93 个提交，其中 `v1.1` 标签提交之后为交付文档与收口记录；其后文档更新提交见线上 Git 历史）：

- `0d47e5c` docs: 新增Lab3原生RR基线验证报告、编译启动命令清单
- `08511d4` 梳理 Lab3 基线调度流程并记录 MFQ 初始参数
- `0c98296` 实现四级 FIFO 就绪队列、同级 RR、新进程默认进入 Q0 和时间片耗尽降级。 新增 mfqtest 和可开关的调度日志。 单核 QEMU 下通过 usertests preempt，并验证逐级降级和 Q3 交替轮转
- `a057f54` sched: 新增调度器抽象层，支持RR/MFQ模式切换，RR模式兼容基线
- `bc85b56` Merge branch 'dev-mfq-scheduler' of https://github.com/wangaixin777/os-competition into dev-mfq-scheduler
- `7a9d43e` fix: 修复头文件包含顺序与自包含，解决uint64未定义编译错误
- `098f570` fix: 补充调度器extern声明，修正pick_next成员名，解决编译错误
- `cdec7f1` fix: 修正调度器实现文件的头文件引用路径
- `f846d53` fix: 补充proc数组extern声明，解决未定义编译错误
- `8e1f3e1` docs: 新增RR模式回归验证报告与调度抽象层设计说明
- `04b003d` feat: 实现 MFQ 阻塞唤醒晋升和 Aging 新增 mfqtest wake 和 mfqtest aging 专项用例。 单核 QEMU 验证通过，日志确认进程晋升后实际获得 CPU。
- `1b81550` fix: 接通 MFQ 调度接口并修正初始化顺序
- `43f42e4` fix: 修复 MFQ 选取函数的跨文件链接
- `ae0cb83` sched: 修正MFQ接口定义与实现骨架，补充dequeue接口与四级队列基础实现
- `a0e7089` docs: 新增队列临界区检查清单、接口对齐说明与双模式验证日志
- `08bc635` 实现 Nice 值边界校验、子进程继承和四级队列映射。 统一 MFQ 队列实现，补充专项测试和参数设计说明。 单核 QEMU 下通过 mfqtest nice，验证越界返回值和子进程首次运行队列。
- `e94613c` syscall: 预留sys_nice与sys_sched_stat完整链路，统一Makefile单开关切换
- `8a52882` Merge dev-mfq-scheduler and retain the validated local implementation
- `935cc6c` feat: 统一调度模式编译开关，补全MFQ出队逻辑，预留sys_nice/sys_sched_stat全链路框架
- `1d8547c` Merge branch 'dev-mfq-scheduler' of https://github.com/wangaixin777/os-competition into dev-mfq-scheduler
- `0ef3945` 测试验收组：添加统计方案和基础负载测试
- `5aa2a33` Merge remote updates into dev-mfq-scheduler
- `e51d535` 完成MFQ调度统计、数据导出及负载测试，完善系统调用与测试程序
- `37614f2` 完成测试验收组调度统计与负载测试
- `03d948a` 测试验收组：补充MFQ唤醒晋升测试日志
- `67566ba` 测试验收组：MFQ Nice与statcollect专项测试日志及文档
- `eb73361` release: v1.0版本冻结，双模式调度+双系统调用完整验证通过
- `1600a05` docs: 补充v1.0版本冻结、环境配置、复现指南
- `853a94b` Aging专项验证与调度权衡分析
- `9460d6f` Merge branch 'dev-mfq-scheduler' of https://github.com/wangaixin777/os-competition into dev-mfq-scheduler
- `15c785f` 完善三轮调度实验统计与性能分析
- `a59344a` docs: 补充正式实验报告、统计数据与原始日志归档
- `fb072d2` 测试验收组：补齐三轮实验原始证据与自动复算脚本
- `7b55895` Merge branch 'dev-mfq-scheduler' of https://github.com/wangaixin777/os-competition into dev-mfq-scheduler
- `9a4b62b` refactor: 迁移 MFQ 就绪队列和 Aging 到独立模块
- `bb75a20` refactor: 通过调度接口接入时钟、Nice 和 I/O 唤醒
- `b636872` docs: 设计权重 Nice、vruntime 与睡眠信用
- `d3239dd` docs: 冻结调度接口并补齐工程集成组双模式编译回归记录
- `ae50d3d` docs(experiment): 归档18组正式实验数据、统计结果与完整报告
- `de4d194` docs(test): 回填双模式QEMU运行日志并更新工程集成组完成检查
- `62fa65f` feat(test): 新增统一调度基准测试程序与QEMU运行助手
- `cab600e` feat(experiment): 新增调度实验日志解析
- `a0a8b9c` docs(experiment): 归档v1.0基线数据与创新功能预实验结果
- `e408007` feat(sched): 集成权重Nice与vruntime并补齐README和schedbench入口
- `23dedff` fix(sched): 修正Aging与权重vruntime的交互保持权重份额
- `6c973db` fix(sched): 跨级保留完整vruntime以修正权重份额偏差
- `231ab5b` docs(test): 归档权重Nice专项回归日志与记录
- `49da056` fix(sched): 在重新入队前结算进程虚拟运行时间
- `9161f9f` test(sched): 从权重负载日志复算 CPU 份额比
- `9a98510` docs(test): 记录 Nice 0 与 Nice 10 的份额验证
- `7ef7dba` feat(experiment): 完善调度性能指标计算与日志异常校验
- `6bb4179` docs(experiment): 补充基线与创新实验扩展性能指标
- `1206dd7` test(sched): 完成调度实验环境验证与负载预测试
- `5e0b09f` test(sched): 完成权重Nice多轮复测与性能分析
- `21a9b1c` feat(sched): charge voluntary yields to MFQ time budgets
- `c5b0ef3` feat(sched): 提供主动yield与阻塞区分钩子并暴露yield系统调用
- `33b87c9` feat(sched): add opt-in MFQ queue invariant checks
- `b872d26` test(sched): exercise voluntary yields with schedbench yieldgame
- `16eda4a` fix(sched): check MFQ entries before selection and aging
- `eddc8ed` Merge branch 'dev-mfq-scheduler' of https://github.com/wangaixin777/os-competition into dev-mfq-scheduler
- `3d3a13f` fix(sched): integrate yield accounting with the shared leave hook
- `572a488` docs(test): 归档防让出操控复核日志并移除旧README
- `e170f76` docs(release): 更新README并新增双工程整理与环境检查辅助
- `a4a5767` docs: add Lab3 scheduler experiment guide
- `79b888d` docs(readme): 补充项目基本信息、参考文档与实验指导书入口
- `55cc93b` docs(readme): 填写比赛项目地址、说明训练营来源并移除原实验指导书
- `aa8af36` docs(readme): 增加原 Lab3 实验所在分支链接
- `d47514c` test(sched): 归档防让出操控与高并发压力测试日志
- `b64200f` test(sched): 完成专项实验数据统计与完整性校验
- `41df683` feat(experiment): 补充防让出操控公平性复算与性能可视化
- `5fe96b9` docs(experiment): 完善专项实验分析与测试验收说明
- `ab12478` docs(release): 完成工程集成组交付核对与 v1.1 冻结材料整理
- `6ca39f6` docs(design): 定稿 v1.1 调度算法、创新点与局限性
- `389bc3f` docs(readme): 添加冻结版算法设计文档入口
- `50a706f` docs: add 算法实验组 AI usage record
- `517a294` test(sched): 归档v1.1五轮正式实验原始日志
- `5377433` test(sched): 完成五轮正式实验统计与完整性校验
- `8386305` feat(experiment): 完善正式实验复算工具与性能可视化
- `601e458` docs(experiment): 完成v1.1正式实验分析与交付一致性核对
- `v1.1` 标签提交：README 实验创新点定稿与版本统一、AI 辅助使用记录、最终打包与交付材料收口
- `0ee6a6d` docs(release): 补充 A 组 DeepSeek 辅助使用记录
- `9151b51` docs(release): 定稿 A 组 AI 辅助使用记录
- `3f26ffe` docs(test): 归档 v1.1 make fs 与 CPUS=2 自检日志并更新边界说明
- `a70fbc2` docs(release): 补充 C 组 AI 辅助使用记录
- `20f0fc6` docs(experiment): 完成v1.1最终运行验收与性能复核
- `47b1c0b` docs(release): 补齐 C 组材料链接并完成最终交付包核验
- `6e57e44` docs: align Lab3 guide with the starter project
- `41377e9` docs: 统一文档职能表述并规范文件命名
- `1c9ff7d` docs: 合并队伍AI辅助使用记录并补充小组分工
- `bcaddf3` docs: 更新最终交付说明与提交记录
- `f0280a0` docs: 固定提交汇总基准范围
- `a70d016` docs: 去掉验收报告日期命名并将指导书纳入参考包
- `0cd5756` docs: 将两套交付压缩包纳入仓库

## 4. 汇总说明

- 提交记录由本地 Git 历史导出；合并提交保留在列表中，用于反映协作过程。
- `d3239dd` 原提交说明中的日期字样在汇总时省略，提交哈希与代码内容不变。
- 远端交付前请确认比赛平台 GitLab 的 `main-baseline` 与 `dev-mfq-scheduler` 分支已与本地一致。
