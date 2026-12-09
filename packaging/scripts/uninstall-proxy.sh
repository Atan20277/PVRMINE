#!/usr/bin/env bash
# Restore the original libvulkan.so that install-proxy.sh backed up.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

LIB_DIR=""
NAME="libvulkan.so"
REAL_NAME="libvulkan_real.so"
PURGE_LOGS=0
PURGE_BACKUP=0
DRY_RUN=0

usage() {
  cat <<'EOF'
Usage: uninstall-proxy.sh <container-lib-dir> [options]

Options:
  --name <name>       library name that was replaced (default: libvulkan.so)
  --real-name <n>     backup name (default: libvulkan_real.so)
  --purge-logs        also delete <lib-dir>/pvrmine-logs
  --purge-backup      delete the backup after a successful restore
  --dry-run           print actions without touching files
  -h, --help          show this help
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --name) NAME="${2:?}"; shift 2 ;;
    --real-name) REAL_NAME="${2:?}"; shift 2 ;;
    --purge-logs) PURGE_LOGS=1; shift ;;
    --purge-backup) PURGE_BACKUP=1; shift ;;
    --dry-run) DRY_RUN=1; shift ;;
    -h|--help) usage; exit 0 ;;
    -*) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    *)
      if [[ -z "$LIB_DIR" ]]; then LIB_DIR="$1"; shift
      else echo "unexpected argument: $1" >&2; exit 2; fi
      ;;
  esac
done

if [[ -z "$LIB_DIR" || ! -d "$LIB_DIR" ]]; then
  usage >&2
  exit 2
fi

TARGET="$LIB_DIR/$NAME"
BACKUP="$LIB_DIR/$REAL_NAME"
STATE="$LIB_DIR/pvrmine-install-state.txt"
ENVFILE="$LIB_DIR/pvrmine-env.sh"
LOG_DIR="$LIB_DIR/pvrmine-logs"

if [[ ! -f "$BACKUP" ]]; then
  echo "error: no backup found at $BACKUP; nothing to restore" >&2
  exit 1
fi

if [[ -f "$STATE" ]]; then
  expected="$(grep '^backup_sha256=' "$STATE" | cut -d= -f2- || true)"
  if [[ -n "$expected" ]]; then
    actual="$(sha256sum "$BACKUP" | awk '{print $1}')"
    if [[ "$expected" != "$actual" ]]; then
      echo "warning: backup checksum differs from install state" >&2
      echo "  expected: $expected" >&2
      echo "  actual:   $actual" >&2
    fi
  fi
fi

run() {
  if [[ "$DRY_RUN" -eq 1 ]]; then echo "[dry-run] $*"; else "$@"; fi
}

echo "PVRMINE proxy uninstaller"
echo "  target: $TARGET"
echo "  backup: $BACKUP"

run cp -f "$BACKUP" "$TARGET"
run chmod 0755 "$TARGET"

if [[ "$PURGE_BACKUP" -eq 1 ]]; then
  run rm -f "$BACKUP"
fi
run rm -f "$STATE" "$ENVFILE"

if [[ "$PURGE_LOGS" -eq 1 ]]; then
  run rm -rf "$LOG_DIR"
fi

echo "Restored $NAME from backup. Restart the container to apply."
