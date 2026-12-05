# Documentation — Trống Đồng Stadium

Suggested reading order by role:

| You are... | Read in this order |
|---|---|
| New, want to understand the system | [Root README](../README.md) → [01 Architecture](01-architecture.md) → [02 Setup](02-setup-and-run.md) |
| A backend developer | 01 → [03 Backend & API](03-backend-api.md) → [06 Testing](06-testing.md) |
| Working on AI / model training | [04 D-FINE model](04-model-d-fine.md) → [05 Configuration](05-configuration.md) → [../models/README.md](../models/README.md) |
| Deploying / operating | [07 Operations](07-operations-and-deployment.md) → [08 Troubleshooting](08-troubleshooting.md) → [05 Configuration](05-configuration.md) |
| A decision maker / manager | [Root README](../README.md) (the *Honest project status* section) → [09 Limitations & remaining work](09-limitations-and-roadmap.md) |

## Conventions in these docs

- Figures **measured** in this repo always state the machine and conditions. Figures **provided by the project owner** or **not verified** are marked as such.
- "Core" = the `fs_core` process (GPU inference). "API" = `fs_api` (control plane). "Worker" = one core process (1 GPU card).
- `docker compose ...` commands run from the repo root. `bash tests/run-all.sh` runs from Git Bash / WSL / Linux.
- Diagrams use [Mermaid](https://mermaid.js.org/) (rendered by GitHub and VS Code); each important diagram has an accompanying text description.
