# SKS-Ranks

> SKS Ranks — Shulker Studio Suite (SKS)

Shulker Studio Suite（SKS）权限组与头衔插件：提供基于 `power` 权重的权限组继承、布尔/数值/字符串节点与通配符匹配、自动生效条件引擎、IoC 自定义条件扩展、PAPI 聊天格式化与原生表单管理。

当前版本：**`v0.1.0`**（[Releases](https://github.com/Shulker-Studio/SKS-Ranks/releases)）｜适用环境：**Windows x64 Server · LeviLamina `26.60.*`**

## 核心功能

- **权限组与节点解析器**：支持 `power` 降序继承、`bool`/`int`/`string` 三类权限节点与通配符匹配，玩家归属持久化至 `SKS-Core` SQLite 数据库。
- **条件引擎与 IoC 扩展（`ConditionType::Custom`）**：内置 `always_active`、`op`、`playtime`、`dimension` 与 `and`/`or`/`not` 逻辑组合，支持其他插件无锁注册自定义条件（零反向依赖）。
- **PAPI 驱动聊天格式化**：基于 `SKS-Core::placeholder()` 单遍解析聊天格式并导出 `sks_rank_*` 占位符。
- **公开契约（`sks-ranks-api`）**：纯头文件导出 `IRankService` 与 `RankChangedEvent`，供下游插件软联动。
- **表单与双语支持**：内置权限组管理表单与 `zh_CN` / `en_US` 语言文件。

## 依赖

- 必需：`LeviLamina 26.60.*`、`SKS-Core ^0.1.0`

## 安装

使用 [lip](https://github.com/futrime/lip) 安装（推荐，会自动安装 `SKS-Core`）：

```bash
lip install github.com/Shulker-Studio/SKS-Ranks
```

或前往 [GitHub Releases](https://github.com/Shulker-Studio/SKS-Ranks/releases) 下载 `SKS-Ranks-server-windows-x64.zip`，解压至服务器 `mods/` 目录。

## 指令

| 指令 | 权限 | 说明 |
| :--- | :--- | :--- |
| `/rank` | OP / `sks.ranks.command.rank` | 打开权限组管理主表单 |
| `/rank list` | OP / 节点 | 按 `power` 降序列出全部权限组 |
| `/rank info <rank>` | OP / 节点 | 查看指定权限组详情 |
| `/rank create <id> <power>` | OP / 节点 | 创建新权限组 |
| `/rank del <rank>` | OP / 节点 | 删除权限组 |
| `/rank <give\|take> <player> <rank>` | OP / 节点 | 赋予或撤销玩家权限组 |
| `/rank node set <rank> <node> <value>` | OP / 节点 | 设置/更新权限节点 |
| `/rank node del <rank> <node>` | OP / 节点 | 删除权限节点 |
| `/rank node list <rank>` | OP / 节点 | 列出权限组全部节点 |
| `/rank condition <rank> <expr>` | OP / 节点 | 设置自动生效条件表达式 |
| `/rank reload` | OP / 节点 | 重载 `ranks.json` 与配置 |
| `/rank export` | OP / 节点 | 导出 `known_nodes.txt` 已知节点清单 |

## 导出 PAPI 占位符

- `sks_rank_primary`：玩家主权限组名称
- `sks_rank_prefix`：玩家聊天前缀
- `sks_rank_suffix`：玩家聊天后缀
- `sks_rank_node`：查询指定权限节点值

## 开发者接入

在下游插件的 `xmake.lua` 中引入纯头文件契约包 `sks-ranks-api`（零 `.lib` 链接）：

```lua
add_repositories("shulker-repo https://github.com/Shulker-Studio/xmake-repo.git")
add_requires("sks-ranks-api 0.1.0")
```

## 构建（Server）

```bash
xmake f -y -p windows -a x64 -m release --target_type=server
xmake
```

构建产物位于 `bin/` 目录。

## 许可证

本项目采用 [GNU Affero General Public License v3.0](LICENSE) 开源协议。
