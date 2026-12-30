#!/bin/sh
set -eu
umask 077
cd "$(dirname "$0")"
[ "$#" -eq 2 ] || { echo 'usage: sh setup.sh COMPUTER_PRIVATE_IPV4 RELAY_HOSTNAME' >&2; exit 64; }
python3.13 -m venv .venv
.venv/bin/python -I -m pip install --disable-pip-version-check -r requirements.txt
.venv/bin/python -I bridge.py init "$1" "$2"
.venv/bin/python -I bridge.py check
