# TODOS.md

> 推迟项建档（来源：2026-08-18 `/autoplan` 对 `docs/api.md` 的全流程审查）。
> 格式：What / Why / Pros / Cons / Context / Effort / Priority / Depends on。

---

## T-001 — mDNS TXT 元数据（版本/能力/文档）

- **What:** 在 `mdns_service.cpp` 的 `MDNS.addService` 上加 TXT 记录（`fw`、`api=1`、`docs` URL）。
- **Why:** ESPHome/Shelly/Tasmota 的 commodity 模式：设备自描述。当前 mDNS 只广播 `http:80`，mDNS 路线到达的开发者拿不到版本/能力信息（UDP 9999 已带，但 mDNS 通道没有）。
- **Pros:** 未来 mDNS-based 应用（Home Assistant 等）可直接读设备元数据；给版本一个第二暴露点。
- **Cons:** 当前唯一消费者 DevDiscovery 走 UDP 9999，不读 TXT —— 短期无消费者；多一个要保持同步的暴露点。
- **Context:** 审查决策 #11（CEO 阶段推迟）。实现位置 `src/mdns_service.cpp:18-20`（`MDNS.addService("http","tcp",80)` 之后加 `MDNS.addServiceTxt("http","tcp",80,"fw",FIRMWARE_VERSION)` 等）。依赖 `FIRMWARE_VERSION` 宏（api.md v1.0 实施任务 T3 先行）。
- **Effort:** S（human: ~1h / CC: ~10min）
- **Priority:** P3
- **Depends on:** api.md v1.0 的 `FIRMWARE_VERSION` 宏落地

## T-002 — WS handler 迁入 REST 命令队列

> **状态（2026-12-21，fix/audit-defects 分支）：已落地。** WS 开关与 config 写入均改为入 `s_cmdQueue` 由主循环消费（`web_server.cpp::webServerDrainCommands`），开关应用后统一 `sendSwitchStates()` 广播；config 经 arg JSON 由主循环解析后应用。NTPServer 主机名改用固定缓冲（`main_service.cpp::s_ntpHost`）消除悬垂指针；天气刷新请求改序号计数消除标志竞态。NetWorker 优先级/栈等遗留项见审查报告。

- **What:** 把 `web_server.cpp::handleWebSocketMessage`（:1722-1782）的开关/配置写入从 LwIP 任务上下文迁移到与 REST 相同的命令队列（loop 任务消费）。
- **Why:** WS 路径今天就在 tcpip 任务里调 `setTypeXOutput()`（LVGL 12 处调用 + 共享 Preferences 句柄 flash.cpp:3）——与 REST 命令队列要防的竞态同款，只是频率低所以"今天能跑"。REST 落地后两套路径行为不一致（REST 安全、WS 不安全）是长期维护陷阱。
- **Pros:** 全设备写入单线程化（loop 任务独占 LVGL/NVS），彻底消除跨任务竞态类；REST/WS 行为对齐。
- **Cons:** 触碰现有可用路径，有回归风险（需 WS 回归测试：开关切换/配置回显/100ms 广播不断流）；本轮审查刻意不混入以避免风险。
- **Context:** 审查决策 #12（CEO 阶段推迟）。队列基建在 api.md v1.0 实施任务 T6（REST 命令队列）落地后复用。涉及 `src/web_server.cpp`（onEvent/handleWebSocketMessage）+ `src/main.cpp`（loop drain）。
- **Effort:** M（human: ~2h / CC: ~45min）
- **Priority:** P3
- **Depends on:** api.md v1.0 的 REST 命令队列落地

## T-003 — 内置 Web 仪表盘迁移到 /api/*

- **What:** 让 `index_html`（web_server.cpp 内嵌 HTML/JS）的开关控制从 WebSocket `action:"switch"` 改走 `POST /api/switch`，状态轮询/推送保留 WS 或改轮询 `/api/status`。
- **Why:** /api/* 成为规范控制面后，内置仪表盘是最后一个只走 WS 的客户端。迁移后：写路径全设备收敛到单一实现（REST handler → 命令队列），WS 只剩遥测广播；未来手机 App 与 DevDiscovery 走完全相同的 API。
- **Pros:** 12 个月后"单一 /api/* 契约被所有客户端使用"的 12-month ideal（api.md 审查 0C 梦想状态）达成；删掉 WS 控制分支后 `handleWebSocketMessage` 可简化（与 T-002 合力）。
- **Cons:** 触碰 49KB 内嵌页面（堆敏感区，c3e8165 前科）；仪表盘交互手感可能变化（WS 推送即时 vs REST 写后 200 状态体——实际体验相当）。
- **Context:** 审查 CEO 阶段 NOT in scope 项。前置：api.md v1.0 全部端点 + T-002。验证：仪表盘所有开关/配置功能回归 + 与 DevDiscovery 并发操作一致性。
- **Effort:** M（human: ~4h / CC: ~1h）
- **Priority:** P3
- **Depends on:** api.md v1.0 端点落地 + T-002

## T-004 — 每设备 token（可选鉴权，未来项）

- **What:** 配网时生成 per-device token（NVS 存储），Web HTML 页展示/重置；一旦设置，`/api/switch|reboot|reset` 强制 `X-Device-Token` 请求头。
- **Why:** 2026-08-18 闸门裁定"无鉴权 + 风险声明"（决策 #38）是基于当前威胁模型（可信局域网、既有 WS/OTA/UDP 通道同样无鉴权）的选择。若未来设备进入有访客网络/不可信 IoT 设备的环境，或要对外开源推广，token 是最小成本的真防护（同时消除 CSRF：token 是非简单请求头）。
- **Pros:** 写端点真防护；CSRF 攻击面关闭；"可以锁住这个 API"成为真实 escape hatch（DX U-5）。
- **Cons:** 开启后 DevDiscovery 插件写操作失效（插件是否支持发 header 未验证）——必须文档明示；Web 页/配网流程多一处状态。
- **Context:** 审查决策 #15/#37 的用户裁定产物（D2 选项 B 被 A 覆盖，B 的实现方案完整保留于此）。涉及 `src/web_server.cpp`（写端点鉴权检查）、`src/flash.cpp`（token 存取）、`index_html`（展示/重置 UI，无需 SquareLine）。
- **Effort:** M（human: ~3h / CC: ~1h）
- **Priority:** P3
- **Depends on:** api.md v1.0 写端点落地

---

*建档：2026-08-18，/autoplan（docs/api.md 审查）。关联决策见 `docs/api.md` 审计轨迹 #11/#12/#37/#38。*
