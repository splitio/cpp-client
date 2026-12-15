#!/usr/bin/env bash
# Starts throwaway Redis fixtures on loopback for the Redis consumer tests and writes the
# environment those tests read to ENV_FILE (`export NAME=value` lines; source it).
#
# usage: tools/redis-fixtures.sh DIR ENV_FILE        start everything
#        tools/redis-fixtures.sh --stop DIR          stop every server started in DIR
#
# Fixtures: a single node, a sentinel, a cluster, and TLS single, cluster and sentinel servers
# with certificates from a CA generated for this run. Everything binds to loopback and lives in
# DIR; no credentials are used and keys are never printed. Needs redis-server, redis-cli, openssl.
# The same steps run in .github/workflows/ci.yml and in the Harness pipeline cpp_client_ci.
set -euo pipefail

if [ "${1:-}" = "--stop" ]; then
  for pid in "${2:?usage: $0 --stop DIR}"/*.pid; do
    [ -f "$pid" ] && kill "$(cat "$pid")" 2>/dev/null || true
  done
  exit 0
fi

dir=$(mkdir -p "${1:?usage: $0 DIR ENV_FILE}" && cd "$1" && pwd)
env_file=${2:?usage: $0 DIR ENV_FILE}
cd "$dir"
umask 077

# A test CA for this run only. Keys stay in this directory.
openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj "/CN=split-test-ca" \
  -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign" \
  -keyout ca.key -out ca.crt 2>/dev/null
issue() {
  openssl req -newkey rsa:2048 -nodes -subj "/CN=localhost" -keyout "$1.key" -out "$1.csr" 2>/dev/null
  printf 'subjectAltName=%s\n' "$2" > "$1.ext"
  openssl x509 -req -in "$1.csr" -CA ca.crt -CAkey ca.key -CAcreateserial -days 1 \
    -extfile "$1.ext" -out "$1.crt" 2>/dev/null
}
# The single TLS node's certificate names only localhost, so 127.0.0.1 must be refused.
issue local "DNS:localhost"
# Cluster and sentinel announce 127.0.0.1, so their certificate names both.
issue both "DNS:localhost,IP:127.0.0.1"
tls() { echo --tls-cert-file "$dir/$1.crt" --tls-key-file "$dir/$1.key" --tls-ca-cert-file "$dir/ca.crt" --tls-auth-clients no; }
start() {
  local name=$1; shift
  redis-server --bind "127.0.0.1 -::1" --protected-mode no --save "" --appendonly no \
    --daemonize yes --dir "$dir" --pidfile "$dir/$name.pid" --logfile "$dir/$name.log" "$@"
}
sentinel() {
  local name=$1 conf="$dir/$1.conf"; shift
  printf '%s\n' "bind 127.0.0.1 -::1" "daemonize yes" "dir $dir" "pidfile $dir/$name.pid" \
    "logfile $dir/$name.log" "$@" > "$conf"
  redis-server "$conf" --sentinel
}
cli() { redis-cli -h 127.0.0.1 "$@"; }
tcli() { redis-cli -h 127.0.0.1 --tls --cacert "$dir/ca.crt" "$@"; }
wait_for() {
  for _ in $(seq 1 50); do
    if "$@" 2>/dev/null | grep -q "${EXPECT:-PONG}"; then return 0; fi
    sleep 0.2
  done
  echo "Redis fixture did not come up: $*" >&2
  return 1
}

start single --port 16379
start sentinel-master --port 16380
sentinel sentinel "port 26380" "sentinel monitor mymaster 127.0.0.1 16380 1"
for p in 17000 17001 17002; do
  start "cluster-$p" --port "$p" --cluster-enabled yes --cluster-config-file "nodes-$p.conf"
done
start tls-single --port 0 --tls-port 16400 $(tls local)
for p in 17400 17401 17402; do
  start "tls-cluster-$p" --port 0 --tls-port "$p" --tls-cluster yes --tls-replication yes \
    --cluster-enabled yes --cluster-config-file "nodes-$p.conf" $(tls both)
done
start tls-sentinel-master --port 0 --tls-port 17410 --tls-replication yes $(tls both)
sentinel tls-sentinel "port 0" "tls-port 17411" "tls-cert-file $dir/both.crt" "tls-key-file $dir/both.key" \
  "tls-ca-cert-file $dir/ca.crt" "tls-auth-clients no" "tls-replication yes" \
  "sentinel monitor mymaster 127.0.0.1 17410 1"

for p in 16379 16380 26380 17000 17001 17002; do wait_for cli -p "$p" ping; done
for p in 16400 17400 17401 17402 17410 17411; do wait_for tcli -p "$p" ping; done
cli --cluster create 127.0.0.1:17000 127.0.0.1:17001 127.0.0.1:17002 --cluster-replicas 0 --cluster-yes
tcli --cluster create 127.0.0.1:17400 127.0.0.1:17401 127.0.0.1:17402 --cluster-replicas 0 --cluster-yes
for p in 17000 17001 17002; do EXPECT=cluster_state:ok wait_for cli -p "$p" cluster info; done
for p in 17400 17401 17402; do EXPECT=cluster_state:ok wait_for tcli -p "$p" cluster info; done
EXPECT=16380 wait_for cli -p 26380 sentinel get-master-addr-by-name mymaster
EXPECT=17410 wait_for tcli -p 17411 sentinel get-master-addr-by-name mymaster

{
  echo "export SPLIT_TEST_REDIS=127.0.0.1:16379"
  echo "export SPLIT_TEST_REDIS_SENTINEL=127.0.0.1:26380"
  echo "export SPLIT_TEST_REDIS_CLUSTER=127.0.0.1:17000,127.0.0.1:17001,127.0.0.1:17002"
  echo "export SPLIT_TEST_REDIS_TLS_CA=$dir/ca.crt"
  echo "export SPLIT_TEST_REDIS_TLS=localhost:16400"
  echo "export SPLIT_TEST_REDIS_TLS_OTHER_HOST=127.0.0.1"
  echo "export SPLIT_TEST_REDIS_TLS_CLUSTER=localhost:17400,localhost:17401,localhost:17402"
  echo "export SPLIT_TEST_REDIS_TLS_SENTINEL=localhost:17411"
  echo "export SPLIT_TEST_REQUIRE_FIXTURES=SPLIT_TEST_REDIS,SPLIT_TEST_REDIS_SENTINEL,SPLIT_TEST_REDIS_CLUSTER,SPLIT_TEST_REDIS_TLS_CA,SPLIT_TEST_REDIS_TLS,SPLIT_TEST_REDIS_TLS_OTHER_HOST,SPLIT_TEST_REDIS_TLS_CLUSTER,SPLIT_TEST_REDIS_TLS_SENTINEL"
} > "$env_file"
