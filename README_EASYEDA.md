# EasyEDA Agent — Setup Notes (this machine)

Set up **2026-10-28** for AI-driven EasyEDA Pro (嘉立创EDA专业版) automation from cecli.
Repo: https://github.com/zhoushoujianwork/easyeda-agent (license MIT)

## EasyEDA account

Credentials are **not** stored in this repo. Provide them at runtime through the
`EASYEDA_USER` / `EASYEDA_PASS` environment variables (or your OS keyring).
The local scratch file `hardware/easyeda_notes.txt` is git-ignored and must never
be committed.

## What was installed

| Component | Location | Version |
|---|---|---|
| `easyeda` CLI + daemon (Go binary, checksum-verified official installer) | `~/.local/bin/easyeda` | v1.15.0 |
| easyeda-agent MCP adapter (cloned from GitHub, `npm ci --ignore-scripts`) | `~/tools/easyeda-agent/mcp/` | server v0.18.3 |
| EDA Agent Connector for EasyEDA Pro (ready to import) | `~/tools/easyeda-agent-connector.eext` | v1.15.0 |
| easyeda-agent skill (for cecli agents) | `~/.cecli/skills/easyeda-agent/` | v1.15.0 |

Other copies of the skill were **not** installed into Codex/Claude dirs (installer ran with
`EASYEDA_INSTALL_SKILLS=none`); `easyeda update` can add them later if wanted.

## cecli integration

- **`./.cecli.conf.yml`** (project-local, copied from `~/.cecli.conf.yml` on 2026-10-28) —
  contains all global settings plus a new `easyeda-agent` entry under `mcp-servers`:
  ```json
  "easyeda-agent": {
    "type": "stdio",
    "command": "node",
    "args": ["/home/tom/tools/easyeda-agent/mcp/src/server.mjs"],
    "env": { "EASYEDA_BIN": "/home/tom/.local/bin/easyeda" },
    "autoApprove": ["easyeda_health", "easyeda_actions"]
  }
  ```
- The same entry is also persisted in `.cecli/creator.yml` (so cecli keeps regenerating it).
  `easyeda_health` / `easyeda_actions` are auto-approved (read-only); the 10 mutating tools ask first.
- If the `easyeda_*` tools don't appear in a running session, run `/hot-reload` (or restart cecli).

## Architecture

```
cecli ──stdio──> easyeda-agent MCP (node, 12 tools)
                     │
                     ▼
        easyeda CLI + local daemon (http://127.0.0.1:60832)
                     │ typed actions / audit log / workflow gates
                     ▼
        EDA Agent Connector (.eext, runs inside EasyEDA Pro)
                     │ official eda.* API
                     ▼
              EasyEDA Pro project
```

The MCP layer never touches EasyEDA directly — everything goes through the Go daemon and
the official `eda.*` API, with inspect-before-mutate guards and DRC checks.

## Test results (2026-10-28)

- ✅ `easyeda --version` → `easyeda-agent v1.15.0`
- ✅ MCP handshake: `initialize` + `tools/list` over stdio → 12 tools
  (`easyeda_health`, `easyeda_actions`, 7 domain tools, `easyeda_blocks`,
  `easyeda_workflow`, `easyeda_project_transfer`)
- ✅ Daemon: `easyeda daemon start` → listening on `127.0.0.1:60832`, `/health` → `status: ok`
- ⚠️ `easyeda health` reports **no connected windows** — expected: EasyEDA Pro is not
  installed/running on this Linux box yet. Full end-to-end test needs the steps below.

## Remaining manual steps (need the EasyEDA Pro GUI)

1. **Install EasyEDA Pro** — **V4 required** (V4.1.60+ recommended). Linux client from
   https://pro.easyeda.com/ (or use it under Wine / on another machine — the daemon only
   needs to reach the connector over localhost).
2. **Log in** with the account above.
3. **Import the connector**: open `~/tools/easyeda-agent-connector.eext` via
   Extension Manager → Import Extension (扩展管理 → 导入扩展), or one-click install from
   https://jlc-ext.com/item/zhoushoujian/easyeda-agent-connector (auto-updates).
4. **Enable external interaction**: Settings → Allow external interaction (设置 → 允许外部交互).
5. **Verify**: run `easyeda health` (daemon autostarts on demand) — it should list your open
   EasyEDA windows with `windowId`s. Then from cecli just ask for e.g.
   *"use easyeda-agent to check the current schematic"* — or call `easyeda_health` →
   `easyeda_actions` → the domain tools directly.

## Daily use

```bash
easyeda health              # daemon + connector + windows status (autostarts daemon)
easyeda daemon start        # foreground; logs: ~/.easyeda-agent/daemon.log
easyeda update --check      # report CLI / skill / connector drift
easyeda update              # upgrade CLI + skill dirs
```

- Update the MCP adapter: `cd ~/tools/easyeda-agent && git pull && cd mcp && npm ci --ignore-scripts`
- Rule of thumb: always call `easyeda_health` first, use `easyeda_actions` to pick the exact
  typed action, inspect before mutating, and re-read + DRC after editing.
