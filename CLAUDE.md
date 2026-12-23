# T114 node firmware — instructions for the agent

This is the repository of the **Heltec T114 node firmware** (nRF52840 + SX1262; Arduino/Bluefruit, microReticulum, RadioLib, own LXMF). The code is in `firmware/`. The Bip 6 watch app is in another repository and another chat (`~/IdeaProjects/Reticulum_Watch_ZephOS`); it is not edited here.

Before any work, read:
1. `HANDOFF-NODE.md` — hardware, moving the build environment (section 3, if `firmware/.build` does not exist yet), build and checks, how the firmware is organised, pitfalls, state, what is next, how to work with the user.
2. `docs/PROTOCOL.md` — the watch ↔ node protocol (the shared contract with the watch chat; the rules for changing it are at the top of the file).
3. For the task at hand — the relevant section of `firmware/README.md` (the journal, newest at the end). `HANDOFF.md` is the old combined handoff (until 22.12), kept as history. `README.md` in the root is the public English overview.

The essentials:
- Talk to the user in Russian. **Everything in the repository is in English:** documents, code comments, test plans, commit messages (the user's decision of 23.12). Cyrillic stays only as literal data (UTF-8/Cyrillic test strings, font glyph labels).
- Existing files only by editing (Edit), never by a whole-file overwrite.
- Before handing over to the user: `sh firmware/test-host.sh` and an ARM build (in the sandbox — `firmware/host/sandbox-arm-setup.sh`, see HANDOFF-NODE, section 4) without warnings. The application must end below 0xDE000.
- The user flashes: `bash firmware/t114-console.sh firmware/.build/t114/t114.ino.uf2`. Do not reflash A7BB (the second T114, stock RNode).
- A board test needs a plan `docs/test-plans/TEST-PLAN-<what>.md` in the agreed format (HANDOFF-NODE, section 9), in English, handed over as a file.
- Git in the connected folder only as `git --no-optional-locks …`.
- Anything that changes the protocol gets a note to the user for the watch chat.
