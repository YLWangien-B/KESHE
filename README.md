# 医院门诊预约与智能导诊系统

数据结构课程设计 · 第 1 题 · C++17 / Qt 6 Widgets / Windows x64

在同一台电脑上打开管理端和两个患者窗口，即可演示从导诊、挂号到叫号、评价的完整流程。停诊时可以先预览每张凭证的改约结果，再确认并通知患者。

**[五分钟演示清单](docs/功能清单-演示用.md)　[图文使用说明](使用说明书.md)　[测试与验收](docs/验收记录.md)　[提交历史](https://github.com/YLWangien-B/KESHE/commits/main/)**

![患者首页列出各科室最早可约时间和当时段余号](docs/manual_images/p0-home.png)

## 首次运行

先把工程放在可写目录。可运行包已带程序和运行库，解压后直接双击 `tools\run_sandbox.bat`。从 GitHub 获取的是源码，需先编译。

```bat
tools\build_qt.bat
tools\run_sandbox.bat
```

- 脚本每次都将 `_test/data` 下的六份样例复制到新的 `build/demo-*` 目录。三个窗口共享该目录，与日常数据分离。
- 两个患者窗口分别输入 **张伟** 和 **王芳**。管理端可直接进入工作台。样例包含 12 个科室、36 名医生、12 名患者、25 个症状和 48 个房间或公共节点。
- 先用张伟预约 D1 王秀英的周一上午。在管理端打开「排班管理」，选择同一格，尝试「换班…」或「设为停诊」。观察张伟的预约提醒和王芳的未读数。

本机使用 Visual Studio 2022 的 C++ 桌面开发工具、CMake、Ninja 和 Qt 6.8.3 MSVC 64 位版。换电脑时检查 [构建脚本](tools/build_qt.bat) 中的 `QTDIR` 与 `NINJA`。直接双击自行编译的 exe 前可运行 `tools\deploy_qt.bat` 部署 Qt 运行库。

## 常用入口

| 目的 | 在项目根目录运行 |
| --- | --- |
| 全新演示，管理端加两名患者 | `tools\run_sandbox.bat` 或 `tools\run_demo.bat clean` |
| 用日常数据启动三个窗口 | `tools\run_demo.bat` |
| 单独打开管理端或患者端 | `tools\run_qt.bat admin` 或 `tools\run_qt.bat patient` |
| 用同一目录继续上次演示 | 两端分别执行 `tools\run_qt.bat admin "build\demo-实际编号"` 和 `tools\run_qt.bat patient "build\demo-实际编号"` |
| 编译和运行控制台 | `tools\build.bat` 后运行 `build\hospital.exe _test/data` |
| 控制台连接共享目录 | `build\hospital.exe --shared data` |
| 复跑全部自动化检查 | `tools\verify_all.bat` |

## 功能与实现

| 需求 | 可见的结果 | 核心代码 |
| --- | --- | --- |
| 导诊 | 短句提取，可直接核对已纳入、待确认和已排除的症状，按就诊人筛选并显示匹配依据和最早号源 | [症状匹配](qt/src/symptom_text.cpp) · [二部图](src/service.h) |
| 医生查询 | 按科室、职称、姓名、编号、擅长、诊室和余号组合筛选 | [查询页](qt/src/page_doctor.cpp) |
| 预约、取消和改约 | 原子扣号、冲突凭证直达、同科最早号源与相近科室推荐 | [BookingOps 和 Referral](src/service_extra.h) |
| 排班、停诊和换班 | 增排、调号、改约预演、确认前校验版本、个人已读进度 | [排班页](qt/src/page_schedule.cpp) · [提醒](qt/src/qt_app.cpp) |
| 就诊路线 | 分楼层连续路线、方向箭头、步行与换层动画、暂停和逐步定位 | [地图](qt/src/floor_plan.cpp) · [路线页](qt/src/page_route.cpp) |
| 候诊和评价 | 按凭证签到、叫号、过号回队、完成后一次评分 | [队列](src/service_queue.h) · [评价与排名](src/service_extra.h) |
| 人员及数据管理 | 登记写回文本、医生直达排班、容量核对和操作审计 | [登记](qt/src/page_registry.cpp) · [自检](qt/src/page_about.cpp) |

### 课程设计要点

- [ds.h](src/ds.h) 自行实现顺序表、环形队列、散列表、排班二维表、带权图和带权二部图。[ds_sort.h](src/ds_sort.h) 实现有容量上限的稳定插入排序。Qt 容器用于图形界面，不承担核心业务存储。
- [model.h](src/model.h) 使用定长记录和下标关联。[shared_db.cpp](src/shared_db.cpp) 通过本机文件映射和命名互斥体协调写入。两个 Qt 程序共用页面和业务代码，[qt_role.cpp](qt/src/qt_role.cpp) 决定角色入口。
- 样例的 32 条症状关联在二部图里占用 64 个邻接结点。Floyd 预处理路网后，查询从下一跳矩阵还原路径。电梯模式单独构图，不改变默认图。
- 早期设计资料保留在 [docs](docs/)。旧版说明可在 [优化前的提交](https://github.com/YLWangien-B/KESHE/tree/47800ef84ad6236755bd68c5138dfcb2c7dec757) 查阅。

## 数据边界

这是离线课程演示。姓名登录用于选择样例身份，管理端没有生产级认证。症状词和权重为演示数据，导诊结果不能用于诊断。提醒只在程序内显示。排班按周一到周日的上下午建模，没有真实日期或自动跨周逻辑。

Qt 默认共享同一数据目录，最多同时连接 4 个进程。预约、队列、评价、提醒和临时排班保存在该目录的 `state.bin`。已知第 4 版存档首次打开时会升级到第 5 版，遇到未知格式会拒绝打开。升级前请关闭旧版程序并备份原目录。登记还会更新人员文本文件。**不要提交包含真实个人信息的人员文件或本机存档。**
