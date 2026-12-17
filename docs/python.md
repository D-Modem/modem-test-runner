# The Python version

The folder `python/` has a second version of the two ends, in Python.
It uses the same protocol, the same test data and the same files
(`data/profiles.json` and `data/matrix.json`) as `mtr`. Thus, you can
use one version at one end and the other version at the other end.

| Python file | `mtr` command | Python version |
|---|---|---|
| `python/modem-agent.py` | `mtr agent` | 3.4 and later (3.4.4 is the last release for Windows XP) |
| `python/hwtest.py` | `mtr run` | 3.5 and later |
| `python/modemlink.py` | (the library of the two files above) | 3.4 and later |
| `python/test_hwtest.py` | `mtr_tests` | 3.5 and later |

The Python files use only the standard library. On Windows, the agent
opens the COM port through `ctypes`.

## How to use it

The options are the same as the options of `mtr`. For example:

    python modem-agent.py --port COM3 --listen 0.0.0.0:7356 --token abc -v

    python3 python/hwtest.py --dmodem /dev/ttyDM0 \
        --agent 192.168.1.20:7356 --token abc \
        --hw-profile conexant-hcf \
        --dial-dmodem 100 --dial-hw sip:modem@192.168.1.30

To copy the agent to a different machine, copy `modem-agent.py` and
`modemlink.py` into one folder.

The Python version also has the server end for `dmodem-ari`
(`--dmodem ari://host:port` or `ari:///path`, and
`modem-agent.py --port ari://...`). Refer to
[How to test dmodem-ari as the answer end](ari.md).

These are the differences from `mtr`:

- `hwtest.py` reads `data/profiles.json` and `data/matrix.json` from the
  repository. `mtr` has the two files built in.
- The default output folder is `hwtest-<date>-<time>`.
- The reply to `hello` has `python` (the Python version), not `program`.

## The tests

    python3 python/test_hwtest.py

`ctest` also runs these tests (`python_tests`) if CMake finds Python 3.
They use two fake modems, as `mtr_tests` does.

## Which version to use

Use `mtr` if you can. It is one file with no dependencies, and it runs
on Windows 95. Use the Python version if you must change the harness
quickly, or if you cannot build `mtr`.
