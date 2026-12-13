#!/bin/sh
set -eu

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

[ "$#" -eq 3 ] || fail '用法：sh check-data-disk.sh <文件系统UUID> <数据库目录绝对路径> <标记文件绝对路径>'
expected_uuid=$1
[ -n "$expected_uuid" ] || fail '需要预期的数据盘文件系统 UUID。'

case $2 in /*) ;; *) fail '数据库目录必须为绝对路径。' ;; esac
case $3 in /*) ;; *) fail '标记文件必须为绝对路径。' ;; esac
[ -d "$2" ] || fail '数据库目录不存在。'
[ -f "$3" ] && [ ! -L "$3" ] || fail '数据盘标记必须是已存在的普通文件。'
data=$(realpath -e -- "$2")
proof=$(realpath -e -- "$3")

case $proof in
    "$data"/*) fail '数据盘标记必须放在 PostgreSQL 数据目录之外。' ;;
esac

mount_target=$(findmnt -n -o TARGET --target "$data") || fail '无法识别数据库目录所在挂载点。'
[ -n "$mount_target" ] || fail '数据库目录的挂载点为空，无法确认数据盘。'
[ "$mount_target" != / ] || fail '数据库目录位于系统根文件系统。'
proof_target=$(findmnt -n -o TARGET --target "$proof") || fail '无法识别标记文件所在挂载点。'
[ "$proof_target" = "$mount_target" ] || fail '数据库目录和标记文件必须在同一挂载点。'
actual_uuid=$(findmnt -n -o UUID --target "$data") || fail '无法读取数据盘文件系统 UUID。'
[ "$actual_uuid" = "$expected_uuid" ] || fail '数据盘文件系统 UUID 与预期不符。'
root_uuid=$(findmnt -n -o UUID --target /) || fail '无法读取系统根文件系统信息。'
case $root_uuid in
    *[![:space:]]*) ;;
    *) fail '系统根文件系统 UUID 为空，无法确认数据盘身份。' ;;
esac
[ "$actual_uuid" != "$root_uuid" ] || fail '数据盘与系统根目录使用同一文件系统。'

printf '数据盘检查通过：%s\n' "$mount_target"
