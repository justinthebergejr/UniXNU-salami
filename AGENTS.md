# AGENTS.md (salami)

This is the OnePlus 11 (salami) port, derived from UniXNU-aston. Read docs/development.md and docs/known-issues.md first. Board facts that differ from aston are listed
in board.toml's header and docs/development.md. Never reuse aston's partition numbers, serial or panel/touch/gauge constants
for salami; scripts that hardcode them stop at their first line (scripts/ASTON-ONLY.md). The text below is aston's, kept for its
build and source conventions.

# Agent instructions

This repository owns sheng board configuration, peripherals, firmware
selection, partition layout, power policy, and packaging. Shared SM8550
resources and operations belong to `UniXNU-sm8550-common`. The documentation
site, component catalog, and common build tools belong to `UniXNU`.

Read the following before editing:

| Task | Required reading |
| --- | --- |
| Every port | [Porting](https://unixnu.com/porting/), [repository format](https://unixnu.com/porting/device-repository), [component catalog](https://unixnu.com/reference/components) |
| Hardware | [Device trees](https://unixnu.com/porting/device-tree), [matching](https://unixnu.com/drivers/device-tree-matching), selected SoC README and DTSI |
| Components | Selected component README, catalog metadata, build interface, relevant source |
| Kernel | Selected OS profile, XNU source, [patch reference](https://unixnu.com/xnu/source-and-patches), ordered patch series |
| Images | [Prelink](https://unixnu.com/concepts/prelink), [payload](https://unixnu.com/concepts/payload), [UEFI firmware](https://unixnu.com/porting/uefi-firmware) |
| Verification | [Building](https://unixnu.com/building), [bring-up](https://unixnu.com/porting/bring-up) |
| Migration | [Migration guide](https://unixnu.com/porting/migration) |

Search UniXNU's `components.toml` and read existing implementations before
adding a capability. Select components by interface, hardware scope, OS
ABI, and board dependencies. Use canonical component names in sources,
paths, build commands, and dependencies. Preserve source filenames,
runtime classes, bundle IDs, plugin filenames, symbols, and protocol IDs.

Use `dts/sheng.dts` for board hardware and include the selected SoC DTSI.
Keep GPU votes and signed ZAP firmware inputs with the board. Inspect
`local.toml` and CLI overrides before changing source pins.

Run from the UniXNU checkout:

```sh
./unixnu defconfig sheng_defconfig --device ../UniXNU-sheng
./unixnu status --device ../UniXNU-sheng --json
./unixnu tree --device ../UniXNU-sheng
./unixnu build kernel --device ../UniXNU-sheng
```

Use docs/install.md for firmware and payload inputs. Run existing checks
relevant to the change. Report commands, outputs, missing inputs, and
hardware observations separately. Record device boot, storage, display,
input, and GPU checkpoints.

Update relevant English and Chinese site pages in UniXNU. Write concise
English for this repository. Describe current behavior with direct
statements and ordinary punctuation.

## Porting record

Read the device's `porting.toml` and the
[record guide](https://unixnu.com/porting/records) before implementation.
For storage, also read the [UFS guide](https://unixnu.com/porting/ufs).
Update each affected area's findings or evidence with its code change.
The documentation site renders this same record. Follow its schema and
completion levels for both maintainer and agent work.

## iOSOnAnd tracker

This port is at https://hackios.appaiproxy.com/device/oneplus-11-5g (repo justinthebergejr/UniXNU-salami, phone oneplus-11-5g).
Follow the `iosonand-tracker` skill (`.claude/skills/iosonand-tracker/SKILL.md`; latest at https://hackios.appaiproxy.com/SKILL.md):

- Keep `cli.mjs` outside the repo (`~/.local/share/iosonand/cli.mjs`). Read it and check its sha256 before running it.
- Ask the user once how tracker updates and release posts should go (`auto`, `ask` or `off`, in `~/.config/iosonand/agent-prefs.json`).
  Update after a phone boot or release as they chose.
- Always ask before uploading any image or video, and show the file and caption first, even when updates are set to `auto`.
- Only claim what a log, capture or pushed doc shows. Never include personal data, vendor files or keys.
- Don't run `porting-apply` for this phone: `porting.toml` still holds aston's and sheng's evidence.
