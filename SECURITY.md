# Security policy

## Reporting a vulnerability

Please **do not open a public issue** for a security problem. Use GitHub's private reporting: **Security → Report a vulnerability** on
[github.com/Zeres-Engel/FireStadium](https://github.com/Zeres-Engel/FireStadium/security/advisories/new). Include what you found, how to reproduce it and the affected version.
You will get an answer as soon as the maintainer can read it; this is a one-person project, so there is no response-time guarantee.

## Supported versions

| Version | Supported |
|---|---|
| 1.0.x | yes |

## What to know before deploying

This release is a reference implementation, not a hardened product. In particular (details in [docs/test/limitations.md](docs/test/limitations.md) and
[docs/deploy/operations-and-deployment.md](docs/deploy/operations-and-deployment.md)):

- **No authentication or TLS** on the HTTP API, the dashboard or Kafka. Put it behind your own gateway and network policy.
- The demo uses **default MinIO credentials** from `docker-compose.yml` (`change-me-fs-evidence`); set `MINIO_ROOT_USER` and `MINIO_ROOT_PASSWORD`, and use per-service accounts for anything shared.
- `fs_api` keeps alerts and worker state in memory in a single instance.
- Containers run as non-root with all capabilities dropped and read-only root filesystems where possible; keep that when you adapt the compose file.
