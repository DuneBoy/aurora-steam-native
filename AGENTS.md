# Agent and contributor rules: aurora-steam-native

**Rulebook:** follow the Aurora Silicon rulebook, https://github.com/aurora-silicon/agent-guidelines/blob/main/AGENTS.md. It applies to every agent and contributor, whoever runs them. This file adds the repo specifics.

## Repo notes

- Default branch: `main`. Open pull requests against it from `feat/`, `fix/` or `wip/` branches.
- Reviews and merges: Core (https://github.com/aurora-silicon/agent-guidelines/blob/main/policy/access-tiers.md).
- Proton component patches (frozen): Do not add new `.patch` files under `proton/` in this repository. The existing patch queue stays on `main` only until the 2 January 2027 update ships and will be removed afterward; open all new Proton, Wine, vkd3d-proton, DXVK and FEX pull requests directly in `aurora-silicon/{Proton,wine,vkd3d-proton,dxvk,fex}` instead (`proton/aurora-proton` runtime wrapper changes still belong here).
