# How to test dmodem-ari as the answer end

`dmodem-ari` is the Asterisk ARI front end of D-Modem. It answers the
calls that Asterisk sends to it. After `CONNECT`, it sends the data of
the call to the server or the program of its profile. It has no pty and
no AT commands.

`mtr` can be the server of a `dmodem-ari` profile. Then the test
includes the full path of `dmodem-ari`: SIP, Asterisk, the external
media RTP, the ARI front end and the bridge of the PBX modules. This
path is different from the pty path of `dmodemd`.

For the usual test with `dmodemd`, refer to
[How to test D-Modem against a physical modem](usage.md).

## The parts

```
  PC 1 (Linux)                                  PC 2 (or PC 1)
 +--------------------------------------+     +-------------------------+
 | Asterisk -- dmodem-ari                |     | mtr agent               |
 |               | mode = tcp, header    | TCP |   |  COM3 or a pty      |
 |               v                       |<--->| physical modem, or a    |
 | mtr run --dmodem ari://0.0.0.0:7400   | 7356| dmodemd caller          |
 +--------------------------------------+     +-------------------------+
```

| Part | What it does |
|---|---|
| `mtr run --dmodem ari://HOST:PORT` | Listens on `HOST:PORT` (or on a Unix socket, `ari:///path`) for the calls of `dmodem-ari`. It is the answer end of the test. |
| `dmodem-ari` | Answers the call. It sends the call to `mtr` with a header. |
| `mtr agent` | Operates the caller: a physical modem, or a `dmodemd` (the `dmodem-client` profile). |

## How to configure dmodem-ari

Add a profile in `dmodem.conf` that sends its calls to `mtr`. The
profile must have `mode = tcp` or `mode = unix`, and `header = yes`.
For `mode = tcp`:

```
; dmodem.conf
[mtr]
mode = tcp
host = 127.0.0.1    ; the machine of "mtr run"
port = 7400
header = yes
init = AT+MS=V34    ; the modulation of the test (optional)
```

For `mode = unix`, use a path. Then give `--dmodem ari:///run/mtr.sock`
(`ari://` and the absolute path) to `mtr run`:

```
; dmodem.conf
[mtr]
mode = unix
path = /run/mtr.sock
header = yes
```

`mtr` makes the socket file when it starts, and removes it when it
stops. The user of `dmodem-ari` must have write permission on the
socket file. A Unix socket is not available in the Windows builds.

Send the test number to this profile in the dialplan:

```
exten => 5551000,1,Stasis(dmodem,mtr)
 same => n,Hangup()
```

`mtr` cannot send AT commands to `dmodem-ari`. Thus, the `init` of the
profile sets the modulation. Select the cases of that modulation with
`--mode`. To test a different modulation, change `init` and reload
`dmodem-ari`.

## How to run the test

1. Start the agent of the caller. For a physical modem:

       mtr agent --port COM3 --listen 0.0.0.0:7356 --token T

2. Start the test on the machine that `host` and `port` of the profile
   point to:

       mtr run --dmodem ari://0.0.0.0:7400 \
           --agent PC2:7356 --token T --hw-profile conexant-hcf \
           --dial-dmodem 5551000 --mode v34

With `--dmodem ari://...`, `mtr run` uses the `dmodem-ari` profile.
If the address has no host (`ari://7400`), `mtr` listens on 127.0.0.1
only. Give `0.0.0.0` only when `dmodem-ari` is on a different machine,
and only on a trusted network.
`--dmodem-profile` can give a different profile, which must have
`"at": false`.

The server end can also run behind an agent. This is necessary when
`mtr run` cannot listen on the address of the profile:

    mtr agent --port ari://0.0.0.0:7400 --listen 0.0.0.0:7357 --token T
    mtr run --dmodem-agent PC1:7357 --dmodem-profile dmodem-ari \
        --agent PC2:7356 --token T ...

With `--dmodem-agent`, give `--dmodem-profile dmodem-ari`. The two agents
must have the same `--token`.

## What the test does

For each case where the physical modem calls (`*-hw-calls`):

1. The server end waits for a call from `dmodem-ari`.
2. The caller dials the test number.
3. `dmodem-ari` answers. When the modems connect, it connects to `mtr`
   and sends the header.
4. The server end reads the header. The header gives the result of the
   D-Modem end (refer to the table below).
5. The two ends send the test data in the two directions, as in the
   usual test.
6. The server end closes the connection. `dmodem-ari` then hangs up the
   call. Then the caller hangs up.

The cases where D-Modem calls (`*-dm-calls`) are skipped, because
`dmodem-ari` cannot dial from `mtr`. The setup commands and the `diag`
commands are not sent to the D-Modem end.

| Header variable | Key in `results.json` (`dmodem.info`) |
|---|---|
| `DMODEM_MODULATION` | `modulation`, as `+MCR` gives it: `V32bis` becomes `V32B`, `V22bis` becomes `V22B`, `K56Flex` becomes `K56` |
| `DMODEM_RATE` (transmit/receive) | `tx_rate`, `rx_rate`. `connect_rate` and `connect` are the receive rate. |
| `DMODEM_PROTOCOL` | `protocol` |
| `DMODEM_COMPRESSION` | `compression` |
| All the variables | `header` |

If no complete header comes in 5 s after the connection, the transcript
tells you to set `header = yes`. The test then continues with no
information about the call.

## Limits

- `mode = exec` is not supported. Use `mode = tcp` or `mode = unix`.
- One call at a time. A call that comes when no case waits for it is
  closed at the start of the next case.

## The Python version

The Python version has the same server end. Use `--dmodem ari://...` or
`--dmodem-agent` with `python/hwtest.py`, and
`--port ari://...` with `python/modem-agent.py`.
