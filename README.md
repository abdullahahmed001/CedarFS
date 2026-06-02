# CedarFS

CedarFS is a small distributed file system built in C++20 for learning backend and distributed systems concepts.

It is intentionally compact: one binary can run as a metadata server, a storage node, or a client. The system demonstrates chunked storage, metadata tracking, replication, heartbeats, failure detection, basic self-healing, load-aware placement, checksums, streaming-style chunk assembly, and concurrent requests.

## Features

- Distributed chunk storage: uploads are split into chunks and spread across storage nodes.
- Metadata server: tracks files, chunks, replicas, node capacity, and node health.
- Replication: each chunk is stored on multiple nodes when enough nodes are available.
- Heartbeats: storage nodes periodically register and report health/usage.
- REST APIs: upload, download, delete, metadata, and cluster health endpoints.
- Concurrent clients: the HTTP server uses one worker thread per connection; chunk reads/writes use parallel tasks.
- Failure recovery: if a node misses heartbeats, the metadata server recreates missing replicas from surviving copies.
- Load balancing: placement prefers live nodes with the most remaining capacity.
- Data integrity: FNV-1a checksums are validated on chunk writes and reads.
- Docker demo: run a local metadata server and three storage nodes with Compose.

## Build

```bash
cmake -S . -B build
cmake --build build
```

If CMake is not installed, use the included fallback Makefile:

```bash
make
```

## Local Demo

Terminal 1:

```bash
./build/cedarfs metadata --port 7000 --chunk-size 65536 --replication 2
```

Terminal 2:

```bash
./build/cedarfs node --id node-a --port 7101 --data-dir work/data/node-a
```

Terminal 3:

```bash
./build/cedarfs node --id node-b --port 7102 --data-dir work/data/node-b
```

Terminal 4:

```bash
./build/cedarfs node --id node-c --port 7103 --data-dir work/data/node-c
```

Upload and download:

```bash
printf "hello cedarfs\n" > work/example.txt
./build/cedarfs client upload work/example.txt example.txt
./build/cedarfs client stat
./build/cedarfs client download example.txt work/downloaded.txt
diff work/example.txt work/downloaded.txt
```

Simulate failure by stopping one storage node. After the heartbeat timeout, `client stat` marks it unhealthy and the repair loop recreates under-replicated chunks on another live node.

## REST API

Metadata server:

- `POST /upload?name=<remote-name>` with raw file bytes.
- `GET /download/<remote-name>` returns raw file bytes.
- `GET /file/<remote-name>` returns chunk metadata.
- `DELETE /file/<remote-name>` deletes metadata and stored replicas.
- `GET /cluster` returns nodes and files.
- `POST /register` node registration JSON.
- `POST /heartbeat` node heartbeat JSON.

Storage node:

- `PUT /chunk/<chunk-id>?checksum=<hex>` stores a chunk.
- `GET /chunk/<chunk-id>` returns a chunk with `X-Checksum`.
- `DELETE /chunk/<chunk-id>` removes a chunk.
- `GET /status` returns node usage.

## Architecture

```mermaid
flowchart LR
  Client["Client / REST caller"] --> Metadata["Metadata Server"]
  Metadata --> A["Storage Node A"]
  Metadata --> B["Storage Node B"]
  Metadata --> C["Storage Node C"]
  A --> Metadata
  B --> Metadata
  C --> Metadata
```

The metadata server owns cluster state. Storage nodes only store opaque chunk files and send heartbeats. This mirrors the conceptual split used by systems like HDFS: a control-plane service tracks placement, while data-plane nodes serve bytes.

## Phase Coverage

Phase 1 is implemented as a runnable MVP. Several Phase 2 concepts are included in lightweight form: repair, load-aware placement, checksums, concurrent transfer, and chunk-by-chunk assembly. Phase 3 includes Docker Compose scaffolding. Kubernetes, Prometheus/Grafana, centralized logging, JWT auth, and CI/CD are documented as natural next expansions rather than hidden stubs.

## Limitations

- The metadata catalog is in-memory for clarity. Restarting the metadata server loses file metadata.
- HTTP parsing is minimal and intended for controlled demos.
- Checksums use FNV-1a for portability; production systems should use stronger hashes such as SHA-256 or BLAKE3.
- Auth is not implemented yet.
- Large uploads are received by the metadata server request body before chunking. The storage path is chunk-oriented, but a production gateway would stream request bodies directly into chunk pipelines.
