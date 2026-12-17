# modem-test-runner

modem-test-runner (`mtr`) tests D-Modem against a physical modem on a
different machine. The same program runs on the two machines:

- `mtr agent` runs on the machine of the physical modem (Windows 95 to
  Windows 11, or Linux). It operates the serial port of the modem.
- `mtr run` runs on the machine of dmodemd. It operates the pty of
  dmodemd and sends requests to the agent.

An ATA (analogue telephone adapter) connects SIP to the telephone line of
the modem. For each modulation (V.92, V.90, K56flex, V.34, V.32bis,
V.22bis and V.21), `mtr run` makes a call in the two directions, sends
test data, reads the call statistics and writes a report.

`mtr run` can also be the server of a `dmodem-ari` (Asterisk ARI)
profile. Then `dmodem-ari` is the answer end (refer to
[docs/ari.md](docs/ari.md)).

`mtr-gui.exe` is a Windows GUI that does the work of `mtr agent` and
`mtr run` (refer to [docs/gui.md](docs/gui.md)).

A Python version of the two ends is in `python/` (refer to
[docs/python.md](docs/python.md)). It uses the same protocol, so you can
mix the two versions.

For the setup and the procedure, refer to [docs/usage.md](docs/usage.md).
For the build, refer to [docs/building.md](docs/building.md). For the
protocol and the file formats, refer to [docs/protocol.md](docs/protocol.md).

## Licence

AGPL-3.0-only ([LICENSE](LICENSE)), or a commercial licence from the D-Modem
Authors ([COMMERCIAL-LICENSE.md](COMMERCIAL-LICENSE.md)). Contributions come
with a contributor agreement ([CONTRIBUTING.md](CONTRIBUTING.md)).
