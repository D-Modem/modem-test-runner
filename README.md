# modem-test-runner

[![part of D-Modem suite](https://raw.githubusercontent.com/D-Modem/brand/main/badges/d-modem-suite.svg)](https://github.com/D-Modem)

modem-test-runner (`mtr`) tests D-Modem against a physical modem on a
different machine, and writes a report.

The tests of D-Modem use simulated lines. This tool uses a real telephone
adapter and a real modem. Thus it finds problems that a simulation cannot
show.

- One program for the two machines: `mtr agent` at the physical modem, `mtr run` at dmodemd
- Calls in the two directions for V.92, V.90, K56flex, V.34, V.32bis, V.22bis and V.21
- The call statistics of the two modems in one report
- A test of `dmodem-ari` (Asterisk ARI) as the answer end
- A Windows GUI, `mtr-gui.exe`, and a Python version of the two ends
- The agent runs on Windows 95 to Windows 11, and on Linux

## Quick start

```sh
make                # cmake -B build, then cmake --build build
make test           # build, then run the tests
```

Then follow the procedure in [docs/usage.md](docs/usage.md).

## Documentation

- [Usage](docs/usage.md): the parts, the configuration and the test procedure
- [Building](docs/building.md): the build, the cross build and the install
- [Protocol](docs/protocol.md): the protocol of the agent and the file formats
- [ARI](docs/ari.md): how to test `dmodem-ari` as the answer end
- [GUI](docs/gui.md): the Windows GUI
- [Python](docs/python.md): the Python version of the two ends
- [Documentation style](docs/STYLE.md): the rules for Simplified Technical English

## The D-Modem suite

| Repository | What it is |
| --- | --- |
| [D-Modem](https://github.com/D-Modem/D-Modem) | The open V.92 softmodem: dmodemd, libdmodem and the Asterisk, FreeSWITCH and ARI modules |
| [app](https://github.com/D-Modem/app) | The D-Modem app for Android and iOS: a dial-up modem on a SIP call |
| [gui](https://github.com/D-Modem/gui) | The D-Modem desktop app for Windows, macOS, Linux and Haiku, with the modem built in |
| [hardware](https://github.com/D-Modem/hardware) | pico-serial: RP2040 serial adapters and phone-line USB sticks |
| [login](https://github.com/D-Modem/login) | dmodem-login: the login, menu and LDAP provider for dial-up callers |
| [bbs](https://github.com/D-Modem/bbs) | A bulletin board for telnet, SSH, TN3270, TN5250 and modem callers |
| [pbx](https://github.com/D-Modem/pbx) | D-PBX: a telephone system for modems, fax, dial-up providers and bulletin boards |
| [brand](https://github.com/D-Modem/brand) | Logos, colours, type, the naming guide and the shared website theme |

## Licence

AGPL-3.0-only ([LICENSE](LICENSE)), or a commercial licence from the D-Modem
Authors ([COMMERCIAL-LICENSE.md](COMMERCIAL-LICENSE.md)). Contributions come
with a contributor agreement ([CONTRIBUTING.md](CONTRIBUTING.md)).
