#!/usr/bin/env bash
# Chạy Sync Server bằng 1 lệnh: bash run_server.sh
set -e
cd "$(dirname "$0")"
if [ ! -d .venv ]; then python3 -m venv .venv; fi
. .venv/bin/activate
pip install -q -r requirements.txt
exec python server.py
