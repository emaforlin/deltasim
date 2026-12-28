# Licensing

Copyright (C) 2026 Emanuel Forlin and contributors

The project's own code is licensed under **GPL-3.0-or-later**: the GNU General Public License,
version 3 or, at your option, any later version. The text is in [LICENSE](LICENSE).

Two parts of the repository have other terms:

- **[`libs/protocol/`](libs/protocol/)**, the wire packets and the `.trec` recording format, is
  under the MIT licence ([libs/protocol/LICENSE](libs/protocol/LICENSE)), so that any program
  can talk to the dash.
- **Files from third parties** keep their own licence, as
  [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) lists.

## Espressif's precompiled libraries

ESP-IDF links some libraries into the firmware that Espressif distributes without their source,
`libxt_hal.a` among them. This additional permission, under section 7 of the GNU GPL version 3,
lets others distribute the firmware:

> If you modify this Program, or any covered work, by linking or combining it with the precompiled libraries that Espressif distributes as part of ESP-IDF (or a modified version of those libraries), the licensors of this Program grant you additional permission to convey the resulting work.

## Skins

A skin belongs to its author. Using it with the dash, or making it with the editor, does not put
it under the GPL.

## Names

The licence gives no right to use the names "Delta D0" and "E22 Labs", or their logos, for a
modified version or a product. Saying that something is compatible with the project, or based on
it, is fine.
