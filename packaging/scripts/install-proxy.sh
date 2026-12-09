#!/usr/bin/env bash
# Install the PVRMINE proxy as the Winlator/Ludashi container's libvulkan.so.
# Everything is reversible with uninstall-proxy.sh.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

LIB_DIR=""
PROXY_SO=""
NAME="libvulkan.so"
REAL_NAME="libvulkan_real.so"
DRY_RUN=0
FORCE=0

usage() {
  cat <<'EOF'
Usage: install-proxy.sh <container-lib-dir> [options]

Options:
  --proxy <path>   libvulkan_pvrmine.so to install (default: next to this script)
  --name <name>    library name to replace inside the container (default: libvulkan.so)
  --real-name <n>  backup name the proxy loads (default: libvulkan_real.so)
  --dry-run        print actions without touching files
  --force          reinstall even if a backup already exists
  -h, --help       show this help

Example (Winlator container image dir):
  install-proxy.sh ~/storage/shared/Winlator/containers/ludashi/lib
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --proxy) PROXY_SO="${2:?--proxy needs a path}"; shift 2 ;;
    --name) NAME="${2:?--name needs a value}"; shift 2 ;;
    --real-name) REAL_NAME="${2:?--real-name needs a value}"; shift 2 ;;
    --dry-run) DRY_RUN=1; shift ;;
    --force) FORCE=1; shift ;;
    -h|--help) usage; exit 0 ;;
    -*) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    *)
      if [[ -z "$LIB_DIR" ]]; then
        LIB_DIR="$1"
        shift
      else
        echo "unexpected argument: $1" >&2
        usage >&2
        exit 2
      fi
      ;;
  esac
done

if [[ -z "$LIB_DIR" ]]; then
  usage >&2
  exit 2
fi

if [[ ! -d "$LIB_DIR" ]]; then
  echo "error: library directory not found: $LIB_DIR" >&2
  exit 1
fi

if [[ -z "$PROXY_SO" ]]; then
  for candidate in \
    "$SCRIPT_DIR/../libvulkan_pvrmine.so" \
    "$SCRIPT_DIR/libvulkan_pvrmine.so" \
    "$SCRIPT_DIR/../dist/libvulkan_pvrmine.so" \
    "$PWD/libvulkan_pvrmine.so"; do
    if [[ -f "$candidate" ]]; then PROXY_SO="$candidate"; break; fi
  done
fi
if [[ -z "$PROXY_SO" || ! -f "$PROXY_SO" ]]; then
  echo "error: libvulkan_pvrmine.so not found; pass --proxy <path>" >&2
  exit 1
fi

TARGET="$LIB_DIR/$NAME"
BACKUP="$LIB_DIR/$REAL_NAME"
STATE="$LIB_DIR/pvrmine-install-state.txt"
ENVFILE="$LIB_DIR/pvrmine-env.sh"
LOG_DIR="$LIB_DIR/pvrmine-logs"

is_elf() {
  [[ -f "$1" ]] && [[ "$(head -c 4 "$1" 2>/dev/null | od -An -tx1 | tr -d ' \n')" == "7f454c46" ]]
}

if ! is_elf "$PROXY_SO"; then
  echo "error: not an ELF shared library: $PROXY_SO" >&2
  exit 1
fi

if [[ -e "$BACKUP" && "$FORCE" -ne 1 ]]; then
  echo "error: backup already exists: $BACKUP" >&2
  echo "The proxy may already be installed. Use --force to reinstall," >&2
  echo "or run uninstall-proxy.sh first." >&2
  exit 1
fi

if [[ ! -e "$TARGET" ]]; then
  echo "warning: $TARGET does not exist." >&2
  echo "         The proxy will rely on /system/lib64/libvulkan.so as the real loader." >&2
  echo "         Pass the correct container library directory or use --force." >&2
  if [[ "$FORCE" -ne 1 ]]; then exit 1; fi
fi

run() {
  if [[ "$DRY_RUN" -eq 1 ]]; then
    echo "[dry-run] $*"
  else
    "$@"
  fi
}

echo "PVRMINE proxy installer"
echo "  lib dir : $LIB_DIR"
echo "  proxy   : $PROXY_SO"
echo "  target  : $TARGET"
echo "  backup  : $BACKUP"

if [[ -f "$TARGET" && ( ! -e "$BACKUP" || "$FORCE" -eq 1 ) ]]; then
  if is_elf "$TARGET"; then
    run cp -f "$TARGET" "$BACKUP"
    echo "  backed up original libvulkan"
  else
    echo "error: $TARGET is not an ELF file; refusing to overwrite" >&2
    exit 1
  fi
fi

run cp -f "$PROXY_SO" "$TARGET"
run chmod 0755 "$TARGET"

if [[ -e "$BACKUP" ]]; then
  run chmod 0755 "$BACKUP"
fi

if [[ "$DRY_RUN" -eq 0 ]]; then
  {
    echo "installed_at=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "name=$NAME"
    echo "real_name=$REAL_NAME"
    echo "proxy_sha256=$(sha256sum "$PROXY_SO" | awk '{print $1}')"
    if [[ -e "$BACKUP" ]]; then
      echo "backup_sha256=$(sha256sum "$BACKUP" | awk '{print $1}')"
    fi
  } > "$STATE"

  mkdir -p "$LOG_DIR"
  {
    echo "# Source this inside the Winlator/Ludashi container shell, or paste"
    echo "# these values into the container environment settings."
    echo "export PVRMINE_REAL_VULKAN=\"$BACKUP\""
    echo "export PVRMINE_LOG_DIR=\"$LOG_DIR\""
    echo "export PVRMINE_DISABLE=0"
  } > "$ENVFILE"
fi

cat <<EOF

Next steps
  1. Restart the Winlator/Ludashi container (or reboot the app).
  2. Make sure the container environment contains:
       PVRMINE_REAL_VULKAN=$BACKUP
       PVRMINE_LOG_DIR=$LOG_DIR
     (already written to $ENVFILE)
  3. Launch the game, then check:
       adb logcat -s PVRMINE
     You should see: PVRMINE loaded component=proxy-loader ...
  4. Baseline JSON and logs land in:
       $LOG_DIR

Alternative without replacing libvulkan.so:
  LD_PRELOAD=$PROXY_SO PVRMINE_REAL_VULKAN=$BACKUP PVRMINE_LOG_DIR=$LOG_DIR <app>

Rollback:
  $SCRIPT_DIR/uninstall-proxy.sh "$LIB_DIR"
EOF
