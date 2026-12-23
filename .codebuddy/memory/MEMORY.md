# 当前长期记忆索引

仅加载以下仍适用的主题。未列出的历史主题不作为执行指令；保留原文件供溯源。现行 AGENTS、Human 决策和实际任务证据优先。旧版本、路径、测试审批、worktree、CI 等待和桌面抢焦点指令已退出活跃索引。

- [cancelled 检查项阻塞 PR 合并的处置](feedback_cancelled_check_blocks_merge.md) — 同 SHA 的 cancelled 重复检查会让 rollup=FAILURE；重跑被取消运行，禁用 --admin
- [本地负责人要先判断"这项工作是否该做"](feedback_scope_judgment.md) — 先核对范围与设计目标，再谈解封红 PR
- [不要擅自启动 GUI 窗口或反复弹窗](feedback_no_unsolicited_gui.md) — 可见窗口操作先征得同意，优先离屏验证
- [无 Human 决策时不得停下](feedback_do_not_stop_without_decision.md) — 长任务红线：没有产品/版本/安全/管理员决策或真实外部阻塞时，必须继续实现、测试、提 PR、合并
- [长命令静默时主动检查并回报进度](feedback_no_hung_steps.md) — 60 秒是汇报间隔不是构建超时；先查进程/日志，勿杀合法 build.cmd/CTest
- [禁止对挂起进程调用 PrintWindow](feedback_printwindow_suspended_hang.md) — 根因：NtSuspendProcess 后截图无界阻塞；必须 try/finally 恢复并加超时
- [沟通风格：简洁大白话](feedback_communication_style.md) — 回复要短、先结论后细节，别堆术语和长表格
- [Qt 技术判断以精确版本 Qt 源码为最高依据](feedback_qt_source_first.md) — 用 C:\Qt\6.8.3\Src\qtbase / qtbase v5.15.2，不靠文章论坛；标注源码证实/推断
