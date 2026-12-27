#!/usr/bin/env bash

# Shared configuration and ADB transport helpers.  source this file.

ROOT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)

if [[ -f "$ROOT_DIR/config.env" ]]; then
  # shellcheck disable=SC1091
  source "$ROOT_DIR/config.env"
fi

ADB_TRANSPORT=${ADB_TRANSPORT:-local}
ADB_BIN=${ADB_BIN:-adb}
ADB_SERIAL=${ADB_SERIAL:-}
ADB_CMD_TIMEOUT=${ADB_CMD_TIMEOUT:-40}
ADB_SSH_HOST=${ADB_SSH_HOST:-}
ADB_SSH_CONNECT_TIMEOUT=${ADB_SSH_CONNECT_TIMEOUT:-8}

_adb_remote_command() {
  local suffix=$1
  local serial_part=
  [[ -n "$ADB_SERIAL" ]] && serial_part=" -s $ADB_SERIAL"
  printf '%s%s %s' "$ADB_BIN" "$serial_part" "$suffix"
}

adb_shell() {
  local remote_command=$1
  case "$ADB_TRANSPORT" in
    local)
      if [[ -n "$ADB_SERIAL" ]]; then
        timeout "$ADB_CMD_TIMEOUT" "$ADB_BIN" -s "$ADB_SERIAL" shell "$remote_command"
      else
        timeout "$ADB_CMD_TIMEOUT" "$ADB_BIN" shell "$remote_command"
      fi
      ;;
    ssh)
      [[ -n "$ADB_SSH_HOST" ]] || { echo "ADB_SSH_HOST is required" >&2; return 2; }
      local command
      command=$(_adb_remote_command "shell \"$remote_command\"")
      timeout "$ADB_CMD_TIMEOUT" ssh -o "ConnectTimeout=$ADB_SSH_CONNECT_TIMEOUT" \
        "$ADB_SSH_HOST" "$command"
      ;;
    *)
      echo "unsupported ADB_TRANSPORT: $ADB_TRANSPORT" >&2
      return 2
      ;;
  esac
}
adb_capture() {
  local remote_path=$1
  case "$ADB_TRANSPORT" in
    local)
      if [[ -n "$ADB_SERIAL" ]]; then
        timeout "$ADB_CMD_TIMEOUT" "$ADB_BIN" -s "$ADB_SERIAL" exec-out cat "$remote_path"
      else
        timeout "$ADB_CMD_TIMEOUT" "$ADB_BIN" exec-out cat "$remote_path"
      fi
      ;;
    ssh)
      [[ -n "$ADB_SSH_HOST" ]] || { echo "ADB_SSH_HOST is required" >&2; return 2; }
      local command
      command=$(_adb_remote_command "exec-out cat $remote_path")
      timeout "$ADB_CMD_TIMEOUT" ssh -o "ConnectTimeout=$ADB_SSH_CONNECT_TIMEOUT" \
        "$ADB_SSH_HOST" "$command"
      ;;
    *)
      echo "unsupported ADB_TRANSPORT: $ADB_TRANSPORT" >&2
      return 2
      ;;
  esac
}
adb_push_file() {
  local local_path=$1
  local remote_path=$2
  case "$ADB_TRANSPORT" in
    local)
      if [[ -n "$ADB_SERIAL" ]]; then
        timeout "$ADB_CMD_TIMEOUT" "$ADB_BIN" -s "$ADB_SERIAL" push "$local_path" "$remote_path"
      else
        timeout "$ADB_CMD_TIMEOUT" "$ADB_BIN" push "$local_path" "$remote_path"
      fi
      ;;
    ssh)
      [[ -n "$ADB_SSH_HOST" ]] || { echo "ADB_SSH_HOST is required" >&2; return 2; }
      local command
      # Pipe through base64: a Windows sshd/console stdin in text mode treats
      # the first 0x1a byte as EOF and truncates binaries.  The encoded stream
      # is plain ASCII with a single line (base64 -w0).
      command=$(_adb_remote_command "shell \"base64 -d > $remote_path\"")
      base64 -w0 -- "$local_path" | timeout "$ADB_CMD_TIMEOUT" ssh -o "ConnectTimeout=$ADB_SSH_CONNECT_TIMEOUT" \
        "$ADB_SSH_HOST" "$command"
      ;;
    *)
      echo "unsupported ADB_TRANSPORT: $ADB_TRANSPORT" >&2
      return 2
      ;;
  esac
}
