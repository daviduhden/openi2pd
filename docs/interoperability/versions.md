<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability versions.
-->

# Versions

| Dimension | Current value | Compatibility rule |
|---|---|---|
| Stable Java | 2.14.1 (`a1c317c7`) | Required current target |
| Java master review | future/experimental only | Never advertised as stable support |
| Native wire/API version | `0.9.71` | Matches Java 2.14.1 on network ID 2 |
| Network ID | 2 | Private test topologies may use isolated IDs |
| Product release | 4.1.0 published; next changes unreleased | Tag changes require separate authorization |
| IPC protocol | 7 | Per-type minimum versions remain decodable |
| Product historical | 4.0.0 / 4.1.0 wire `0.9.70` | Historical releases/tags immutable |

Compatibility categories are kept separate:

- Current mandatory compatibility: Java 2.14.1 stable behavior and
  published proposals.
- Reasonable backward compatibility: older IPC frames and legacy
  formats explicitly listed in the IPC/format documentation.
- Experimental/future: Java master changes reviewed read-only until a
  proposal and tests exist.
- Deliberately excluded: obsolete or unsafe mechanisms that weaken
  anonymity, cryptography or isolation.
