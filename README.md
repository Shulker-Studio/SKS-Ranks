# SKS-Ranks

> SKS Ranks — Shulker Studio Suite (SKS)

Shulker Studio Suite（SKS）权限组与头衔插件：提供权限组、布尔/数值/字符串权限节点、条件赋权与聊天前后缀格式化。

> 当前仓库已完成模板初始化，核心功能待开发。

## 依赖

- 必需：`LeviLamina`、`SKS-Core`
- 可选：`SKS-Teams`（支持队名变量与队伍条件联动）

## 构建（Server）

```bash
xmake f -y -p windows -a x64 -m release --target_type=server
xmake
```

构建产物位于 `bin/` 目录。

## 许可证

本项目采用 [GNU Affero General Public License v3.0](LICENSE) 开源协议。
