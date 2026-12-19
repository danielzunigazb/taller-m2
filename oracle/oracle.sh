#!/bin/zsh
# oracle.sh: arranca el algo-server de Windows bajo Wine SOLO como referencia de desarrollo,
# ejecuta una petición y lo apaga. Uso: oracle.sh <ruta-api> <json-cuerpo>
# Ej.: oracle.sh /api/v1/listPlugins '{}'
set -u
ROOT=${0:A:h:h}
ALGO=$ROOT/app/resources/tools/algo-server
WORK=${ORACLE_WORK:-$ROOT/oracle/work}
mkdir -p $WORK
export WINEPREFIX=${WINEPREFIX:-$HOME/.wine} WINEDEBUG=-all
PIPE=oracle-$$
TOKEN=oracle-token
export ALGO_SERVER_PLUGIN_DIR="Z:${ALGO//\//\\}\\plugins"
export ALGO_SERVER_TOKEN=$TOKEN ALGO_SERVER_MAX_WORKERS=1 ALGO_SERVER_ENDPOINT="\\\\.\\pipe\\$PIPE"
export ALGO_SERVER_LOG_LEVEL=info ALGO_SERVER_LOG_PATH="Z:${WORK//\//\\}\\algo.log"

( cd $ALGO && wine ./algo-server-win32-x64.exe >$WORK/server.out 2>&1 ) &
SRV=$!
cleanup() { kill $SRV 2>/dev/null; wineserver -k 2>/dev/null; }
trap cleanup EXIT

# espera a "ALGO_SERVER_LISTENING"
for i in {1..60}; do grep -q ALGO_SERVER_LISTENING $WORK/server.out 2>/dev/null && break; sleep 0.5; done

BODY=$WORK/body.json
printf '%s' "$2" > $BODY
wine $ROOT/oracle/algoc.exe $PIPE $TOKEN "$1" "Z:${BODY//\//\\}"
