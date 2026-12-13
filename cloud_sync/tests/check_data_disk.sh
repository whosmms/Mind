#!/bin/sh
set -eu

guard=$(dirname "$0")/../check-data-disk.sh
fixture=$(mktemp -d)
trap 'rm -f -- "$fixture/bin/findmnt" "$fixture/proof" "$fixture/db/proof"; rmdir -- "$fixture/bin" "$fixture/db" "$fixture"' EXIT
mkdir "$fixture/bin" "$fixture/db"
touch "$fixture/proof" "$fixture/db/proof"
cat > "$fixture/bin/findmnt" <<'EOF'
#!/bin/sh
case "$3:$5" in
    UUID:/) printf '%s\n' "${ROOT_UUID-root-uuid}" ;;
    UUID:*) printf '%s\n' "${DISK_UUID-disk-uuid}" ;;
    TARGET:*/db) printf '%s\n' "${DATA_MOUNT-/disk}" ;;
    TARGET:*) printf '%s\n' "${PROOF_MOUNT-/disk}" ;;
    *) exit 1 ;;
esac
EOF
chmod +x "$fixture/bin/findmnt"
export PATH="$fixture/bin:$PATH"

sh "$guard" disk-uuid "$fixture/db" "$fixture/proof"
reject() {
    if sh "$guard" "$@"; then
        printf '错误放行：%s\n' "$*" >&2
        exit 1
    fi
}
reject disk-uuid "$fixture/absent" "$fixture/proof"
reject disk-uuid "$fixture/db" "$fixture/absent"
reject disk-uuid "$fixture/db" "$fixture/db/proof"
reject other-uuid "$fixture/db" "$fixture/proof"
DATA_MOUNT=/ reject disk-uuid "$fixture/db" "$fixture/proof"
PROOF_MOUNT=/other reject disk-uuid "$fixture/db" "$fixture/proof"
DISK_UUID=root-uuid reject root-uuid "$fixture/db" "$fixture/proof"
ROOT_UUID= reject disk-uuid "$fixture/db" "$fixture/proof"
ROOT_UUID=' ' reject disk-uuid "$fixture/db" "$fixture/proof"
printf '数据盘校验 10 个模拟场景通过。\n'
