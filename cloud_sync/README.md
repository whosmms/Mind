# 灵芽思维云端版本服务

客户端从正式保存登记同步操作。Supabase 登录令牌只会发往用户在「文件 → 云同步服务设置」配置的 HTTPS 源站。服务器按签发方和账号校验令牌，从 PostgreSQL 按所有者读取工程。队列、配置和测试均使用本机数据目录。

## 本地开发验证

从仓库根启动。先准备一个独立的空 PostgreSQL 测试库，配置 `MIGRATION_DATABASE_URL`、`API_DB_PASSWORD`、`BACKUP_DB_PASSWORD`，再执行 `python -m cloud_sync.migrate`。用 `lingya_api` 登录串设置 `DATABASE_URL`。这些值也可分别通过对应的 `_FILE` 环境变量读取本机凭据文件。应用和迁移都应使用测试库。

构建 Qt 工程后，将 `PROJECT_CHECKER` 指向 `lingya_sync_check`。Linux 可使用 `-DLINGYA_VALIDATOR_ONLY=ON` 仅构建校验器。设置 `SUPABASE_URL` 为项目的 HTTPS 源站，默认令牌受众是 `authenticated`。默认使用签名公钥，支持 ES256 和 RS256。迁移期如必须验证旧 HS256 令牌，可以在服务端单独配置 `SUPABASE_JWT_SECRET`。

```text
python -m pip install -r cloud_sync/requirements.txt
python -m uvicorn cloud_sync.api:create_app --factory --host 127.0.0.1 --port 8000
```

客户端要求 HTTPS。联调通过本机测试证书及受信任的测试代理建立 HTTPS，保持服务端证书验证。测试可注入假传输或本机签发令牌。

## 同步与冲突

- 工程首次启用时登记当前已保存文件。后续保存先登记确切字节，再原子写文件。SQLite 中已发送任务的操作号、内容与基准版本保持固定，后续任务在前一笔确认后使用新的基准。
- 换号后按签发方、用户与同步源站隔离。本机有唯一绑定时可在未登录状态继续登记保存，上传等待原账号恢复。该设备只允许一个进程操作同步日志。
- 有冲突时从「云端工程」下载独立副本，或在当前工程点「启用云同步或补同步」选择另存为新云端工程。旧队列和原云端版本仍保留。下载保存到新文件，确认切换前询问尚未保存的本机内容。历史恢复追加一个新云端版本。
- 每个工程默认保留 30 版。每账号默认上限为 512 MiB 的正文。保留删除标记及幂等回执，容量估算应另计索引、WAL、日志和备份。旧回复重试使用原操作编号。

## 部署模板

`Dockerfile` 从仓库根构建。Compose 模板通过 `LINGYA_API_IMAGE` 与 `LINGYA_POSTGRES_IMAGE` 引用预先构建并核验的镜像。上线前固定镜像摘要，在其他环境先运行迁移、版本冲突及备份恢复测试。带 `public-https` 的代理才会发布 TCP 443。证书文件由独立 DNS-01 流程签发并挂载。默认服务没有公网映射，数据库只接内部网络。

在批准上线后核对专用数据盘挂载、端口及负载，再提供 `LINGYA_DB_DATA` 和 `secrets/` 文件。使用 `migration` 配置显式运行迁移。普通 API 使用 `lingya_api`，备份使用只读的 `lingya_backup`。以 `pg_dump` 创建加密备份，并在独立库使用 `pg_restore` 演练，打开下载的工程并核对历史和 SHA-256。回退时先停用课设独立代理，再按 `lingya-course` 项目范围停止课设服务，保留数据库目录。

当前交付包含本地实现和部署模板。服务器容量、域名证书、防火墙、采集基线及异机恢复在未来获准的上线阶段核验。
