#!/bin/sh
set -eu
umask 077
cd "$(dirname "$0")"
dir=$(pwd -P)
label=local.agent-charm.bridge
domain="gui/$(id -u)"
file="$HOME/Library/LaunchAgents/$label.plist"
case ${1:-} in
 start)
    .venv/bin/python -I bridge.py check
    [ ! -e "$file" ] || { echo 'Stop existing agent first' >&2; exit 1; }
    mkdir -p "$HOME/Library/LaunchAgents"
    plutil -create xml1 "$file"
    plutil -insert Label -string "$label" "$file"
    plutil -insert ProgramArguments -array "$file"
    plutil -insert ProgramArguments.0 -string "$dir/.venv/bin/python" "$file"
    plutil -insert ProgramArguments.1 -string '-I' "$file"
    plutil -insert ProgramArguments.2 -string "$dir/bridge.py" "$file"
    plutil -insert ProgramArguments.3 -string run "$file"
    plutil -insert KeepAlive -bool true "$file"
    plutil -insert ThrottleInterval -integer 20 "$file"
    plutil -lint "$file"
    launchctl bootstrap "$domain" "$file" ;;
 stop)
    if launchctl print "$domain/$label" >/dev/null 2>&1; then launchctl bootout "$domain/$label"; fi
    rm -f "$file" ;;
 status) launchctl print "$domain/$label" ;;
 *) echo 'usage: sh agent.sh start|stop|status' >&2; exit 64 ;;
esac
